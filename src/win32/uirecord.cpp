// ---------------------------------------------------------------------------
//	M88gn: 録音・録画 (WinUI のうち、Record の窓から使う部分)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------
//	Tools → Record... で Record の窓を開き、そこで録音 (WAV) か録画 (MP4) を選んで始める・止める。
//	ファイルは「保存先のフォルダー\ファイル名の頭 + 日時」。録っている間に Record の窓が見えなければ、
//	画面の右上に「● REC」を半透明で重ねる (別の窓なので、録画の絵には入らない)
//

#include "headers.h"
#include "resource.h"
#include "ui.h"
#include "status.h"
#include "dpi.h"
#include "misc.h"
#include "88config.h"
#include "videorec.h"
#include <shlobj.h>
#include <string>

using namespace PC8801;

static const char recsection[] = "Record";

// ---------------------------------------------------------------------------
//	設定 (M88.ini の [Record])
//
int WinUI::GetRecordKind()
{
	return GetPrivateProfileInt(recsection, "Kind", 0, GetM88IniPath()) ? 1 : 0;
}

void WinUI::SetRecordKind(int kind)
{
	WritePrivateProfileString(recsection, "Kind", kind ? "1" : "0", GetM88IniPath());
}

static std::string RecordFolder()
{
	char buf[MAX_PATH];
	GetPrivateProfileString(recsection, "Folder", "", buf, sizeof(buf), GetM88IniPath());
	if (!buf[0])
	{
		// 既定は M88.exe のフォルダー
		GetModuleFileName(0, buf, sizeof(buf));
		char* p = strrchr(buf, '\\');
		if (p)
			*p = 0;
	}
	return buf;
}

static std::string RecordPrefix()
{
	char buf[64];
	GetPrivateProfileString(recsection, "Prefix", "M88_", buf, sizeof(buf), GetM88IniPath());
	return buf;
}

// 次に録るときのファイル名 (フォルダー無し)
std::string WinUI::RecordNextName()
{
	SYSTEMTIME t;
	GetLocalTime(&t);
	char buf[96];
	wsprintf(buf, "%s%.4d%.2d%.2d_%.2d%.2d%.2d.%s", RecordPrefix().c_str(), t.wYear, t.wMonth, t.wDay,
			 t.wHour, t.wMinute, t.wSecond, GetRecordKind() ? "mp4" : "wav");
	return buf;
}

bool WinUI::CanRecordVideo()
{
	return draw.CanCrtFilter();
}

bool WinUI::RecordActive()
{
	return core.GetSound()->IsDumping() || videorecorder.IsActive();
}

DWORD WinUI::RecordSeconds()
{
	return RecordActive() ? (GetTickCount() - recstart) / 1000 : 0;
}

const char* WinUI::RecordFileName()
{
	const char* p = strrchr(recfile.c_str(), '\\');
	return p ? p + 1 : recfile.c_str();
}

// ---------------------------------------------------------------------------
//	始める・止める
//
void WinUI::RecordToggle()
{
	if (RecordActive())
	{
		if (core.GetSound()->IsDumping())
			core.GetSound()->DumpEnd();
		if (videorecorder.IsActive())
		{
			core.Lock();			// 絵と音を渡している最中に終えないように
			videorecorder.Stop();
			core.Unlock();
		}
		recwin.Refresh();
		UpdateRecordOverlay();
		return;
	}
	int kind = GetRecordKind();
	if (kind && !CanRecordVideo())
	{
		statusdisplay.Show(100, 4000, "Video recording needs Direct3D 11 drawing");
		return;
	}
	std::string folder = RecordFolder();
	CreateDirectory(folder.c_str(), 0);
	std::string path = folder + "\\" + RecordNextName();
	bool ok;
	if (kind)
	{
		int mode = GetPrivateProfileInt("M88p2 for Windows", "VideoMode", 0, GetM88IniPath()) ? VideoRecorder::raw : VideoRecorder::filtered;
		int fps = GetPrivateProfileInt("M88p2 for Windows", "VideoFps", 60, GetM88IniPath());
		core.Lock();
		ok = videorecorder.Prepare(path.c_str(), mode, fps);
		core.Unlock();
		if (!ok)
			statusdisplay.Show(100, 5000, "Cannot start video recording: %s", videorecorder.GetError());
	}
	else
	{
		std::vector<char> p(path.begin(), path.end());
		p.push_back(0);
		ok = core.GetSound()->DumpBegin(&p[0]);
		if (!ok)
			statusdisplay.Show(100, 5000, "Cannot start sound recording: %s", path.c_str());
	}
	if (ok)
	{
		recfile = path;
		recstart = GetTickCount();
	}
	recwin.Refresh();
	UpdateRecordOverlay();
}

