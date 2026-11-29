// ---------------------------------------------------------------------------
//	M88gn: API (スクリーンショット・ドライブ・テープ)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------

#include "headers.h"
#include "ui.h"
#include "apiserver.h"
#include "apijson.h"
#include "apipng.h"
#include "pc88/diskmgr.h"
#include "pc88/tapemgr.h"
#include "pc88/screen.h"

using namespace PC8801;

static const size_t maximage = 16 * 1024 * 1024;		// アップロードの上限 (仕様の目安)

// ---------------------------------------------------------------------------
//	GET /screenshot
//
void WinUI::ApiScreenshot(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	if (req.method != "GET")
		return res.Error(405, "method_not_allowed", "use GET");
	const char* lines = req.Query("lines");
	bool native = lines && !strcmp(lines, "native");
	if (lines && !native)
		return res.Error(400, "bad_request", "lines must be native (or omitted)");

	std::vector<uint8> bgr(640 * 400 * 3);
	core.Lock();
	Screen::DebugInfo si;
	core.GetScreen()->GetDebugInfo(&si);
	bool ok = draw.GetScreenBGR(&bgr[0]);
	core.Unlock();
	if (!ok)
		return res.Error(500, "internal", "could not read the screen");

	int height = 400;
	if (native && !si.line400)
	{
		// 200 ライン: 偶数の行だけを詰める
		for (int y = 0; y < 200; y++)
			memcpy(&bgr[y * 640 * 3], &bgr[y * 2 * 640 * 3], 640 * 3);
		height = 200;
	}
	std::string png;
	if (!EncodePng(&bgr[0], 640, height, &png))
		return res.Error(500, "internal", "PNG encoding failed");
	res.type = "image/png";
	res.body = png;
	res.Header("X-Width", "640");
	res.Header("X-Height", height == 200 ? "200" : "400");
	res.Header("X-Lines", si.line400 ? "400" : "200");
}

