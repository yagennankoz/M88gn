// ---------------------------------------------------------------------------
//	M88gn: API (WinUI のうち、API の要求を処理する所)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------
//	仕様は tmp/m88gn-api-spec.md (段階 1)。要求はサーバーのスレッドから WM_M88_API で届き、
//	UI のスレッドで処理する。エミュレーションの状態を読み書きする間は core.Lock() を取る
//	(実行の区切りの間に入るので、直近の区切りの状態になる)

#include "headers.h"
#include "ui.h"
#include "apiserver.h"
#include "apijson.h"
#include "version.h"
#include "88config.h"
#include "resource.h"
#include "messages.h"
#include "misc.h"
#include "pc88/diskmgr.h"
#include "pc88/tapemgr.h"
#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")

using namespace PC8801;

static const char apisection[] = "API";
static const int apidefaultport = 18801;

// ---------------------------------------------------------------------------
//	設定 (M88.ini の [API])
//
void WinUI::ApiLoadSettings()
{
	const char* ini = GetM88IniPath();
	apienabled = GetPrivateProfileInt(apisection, "Enabled", 0, ini) != 0;
	apiport = GetPrivateProfileInt(apisection, "Port", apidefaultport, ini);
	if (apiport <= 0 || apiport > 65535)
		apiport = apidefaultport;
	GetPrivateProfileString(apisection, "Token", "", apitoken, sizeof(apitoken), ini);
}

void WinUI::ApiSaveSettings()
{
	const char* ini = GetM88IniPath();
	char buf[16];
	WritePrivateProfileString(apisection, "Enabled", apienabled ? "1" : "0", ini);
	wsprintf(buf, "%d", apiport);
	WritePrivateProfileString(apisection, "Port", buf, ini);
	WritePrivateProfileString(apisection, "Token", apitoken, ini);
}

// 設定どおりに待ち受けを始める・止める
void WinUI::ApiApply()
{
	apiserver.Stop();
	if (apienabled)
		apiserver.Start(hwnd, apiport, apitoken);
}

// ---------------------------------------------------------------------------
//	SHA-256 (Windows の BCrypt)
//
static std::string Sha256Hex(const void* data, size_t len)
{
	std::string out;
	BCRYPT_ALG_HANDLE alg = 0;
	if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, 0, 0) != 0)
		return out;
	UCHAR hash[32];
	BCRYPT_HASH_HANDLE hh = 0;
	bool ok = BCryptCreateHash(alg, &hh, 0, 0, 0, 0, 0) == 0
		   && BCryptHashData(hh, (PUCHAR) data, ULONG(len), 0) == 0
		   && BCryptFinishHash(hh, hash, sizeof(hash), 0) == 0;
	if (hh)
		BCryptDestroyHash(hh);
	if (ok)
	{
		static const char hx[] = "0123456789abcdef";
		for (int i = 0; i < 32; i++)
			out += hx[hash[i] >> 4], out += hx[hash[i] & 15];
	}
	BCryptCloseAlgorithmProvider(alg, 0);
	return out;
}

std::string ApiSha256(const std::string& data)
{
	return Sha256Hex(data.data(), data.size());
}

// ファイルを全部読む (大きさの上限は 64MB)
static bool ReadWholeFile(const char* path, std::string* out)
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

// ---------------------------------------------------------------------------
//	状態のオブジェクト
//
static const char* MachineMode(int basicmode)
{
	switch (basicmode)
	{
	case Config::N80:		return "N";			// ソースの N80 (0x00) は N-BASIC のモード
	case Config::N802:		return "N80";		// PC-8001mkII
	case Config::N80V2:		return "N80V2";		// PC-8001mkII SR
	case Config::N88V1:		return "V1S";
	case Config::N88V1H:	return "V1H";
	case Config::N88V2:		return "V2";
	case Config::N88V2CD:	return "V2CD";
	default:				return "unknown";
	}
}