// ---------------------------------------------------------------------------
//	設定の窓
//
static INT_PTR CALLBACK RecSettingsProc(HWND hdlg, UINT msg, WPARAM wp, LPARAM)
{
	const char* ini = GetM88IniPath();
	switch (msg)
	{
	case WM_INITDIALOG:
		{
			SetDlgItemText(hdlg, IDC_REC_FOLDER, RecordFolder().c_str());
			SetDlgItemText(hdlg, IDC_REC_PREFIX, RecordPrefix().c_str());
			SendDlgItemMessage(hdlg, IDC_REC_PREFIX, EM_LIMITTEXT, 40, 0);
			bool raw = GetPrivateProfileInt("M88p2 for Windows", "VideoMode", 0, ini) != 0;
			CheckRadioButton(hdlg, IDC_REC_FILTERED, IDC_REC_RAW, raw ? IDC_REC_RAW : IDC_REC_FILTERED);
			HWND cb = GetDlgItem(hdlg, IDC_REC_FPS);
			static const char* const fpss[4] = { "60 fps", "30 fps", "20 fps", "15 fps" };
			for (int i = 0; i < 4; i++)
				SendMessage(cb, CB_ADDSTRING, 0, (LPARAM) fpss[i]);
			int fps = GetPrivateProfileInt("M88p2 for Windows", "VideoFps", 60, ini);
			SendMessage(cb, CB_SETCURSEL, fps == 30 ? 1 : fps == 20 ? 2 : fps == 15 ? 3 : 0, 0);
		}
		return TRUE;

	case WM_COMMAND:
		switch (LOWORD(wp))
		{
		case IDC_REC_BROWSE:
			{
				HRESULT hr = CoInitializeEx(0, COINIT_APARTMENTTHREADED);
				BROWSEINFO bi;
				memset(&bi, 0, sizeof(bi));
				char name[MAX_PATH];
				bi.hwndOwner = hdlg;
				bi.pszDisplayName = name;
				bi.lpszTitle = "Folder to save recordings";
				bi.ulFlags = BIF_RETURNONLYFSDIRS | 0x40;		// BIF_NEWDIALOGSTYLE
				LPITEMIDLIST id = SHBrowseForFolder(&bi);
				if (id)
				{
					char path[MAX_PATH];
					if (SHGetPathFromIDList(id, path))
						SetDlgItemText(hdlg, IDC_REC_FOLDER, path);
					CoTaskMemFree(id);
				}
				if (SUCCEEDED(hr))
					CoUninitialize();
			}
			return TRUE;

		case IDOK:
			{
				char buf[MAX_PATH];
				GetDlgItemText(hdlg, IDC_REC_FOLDER, buf, sizeof(buf));
				WritePrivateProfileString(recsection, "Folder", buf, ini);
				GetDlgItemText(hdlg, IDC_REC_PREFIX, buf, sizeof(buf));
				// ファイル名に使えない字は _ に
				for (char* p = buf; *p; p++)
					if (strchr("\\/:*?\"<>|", *p))
						*p = '_';
				WritePrivateProfileString(recsection, "Prefix", buf, ini);
				WritePrivateProfileString("M88p2 for Windows", "VideoMode", IsDlgButtonChecked(hdlg, IDC_REC_RAW) ? "1" : "0", ini);
				static const char* const fpsv[4] = { "60", "30", "20", "15" };
				int sel = int(SendDlgItemMessage(hdlg, IDC_REC_FPS, CB_GETCURSEL, 0, 0));
				WritePrivateProfileString("M88p2 for Windows", "VideoFps", fpsv[Limit(sel, 3, 0)], ini);
				EndDialog(hdlg, IDOK);
			}
			return TRUE;

		case IDCANCEL:
			EndDialog(hdlg, IDCANCEL);
			return TRUE;
		}
		break;

	case WM_CLOSE:
		EndDialog(hdlg, IDCANCEL);
		return TRUE;
	}
	return FALSE;
}

void WinUI::RecordSettings(HWND parent)
{
	if (RecordActive())
		return;
	SetGUIFlag(true);
	DialogBox(hinst, MAKEINTRESOURCE(IDD_RECORD_SETTINGS), parent ? parent : hwnd, RecSettingsProc);
	SetGUIFlag(false);
	recwin.Refresh();
}