// ---------------------------------------------------------------------------
//	ドライブ・テープの共通
//
static bool ReadFileAll(const char* path, std::string* out)
{
	HANDLE h = CreateFile(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
	if (h == INVALID_HANDLE_VALUE)
		return false;
	DWORD hi = 0, size = GetFileSize(h, &hi);
	bool ok = !hi && size <= 64 * 1024 * 1024;
	if (ok)
	{
		out->resize(size);
		DWORD rd = 0;
		ok = !size || (ReadFile(h, &(*out)[0], size, &rd, 0) && rd == size);
	}
	CloseHandle(h);
	return ok;
}

// アップロードしたイメージを置く一時ファイル (%TEMP%\M88gn_api\)
static std::string TempImagePath(const char* kind, const char* ext)
{
	char dir[MAX_PATH];
	GetTempPath(sizeof(dir), dir);
	lstrcat(dir, "M88gn_api");
	CreateDirectory(dir, 0);
	char path[MAX_PATH];
	wsprintf(path, "%s\\%s_%u_%u%s", dir, kind, GetCurrentProcessId(), GetTickCount(), ext);
	return path;
}

static bool WriteFileAll(const std::string& path, const std::string& data)
{
	HANDLE h = CreateFile(path.c_str(), GENERIC_WRITE, 0, 0, CREATE_ALWAYS, 0, 0);
	if (h == INVALID_HANDLE_VALUE)
		return false;
	DWORD wr = 0;
	bool ok = data.empty() || (WriteFile(h, data.data(), DWORD(data.size()), &wr, 0) && wr == data.size());
	CloseHandle(h);
	return ok;
}

// mount の本文の種類: 0 = JSON、1 = バイナリ、-1 = どちらでもない
static int BodyKind(const ApiRequest& req)
{
	const char* ct = req.Header("content-type");
	if (ct && !_strnicmp(ct, "application/octet-stream", 24))
		return 1;
	if (ct && !_strnicmp(ct, "application/json", 16))
		return 0;
	// Content-Type が無い・フォームの形 (curl -d の既定) でも、本文が JSON のオブジェクトなら JSON とみなす
	size_t i = req.body.find_first_not_of(" \t\r\n");
	if ((!ct || !_strnicmp(ct, "application/x-www-form-urlencoded", 33)) && i != std::string::npos && req.body[i] == '{')
		return 0;
	return -1;
}

static std::string LowerExt(const std::string& name)
{
	size_t d = name.rfind('.');
	size_t s = name.find_last_of("/\\");
	if (d == std::string::npos || (s != std::string::npos && d < s))
		return "";
	std::string e = name.substr(d);
	for (size_t i = 0; i < e.size(); i++)
		e[i] = char(tolower((unsigned char) e[i]));
	return e;
}

// ---------------------------------------------------------------------------
//	ドライブ
//
void WinUI::ApiEjectDisk(int dr)
{
	if (DiskMounted(dr) || diskinfo[dr].filename[0])
	{
		diskmgr->Unmount(dr);
		OpenDiskImage(dr, 0, false, 0, false);
	}
	if (!apidisk[dr].temp.empty())
	{
		DeleteFile(apidisk[dr].temp.c_str());		// アップロードしたものの変更は捨てる (仕様 §11.5)
		DeleteFile((apidisk[dr].temp + ".m88dbg").c_str());	// ディスクごとのデバッガの設定 (Save Settings per Disk) も
	}
	apidisk[dr] = ApiImageSource();
}

void WinUI::ApiDrives(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	const std::string& p = req.path;

	if (p == "/drives")
	{
		if (req.method != "GET")
			return res.Error(405, "method_not_allowed", "use GET");
		JsonWriter w;
		w.BeginObject().Key("drives").BeginArray();
		ApiDriveObject(w, 0);
		ApiDriveObject(w, 1);
		w.EndArray().EndObject();
		return res.Json(w.Get());
	}
	// /drives/{n}/...
	int dr = -1;
	std::string rest;
	if (p.size() >= 10 && p.compare(0, 8, "/drives/") == 0 && (p[8] == '0' || p[8] == '1') && p[9] == '/')
		dr = p[8] - '0', rest = p.substr(9);
	if (dr < 0)
		return res.Error(404, "not_found", "drive number must be 0 or 1");

	if (rest == "/eject")
	{
		if (req.method != "POST")
			return res.Error(405, "method_not_allowed", "use POST");
		ApiEjectDisk(dr);
		JsonWriter w;
		ApiDriveObject(w, dr);
		return res.Json(w.Get());
	}
	if (rest == "/image")
	{
		if (req.method != "GET")
			return res.Error(405, "method_not_allowed", "use GET");
		if (!diskinfo[dr].filename[0])
			return res.Error(404, "not_mounted", "no disk in the drive");
		core.Lock();
		diskmgr->Update();				// ゲストが書いた所をファイルに書いてから読む
		core.Unlock();
		std::string data;
		if (!diskmgr->ReadImageFile(dr, &data))
			return res.Error(500, "internal", "could not read the disk image file");
		res.type = "application/octet-stream";
		res.body = data;
		res.Header("X-Sha256", ApiSha256(data).c_str());
		char buf[16];
		int cur = diskmgr->GetCurrentDisk(dr);
		wsprintf(buf, "%d", cur < 0 ? 0 : cur);
		res.Header("X-Image-Index", buf);
		return;
	}
	if (rest != "/mount")
		return res.Error(404, "not_found", "unknown endpoint");
	if (req.method != "POST")
		return res.Error(405, "method_not_allowed", "use POST");

	int kind = BodyKind(req);
	if (kind < 0)
		return res.Error(415, "unsupported_media_type", "use application/json or application/octet-stream");

	std::string path, name, temp;
	int image = 0;
	bool readonly = false;
	if (kind == 0)
	{
		JsonValue body;
		std::string err;
		if (!JsonValue::Parse(req.body.data(), req.body.size(), &body, &err) || !body.IsObject())
			return res.Error(400, "bad_request", err.empty() ? "request body must be a JSON object" : err.c_str());
		const JsonValue* pv = body.Find("path");
		if (!pv || pv->type != JsonValue::t_string || pv->str.empty())
			return res.Error(400, "bad_request", "path is required");
		path = Utf8ToSjis(pv->str.c_str());
		if (const JsonValue* iv = body.Find("image"))
		{
			double d;
			if (!iv->GetNumber(&d) || d != floor(d) || d < 0)
				return res.Error(400, "bad_request", "image must be a non-negative integer");
			image = int(d);
		}
		if (const JsonValue* rv = body.Find("readonly"))
			readonly = rv->type == JsonValue::t_bool && rv->b;
		if (GetFileAttributes(path.c_str()) == INVALID_FILE_ATTRIBUTES)
			return res.Error(404, "file_not_found", "the file does not exist on the host");
	}
	else
	{
		if (req.body.empty())
			return res.Error(400, "invalid_image", "the body is empty");
		if (req.body.size() > maximage)
			return res.Error(413, "image_too_large", "the image is larger than 16MB");
		unsigned __int64 n = 0;
		if (const char* q = req.Query("image"))
		{
			char* e;
			n = _strtoui64(q, &e, 10);
			if (*e)
				return res.Error(400, "bad_request", "image must be a number");
		}
		image = int(n);
		if (const char* q = req.Query("name"))
			name = q;
		// 形式: FDX は頭が "FDX"、ほかは D88
		std::string ext = req.body.compare(0, 3, "FDX") == 0 ? ".fdx" : ".d88";
		temp = TempImagePath(dr ? "drive1" : "drive0", ext.c_str());
		if (!WriteFileAll(temp, req.body))
			return res.Error(500, "internal", "could not write a temporary file");
		path = temp;
	}

	// 入れ替える (前のアップロードの一時ファイルは消す)
	ApiEjectDisk(dr);
	bool ok = OpenDiskImage(dr, path.c_str(), readonly, image, false) && diskinfo[dr].filename[0];
	if (!ok && image > 0 && OpenDiskImage(dr, path.c_str(), readonly, 0, false) && diskinfo[dr].filename[0])
	{
		// 0 番なら開ける: 番号がファイルの中のイメージの数を超えている
		ApiEjectDisk(dr);
		if (!temp.empty())
			DeleteFile(temp.c_str());
		return res.Error(400, "out_of_range", "image is not less than the number of images in the file");
	}
	if (!ok)
	{
		ApiEjectDisk(dr);
		if (!temp.empty())
			DeleteFile(temp.c_str());
		return res.Error(400, "invalid_image", "not a disk image (.d88 / FDX) that M88gn can read");
	}
	if (!temp.empty())
	{
		apidisk[dr].upload = true;
		apidisk[dr].temp = temp;
		apidisk[dr].name = Utf8ToSjis(name.c_str());
	}
	JsonWriter w;
	ApiDriveObject(w, dr);
	res.Json(w.Get());
}

// ---------------------------------------------------------------------------
//	テープ
//
void WinUI::ApiEjectTape()
{
	core.Lock();
	tapemgr->Close();
	core.Unlock();
	OpenTapeImage("", false);
	if (!apitape.temp.empty())
	{
		DeleteFile(apitape.temp.c_str());
		DeleteFile((apitape.temp + ".m88dbg").c_str());
	}
	apitape = ApiImageSource();
}

void WinUI::ApiTape(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	const std::string& p = req.path;

	if (p == "/tape")
	{
		if (req.method != "GET")
			return res.Error(405, "method_not_allowed", "use GET");
		JsonWriter w;
		core.Lock();
		ApiTapeObject(w);
		core.Unlock();
		return res.Json(w.Get());
	}
	if (p == "/tape/eject" || p == "/tape/mount")
	{
		if (req.method != "POST")
			return res.Error(405, "method_not_allowed", "use POST");
		// テープの窓で編集して保存していない中身は、黙って捨てない
		if (tapemgr->IsModified())
			return res.Error(409, "tape_modified", "the tape has unsaved edits in M88gn (save or discard them in the Tape menu)");
	}
	if (p == "/tape/eject")
	{
		ApiEjectTape();
		JsonWriter w;
		ApiTapeObject(w);
		return res.Json(w.Get());
	}
	if (p == "/tape/image")
	{
		if (req.method != "GET")
			return res.Error(405, "method_not_allowed", "use GET");
		if (!tapefile[0])
			return res.Error(404, "not_mounted", "no tape");
		std::string data;
		if (!ReadFileAll(tapefile, &data))
			return res.Error(500, "internal", "could not read the tape image file");
		res.type = "application/octet-stream";
		res.body = data;
		res.Header("X-Sha256", ApiSha256(data).c_str());
		return;
	}
	if (p != "/tape/mount")
		return res.Error(404, "not_found", "unknown endpoint");

	int kind = BodyKind(req);
	if (kind < 0)
		return res.Error(415, "unsupported_media_type", "use application/json or application/octet-stream");
	std::string path, name, temp;
	bool readonly = false;
	if (kind == 0)
	{
		JsonValue body;
		std::string err;
		if (!JsonValue::Parse(req.body.data(), req.body.size(), &body, &err) || !body.IsObject())
			return res.Error(400, "bad_request", err.empty() ? "request body must be a JSON object" : err.c_str());
		const JsonValue* pv = body.Find("path");
		if (!pv || pv->type != JsonValue::t_string || pv->str.empty())
			return res.Error(400, "bad_request", "path is required");
		path = Utf8ToSjis(pv->str.c_str());
		if (const JsonValue* rv = body.Find("readonly"))
			readonly = rv->type == JsonValue::t_bool && rv->b;
		if (GetFileAttributes(path.c_str()) == INVALID_FILE_ATTRIBUTES)
			return res.Error(404, "file_not_found", "the file does not exist on the host");
	}
	else
	{
		if (req.body.empty())
			return res.Error(400, "invalid_image", "the body is empty");
		if (req.body.size() > maximage)
			return res.Error(413, "image_too_large", "the image is larger than 16MB");
		if (const char* q = req.Query("name"))
			name = q;
		// 形式: T88 は頭の文字で分かる。ほかは名前の拡張子 (.raw / .cmt)、無ければ .cmt
		std::string ext;
		if (req.body.compare(0, 18, "PC-8801 Tape Image") == 0)
			ext = ".t88";
		else
		{
			ext = LowerExt(name);
			if (ext != ".raw" && ext != ".cmt" && ext != ".t88")
				ext = ".cmt";
		}
		temp = TempImagePath("tape", ext.c_str());
		if (!WriteFileAll(temp, req.body))
			return res.Error(500, "internal", "could not write a temporary file");
		path = temp;
	}

	ApiEjectTape();
	OpenTapeImage(path.c_str(), readonly);
	if (!tapefile[0])
	{
		if (!temp.empty())
			DeleteFile(temp.c_str());
		return res.Error(400, "invalid_image", "not a tape image (.t88 / .cmt / .raw) that M88gn can read");
	}
	if (!temp.empty())
	{
		apitape.upload = true;
		apitape.temp = temp;
		apitape.name = Utf8ToSjis(name.c_str());
	}
	JsonWriter w;
	core.Lock();
	ApiTapeObject(w);
	core.Unlock();
	res.Json(w.Get());
}