void WinUI::ApiDriveObject(JsonWriter& w, int dr)
{
	w.BeginObject().Key("index").Int(dr);
	const DiskInfo& d = diskinfo[dr];
	if (!d.filename[0])
	{
		w.Key("mounted").Bool(false).EndObject();
		return;
	}
	w.Key("mounted").Bool(true);
	if (apidisk[dr].upload)
	{
		w.Key("source").Str("upload");
		if (!apidisk[dr].name.empty())
			w.Key("name").Str(SjisToUtf8(apidisk[dr].name.c_str()));
	}
	else
	{
		w.Key("source").Str("path");
		w.Key("path").Str(SjisToUtf8(d.filename));
	}
	int cur = diskmgr->GetCurrentDisk(dr);
	w.Key("image").Int(cur < 0 ? 0 : cur);
	w.Key("image_count").Int(diskmgr->GetNumDisks(dr));
	std::string data;
	core.Lock();
	diskmgr->Update();				// ゲストが書いた所をファイルに書いてから読む
	core.Unlock();
	if (diskmgr->ReadImageFile(dr, &data))
	{
		w.Key("size").UInt(data.size());
		w.Key("sha256").Str(Sha256Hex(data.data(), data.size()));
	}
	w.Key("writable").Bool(!d.readonly);
	w.EndObject();
}

void WinUI::ApiTapeObject(JsonWriter& w)
{
	w.BeginObject();
	if (!tapefile[0])
	{
		w.Key("mounted").Bool(false).EndObject();
		return;
	}
	w.Key("mounted").Bool(true);
	if (apitape.upload)
	{
		w.Key("source").Str("upload");
		if (!apitape.name.empty())
			w.Key("name").Str(SjisToUtf8(apitape.name.c_str()));
	}
	else
	{
		w.Key("source").Str("path");
		w.Key("path").Str(SjisToUtf8(tapefile));
	}
	std::string data;
	if (ReadWholeFile(tapefile, &data))
	{
		w.Key("size").UInt(data.size());
		w.Key("sha256").Str(Sha256Hex(data.data(), data.size()));
	}
	w.Key("position").UInt(tapemgr->GetTimeMs());
	w.Key("length").UInt(tapemgr->GetLengthMs());
	w.Key("playing").Bool(tapemgr->IsMotor() && !tapemgr->IsRecording());
	w.Key("recording").Bool(tapemgr->IsRecording());
	w.EndObject();
}

// 止まった理由 (仕様 §3)
const char* WinUI::ApiReason()
{
	Debugger* dbg = core.GetDebugger();
	if (!dbg->IsBroken())
		return "manual";			// Pause (メニュー・API) で止めた
	switch (dbg->GetBreakReason())
	{
	case Debugger::brk_exec:
	case Debugger::brk_ioread:
	case Debugger::brk_iowrite:		return "breakpoint";
	case Debugger::brk_memread:
	case Debugger::brk_memwrite:
	case Debugger::brk_pattern:		return "breakpoint";	// /breakpoints 1 つにまとめた (watchpoint は使わない)
	case Debugger::brk_step:		return "step";
	case Debugger::brk_frame:		return apimanualpause ? "manual" : "frame";
	default:						return "manual";
	}
}

// timedout: ステップ系の答えなら 0/1 (timed_out の欄を足す)、ほかは -1
void WinUI::ApiState(JsonWriter& w, int timedout)
{
	bool stopped = core.IsStopped();
	w.BeginObject();
	w.Key("status").Str(stopped ? "paused" : "running");
	w.Key("reason");
	if (stopped)
		w.Str(ApiReason());
	else
		w.Null();
	w.Key("frame").UInt(core.GetFrameCount());
	w.Key("cycles").UInt(core.GetCycleCount());
	w.Key("pc").BeginObject().Key("main").Int(core.GetCPU1()->GetPC() & 0xffff).Key("sub").Int(core.GetCPU2()->GetPC() & 0xffff).EndObject();
	w.Key("last_break");
	if (apilastbreak.empty())
		w.Null();
	else
		w.Raw(apilastbreak.c_str());
	w.Key("drives").BeginArray();
	ApiDriveObject(w, 0);
	ApiDriveObject(w, 1);
	w.EndArray();
	w.Key("tape");
	ApiTapeObject(w);
	if (timedout >= 0)
		w.Key("timed_out").Bool(timedout != 0);
	w.EndObject();
}

// ---------------------------------------------------------------------------
//	要求の振り分け
//
LRESULT WinUI::M88Api(HWND, WPARAM, LPARAM lp)
{
	ApiCall* call = reinterpret_cast<ApiCall*>(lp);
	if (call)
		ApiDispatch(call);
	return 0;
}