// ---------------------------------------------------------------------------
//	録っている間の知らせ (Record の窓が見えないとき、画面の右上に半透明で「● REC 時間」)。
//	別の窓なので、録画の絵 (Direct3D 11 で描いた絵) には入らない
//
static const char recovclass[] = "M88gn RecordOverlay";

static LRESULT CALLBACK RecOverlayProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
	if (msg == WM_NCHITTEST)
		return HTTRANSPARENT;
	if (msg == WM_PAINT)
	{
		PAINTSTRUCT ps;
		HDC hdc = BeginPaint(hw, &ps);
		RECT cr;
		GetClientRect(hw, &cr);
		int d = Dpi::GetForWindow(hw);
		HBRUSH bg = CreateSolidBrush(RGB(24, 24, 24));
		FillRect(hdc, &cr, bg);
		DeleteObject(bg);
		int h = cr.bottom, dot = MulDiv(12, d, 96), m = MulDiv(9, d, 96);
		HBRUSH red = CreateSolidBrush(RGB(230, 30, 30));
		HGDIOBJ ob = SelectObject(hdc, red), op = SelectObject(hdc, GetStockObject(NULL_PEN));
		Ellipse(hdc, m, (h - dot) / 2, m + dot, (h + dot) / 2);
		SelectObject(hdc, ob), SelectObject(hdc, op);
		DeleteObject(red);
		char text[64];
		GetWindowText(hw, text, sizeof(text));
		NONCLIENTMETRICSW ncm;
		Dpi::GetNonClientMetrics(&ncm, d);
		LOGFONTW lf = ncm.lfMessageFont;
		lf.lfWeight = FW_BOLD;
		HFONT f = CreateFontIndirectW(&lf);
		HGDIOBJ of = SelectObject(hdc, f);
		SetBkMode(hdc, TRANSPARENT);
		SetTextColor(hdc, RGB(255, 255, 255));
		RECT tr = { m + dot + MulDiv(7, d, 96), 0, cr.right, h };
		DrawText(hdc, text, -1, &tr, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX);
		SelectObject(hdc, of);
		DeleteObject(f);
		EndPaint(hw, &ps);
		return 0;
	}
	return DefWindowProc(hw, msg, wp, lp);
}

void WinUI::UpdateRecordOverlay()
{
	bool show = RecordActive() && !recwin.IsVisibleNow() && hwnd && !IsIconic(hwnd) && IsWindowVisible(hwnd);
	if (!show)
	{
		if (hwndrecov)
			ShowWindow(hwndrecov, SW_HIDE);
		return;
	}
	int d = Dpi::GetForWindow(hwnd);
	if (!hwndrecov)
	{
		WNDCLASS wc;
		memset(&wc, 0, sizeof(wc));
		wc.lpfnWndProc = RecOverlayProc;
		wc.hInstance = hinst;
		wc.hCursor = LoadCursor(0, IDC_ARROW);
		wc.lpszClassName = recovclass;
		RegisterClass(&wc);
		hwndrecov = CreateWindowEx(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
								   recovclass, "", WS_POPUP, 0, 0, 10, 10, hwnd, 0, hinst, 0);
		if (!hwndrecov)
			return;
		SetLayeredWindowAttributes(hwndrecov, 0, 200, LWA_ALPHA);
	}
	// 画面 (PC-8801 の絵の所) の右上
	RECT v;
	if (dockactive && !fullscreen)
		dock.GetView(&v);
	else
	{
		GetClientRect(hwnd, &v);
		if (!fullscreen)
			v.top += TitleHeight();
	}
	POINT p = { v.right, v.top };
	ClientToScreen(hwnd, &p);
	int w = MulDiv(118, d, 96), h = MulDiv(30, d, 96), m = MulDiv(10, d, 96);
	char text[32];
	DWORD sec = RecordSeconds();
	wsprintf(text, "REC %d:%.2d", int(sec / 60), int(sec % 60));
	char old[32];
	GetWindowText(hwndrecov, old, sizeof(old));
	if (lstrcmp(old, text))
	{
		SetWindowText(hwndrecov, text);
		InvalidateRect(hwndrecov, 0, FALSE);
	}
	SetWindowPos(hwndrecov, 0, p.x - w - m, p.y + m, w, h, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
}