static bool BodyJson(const ApiRequest& req, ApiResponse& res, JsonValue* v)
{
	if (req.body.empty())
	{
		*v = JsonValue();
		v->type = JsonValue::t_object;
		return true;
	}
	std::string err;
	if (!JsonValue::Parse(req.body.data(), req.body.size(), v, &err))
	{
		res.Error(400, "bad_request", err.c_str());
		return false;
	}
	if (!v->IsObject())
	{
		res.Error(400, "bad_request", "request body must be a JSON object");
		return false;
	}
	return true;
}

void WinUI::ApiDispatch(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	const std::string& p = req.path;
	const std::string& m = req.method;

	if (p == "/info")
	{
		if (m != "GET")
			return res.Error(405, "method_not_allowed", "use GET");
		JsonWriter w;
		w.BeginObject();
		w.Key("api_version").Str("1.0");
		w.Key("app").BeginObject().Key("name").Str("M88gn").Key("version").Str(M88GN_VER_STRING).EndObject();
		w.Key("machine_mode").Str(MachineMode(config.basicmode));
		w.Key("screen").BeginObject().Key("width").Int(640).Key("height").Int(400).EndObject();
		w.Key("features").BeginArray().Str("state").Str("control").Str("speed").Str("keys").Str("registers").Str("memory")
		 .Str("text").Str("disasm").Str("screenshot").Str("drives").Str("tape").Str("upload").Str("openapi")
		 .Str("breakpoints").Str("steps").Str("events").Str("memory_write").Str("registers_write").Str("labels").Str("trace")
		 .Str("events_stream").Str("memory_find").Str("sublog").Str("video").Str("watches").EndArray();
		w.Key("breakpoint_spaces");
		ApiBreakpointSpaces(w);
		w.Key("spaces");
		ApiSpaceNames(w);
		w.Key("cpus").BeginArray().Str("main").Str("sub").EndArray();
		w.Key("key_names");
		ApiKeyNames(w);
		w.EndObject();
		return res.Json(w.Get());
	}
	if (p == "/openapi.yaml")
	{
		// API の決まり (docs/api.yaml を exe に埋め込んだもの)。servers の URL は今のポートに合わせる
		if (m != "GET")
			return res.Error(405, "method_not_allowed", "use GET");
		HRSRC hr = FindResource(hinst, MAKEINTRESOURCE(IDR_API_YAML), RT_RCDATA);
		HGLOBAL hg = hr ? LoadResource(hinst, hr) : 0;
		const char* data = hg ? (const char*) LockResource(hg) : 0;
		if (!data)
			return res.Error(500, "internal", "the API description is not in this build");
		std::string y(data, SizeofResource(hinst, hr));
		static const char defurl[] = "http://127.0.0.1:18801/v1";
		size_t at = y.find(defurl);
		if (at != std::string::npos)
		{
			char url[64];
			wsprintf(url, "http://127.0.0.1:%d/v1", apiport);
			y.replace(at, sizeof(defurl) - 1, url);
		}
		res.type = "application/yaml; charset=utf-8";
		res.body = y;
		return;
	}
	if (p == "/state")
	{
		if (m != "GET")
			return res.Error(405, "method_not_allowed", "use GET");
		JsonWriter w;
		core.Lock();
		ApiState(w);
		core.Unlock();
		return res.Json(w.Get());
	}
	if (p == "/run" || p == "/pause" || p == "/reset")
	{
		if (m != "POST")
			return res.Error(405, "method_not_allowed", "use POST");
		return ApiControl(call);
	}
	if (p == "/speed")
		return ApiSpeed(call);
	if (p == "/registers")
		return m == "PUT" ? ApiRegistersWrite(call) : ApiRegisters(call);
	if (p == "/memory")
		return m == "PUT" ? ApiMemoryWrite(call) : ApiMemory(call);
	if (p == "/memory/find")
		return ApiMemoryFind(call);
	if (p == "/events/stream")
		return ApiEventStream(call);
	if (p == "/sublog")
		return ApiSubLog(call);
	if (p == "/video")
		return ApiVideo(call);
	if (p == "/watches" || p.compare(0, 9, "/watches/") == 0)
		return ApiWatches(call);
	if (p == "/breakpoints" || p.compare(0, 13, "/breakpoints/") == 0)
		return ApiBreakpoints(call);
	if (p == "/step" || p == "/step-over" || p == "/step-out" || p == "/run-to")
		return ApiStep(call);
	if (p == "/events")
		return ApiEvents(call);
	if (p == "/labels" || p.compare(0, 8, "/labels/") == 0)
		return ApiLabels(call);
	if (p == "/trace")
		return ApiTrace(call);
	if (p == "/disasm")
		return ApiDisasm(call);
	if (p == "/text")
		return ApiText(call);
	if (p == "/keys")
		return ApiKeys(call);
	if (p == "/screenshot")
		return ApiScreenshot(call);
	if (p == "/drives" || p.compare(0, 8, "/drives/") == 0)
		return ApiDrives(call);
	if (p == "/tape" || p.compare(0, 6, "/tape/") == 0)
		return ApiTape(call);
	res.Error(404, "not_found", "unknown endpoint");
}

// ---------------------------------------------------------------------------
//	実行制御 (/run・/pause・/reset)
//
static const unsigned __int64 maxrunframes = 3600;		// /run {frames} の上限 (実時間で 60 秒分)

void WinUI::ApiControl(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	const std::string& p = req.path;

	// 2 回目から: 止まるのを待っている
	if (call->phase > 0)
	{
		if (!core.IsStopped())
		{
			res.wait = true;
			return;
		}
		// 止まった。WM_M88_DEBUGBREAK より先にここへ来ることがあるので、本体の表示もここで合わせる
		M88DebugBreak(hwnd, 0, 0);
		JsonWriter w;
		core.Lock();
		ApiState(w);
		core.Unlock();
		return res.Json(w.Get());
	}

	JsonValue body;
	if (!BodyJson(req, res, &body))
		return;

	if (p == "/run")
	{
		const JsonValue* fv = body.Find("frames");
		unsigned __int64 frames = 0;
		if (fv && !fv->IsNull())
		{
			double d;
			if (!fv->GetNumber(&d) || d != floor(d))
				return res.Error(400, "bad_request", "frames must be an integer");
			if (d < 1 || d > double(maxrunframes))
				return res.Error(400, "out_of_range", "frames must be 1 to 3600");
			frames = (unsigned __int64) d;
		}
		apimanualpause = false;
		if (frames)
		{
			core.Lock();
			core.SetFrameStop(core.GetFrameCount() + frames);
			core.Unlock();
		}
		if (core.IsStopped())
			SendMessage(hwnd, WM_COMMAND, IDM_DBG_PLAY, 0);
		if (frames)
		{
			// 止まるまで待つ (1 フレーム 1/60 秒。遅い設定でも待てるよう余裕を見る)
			res.wait = true;
			res.waitms = 5;
			res.deadline = GetTickCount() + 10000 + DWORD(frames) * 100;
			return;
		}
	}
	else if (p == "/pause")
	{
		if (!core.IsStopped())
		{
			// 次の VSync (フレームの境目) で止める
			apimanualpause = true;
			core.Lock();
			core.SetFrameStop(core.GetFrameCount() + 1);
			core.Unlock();
			res.wait = true;
			res.waitms = 2;
			res.deadline = GetTickCount() + 5000;
			return;
		}
	}
	else if (p == "/reset")
	{
		const JsonValue* hv = body.Find("hard");
		if (hv && hv->type != JsonValue::t_bool && !hv->IsNull())
			return res.Error(400, "bad_request", "hard must be true or false");
		// hard: 電源の入れ直し (メモリを起動時の値にしてからリセット)。省略・false はふつうのリセット (メモリは残る)。
		// 止まっている間なら、リセットの後も止めたまま (起動の最初の命令から調べられるように)
		ApiKeysClear();			// 押したままのキーはリセットで離す (仕様 §11.4)
		if (hv && hv->b)
			PowerCycle(false);
		else
		{
			keyif.ApplyConfig(&config);
			core.ApplyConfig(&config);
			core.Reset();
			ApiOnReset(false);
		}
	}

	JsonWriter w;
	core.Lock();
	ApiState(w);
	core.Unlock();
	res.Json(w.Get());
}

// ---------------------------------------------------------------------------
//	設定の窓 (Tools → API server...)
//
static void ApiShowStatus(HWND dlg, ApiServer& server, bool enabled)
{
	ApiServer::Status st = server.GetStatus();
	char buf[512];
	if (st.listening)
	{
		char last[200] = "-";
		if (!st.last.empty())
		{
			DWORD ago = (GetTickCount() - st.lasttime) / 1000;
			wsprintf(last, "%s  (%us ago)", st.last.c_str(), unsigned(ago));
		}
		wsprintf(buf, "Listening on 127.0.0.1:%d\r\nRequests: %u   Connections: %d\r\nLast: %s",
				 st.port, st.requests, st.clients, last);
	}
	else if (!st.error.empty())
		wsprintf(buf, "Not listening: %s", st.error.c_str());
	else
		lstrcpy(buf, enabled ? "Not listening" : "Disabled");
	char old[512];
	GetDlgItemText(dlg, IDC_API_STATUS, old, sizeof(old));
	if (lstrcmp(old, buf))
		SetDlgItemText(dlg, IDC_API_STATUS, buf);
	char url[64];
	wsprintf(url, "http://127.0.0.1:%d/v1", st.listening ? st.port : GetDlgItemInt(dlg, IDC_API_PORT, 0, FALSE));
	GetDlgItemText(dlg, IDC_API_URL, old, sizeof(old));
	if (lstrcmp(old, url))
		SetDlgItemText(dlg, IDC_API_URL, url);
}

INT_PTR CALLBACK WinUI::ApiDlgProc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp)
{
	WinUI* ui = (WinUI*) GetWindowLongPtr(dlg, DWLP_USER);
	switch (msg)
	{
	case WM_INITDIALOG:
		ui = (WinUI*) lp;
		SetWindowLongPtr(dlg, DWLP_USER, lp);
		CheckDlgButton(dlg, IDC_API_ENABLE, ui->apienabled ? BST_CHECKED : BST_UNCHECKED);
		SetDlgItemInt(dlg, IDC_API_PORT, ui->apiport, FALSE);
		SendDlgItemMessage(dlg, IDC_API_PORT, EM_LIMITTEXT, 5, 0);
		SetDlgItemText(dlg, IDC_API_TOKEN, ui->apitoken);
		SendDlgItemMessage(dlg, IDC_API_TOKEN, EM_LIMITTEXT, sizeof(ui->apitoken) - 1, 0);
		ApiShowStatus(dlg, ui->apiserver, ui->apienabled);
		SetTimer(dlg, 1, 500, 0);
		return TRUE;

	case WM_TIMER:
		if (ui)
			ApiShowStatus(dlg, ui->apiserver, ui->apienabled);
		return TRUE;

	case WM_COMMAND:
		switch (LOWORD(wp))
		{
		case IDC_API_SHOWTOKEN:
			{
				// トークンを見せる・伏せる
				bool show = IsDlgButtonChecked(dlg, IDC_API_SHOWTOKEN) == BST_CHECKED;
				SendDlgItemMessage(dlg, IDC_API_TOKEN, EM_SETPASSWORDCHAR, show ? 0 : (WPARAM) '*', 0);
				InvalidateRect(GetDlgItem(dlg, IDC_API_TOKEN), 0, TRUE);
			}
			return TRUE;
		case IDOK:
		case IDC_API_APPLY:
			{
				BOOL ok;
				int port = GetDlgItemInt(dlg, IDC_API_PORT, &ok, FALSE);
				if (!ok || port < 1 || port > 65535)
				{
					MessageBox(dlg, "Port must be 1 to 65535.", "API server", MB_ICONEXCLAMATION | MB_OK);
					return TRUE;
				}
				char token[sizeof(ui->apitoken)];
				GetDlgItemText(dlg, IDC_API_TOKEN, token, sizeof(token));
				bool en = IsDlgButtonChecked(dlg, IDC_API_ENABLE) == BST_CHECKED;
				bool changed = en != ui->apienabled || port != ui->apiport || lstrcmp(token, ui->apitoken);
				ui->apienabled = en;
				ui->apiport = port;
				lstrcpy(ui->apitoken, token);
				ui->ApiSaveSettings();
				if (changed || (en && !ui->apiserver.IsRunning()))
					ui->ApiApply();
				ApiShowStatus(dlg, ui->apiserver, ui->apienabled);
				if (LOWORD(wp) == IDOK)
					EndDialog(dlg, IDOK);
			}
			return TRUE;
		case IDCANCEL:
			EndDialog(dlg, IDCANCEL);
			return TRUE;
		}
		break;

	case WM_DESTROY:
		KillTimer(dlg, 1);
		break;
	}
	return FALSE;
}

void WinUI::ApiSettingsDialog()
{
	SetGUIFlag(true);
	DialogBoxParam(hinst, MAKEINTRESOURCE(IDD_API_SETTINGS), hwnd, ApiDlgProc, (LPARAM) this);
	SetGUIFlag(false);
}
