// ---------------------------------------------------------------------------
//	M88gn: 録音・録画の窓 (Tools → Record...)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------

#include "headers.h"
#include "recwin.h"
#include "ui.h"
#include "dpi.h"
#include "misc.h"
#include "uitheme.h"
#include "88config.h"

#ifndef WM_DPICHANGED
#define WM_DPICHANGED	0x02e0
#endif

static const char classname[] = "M88gn RecordWindow";
static const char section[] = "RecordWindow";

static COLORREF Blend(COLORREF a, COLORREF b, int t)
{
	return RGB((GetRValue(a) * (256 - t) + GetRValue(b) * t) >> 8,
			   (GetGValue(a) * (256 - t) + GetGValue(b) * t) >> 8,
			   (GetBValue(a) * (256 - t) + GetBValue(b) * t) >> 8);
}

// テーマの色 (テープの窓と同じ決め方)
static COLORREF TC(int index)
{
	if (Theme::Get() == Theme::system)
		return GetSysColor(index);
	const Theme::Colors& c = Theme::C();
	switch (index)
	{
	case COLOR_WINDOW:			return c.tabselbg;
	case COLOR_WINDOWTEXT:
	case COLOR_BTNTEXT:			return c.stripfg;
	case COLOR_GRAYTEXT:		return c.stripgray;
	case COLOR_3DSHADOW:		return Theme::Mix(c.tabselbg, c.stripfg, 70);
	case COLOR_BTNFACE:			return Theme::Mix(c.tabselbg, c.stripfg, 20);
	case COLOR_HIGHLIGHT:		return c.tabaccent;
	}
	return GetSysColor(index);
}

RecordWindow::RecordWindow()
: hinst(0), owner(0), hwnd(0), ui(0), visible(false), dpi(96), posx(0), posy(0), width(0), height(0), placed(false),
  fnormal(0), fbig(0), hover(hit_none), press(hit_none), tracking(false)
{
	SetRectEmpty(&rcrec), SetRectEmpty(&rcsound), SetRectEmpty(&rcvideo), SetRectEmpty(&rcsettings), SetRectEmpty(&rcstatus);
}

RecordWindow::~RecordWindow()
{
	if (hwnd)
		DestroyWindow(hwnd);
}

bool RecordWindow::Init(HINSTANCE hi, HWND own, WinUI* u)
{
	hinst = hi, owner = own, ui = u;
	WNDCLASS wc;
	memset(&wc, 0, sizeof(wc));
	wc.lpfnWndProc = WndProcGate;
	wc.hInstance = hinst;
	wc.hCursor = LoadCursor(0, IDC_ARROW);
	wc.lpszClassName = classname;
	RegisterClass(&wc);
	const char* ini = PC8801::GetM88IniPath();
	posx = GetPrivateProfileInt(section, "X", 0, ini);
	posy = GetPrivateProfileInt(section, "Y", 0, ini);
	width = GetPrivateProfileInt(section, "W", 0, ini);
	height = GetPrivateProfileInt(section, "H", 0, ini);
	placed = width > 0 && height > 0;
	return true;
}

void RecordWindow::SavePlacement()
{
	if (hwnd && !docked)
	{
		RECT r;
		GetWindowRect(hwnd, &r);
		posx = r.left, posy = r.top, width = r.right - r.left, height = r.bottom - r.top;
		placed = true;
	}
	if (!placed)
		return;
	const char* ini = PC8801::GetM88IniPath();
	char buf[16];
	wsprintf(buf, "%d", posx);	WritePrivateProfileString(section, "X", buf, ini);
	wsprintf(buf, "%d", posy);	WritePrivateProfileString(section, "Y", buf, ini);
	wsprintf(buf, "%d", width);	WritePrivateProfileString(section, "W", buf, ini);
	wsprintf(buf, "%d", height);	WritePrivateProfileString(section, "H", buf, ini);
}

void RecordWindow::DockFloatRect(RECT* r)
{
	if (placed)
		SetRect(r, posx, posy, posx + width, posy + height);
	else
		SetRectEmpty(r);
}

void RecordWindow::Create()
{
	const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME;
	const DWORD exstyle = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
	int d = Dpi::GetForWindow(owner);
	int x = posx, y = posy, w = width, h = height;
	if (placed)
	{
		POINT c = { x + w / 2, y + h / 2 };
		if (!MonitorFromPoint(c, MONITOR_DEFAULTTONULL))
			placed = false;
	}
	if (!placed)
	{
		w = MulDiv(330, d, 96), h = MulDiv(170, d, 96);
		RECT ro;
		GetWindowRect(owner, &ro);
		x = ro.right - w, y = ro.top + MulDiv(60, d, 96);
	}
	hwnd = CreateWindowEx(exstyle, classname, "Record", style, x, y, w, h, owner, 0, hinst, this);
}

void RecordWindow::Show(bool show)
{
	visible = show;
	if (!show)
	{
		if (hwnd)
			DestroyWindow(hwnd);
		return;
	}
	bool created = false;
	if (!hwnd)
		Create(), created = true;
	if (!hwnd)
		return;
	SetTimer(hwnd, timerid, interval, 0);
	ShowWindow(hwnd, SW_SHOWNOACTIVATE);
	if (created)
		DockShown();
	InvalidateRect(hwnd, 0, FALSE);
}

bool RecordWindow::IsVisibleNow()
{
	if (!hwnd || !IsWindowVisible(hwnd))
		return false;
	// ペインに入っていて、ペインが閉じていれば見えていない
	for (HWND p = GetParent(hwnd); p; p = GetParent(p))
		if (!IsWindowVisible(p))
			return false;
	return true;
}

void RecordWindow::Refresh()
{
	if (hwnd)
		InvalidateRect(hwnd, 0, FALSE);
}

void RecordWindow::MakeFonts()
{
	if (fnormal) DeleteObject(fnormal);
	if (fbig) DeleteObject(fbig);
	NONCLIENTMETRICSW ncm;
	Dpi::GetNonClientMetrics(&ncm, dpi);
	LOGFONTW lf = ncm.lfMessageFont;
	fnormal = CreateFontIndirectW(&lf);
	lf.lfWeight = FW_BOLD;
	fbig = CreateFontIndirectW(&lf);
}

void RecordWindow::Layout()
{
	if (!hwnd)
		return;
	RECT cr;
	GetClientRect(hwnd, &cr);
	int m = S(10);
	int bs = S(54);
	SetRect(&rcrec, m, m, m + bs, m + bs);
	int x = rcrec.right + S(16), rh = S(24);
	SetRect(&rcsound, x, m, cr.right - m, m + rh);
	SetRect(&rcvideo, x, m + rh, cr.right - m, m + 2 * rh);
	int bw = S(90), bh = S(26);
	SetRect(&rcsettings, cr.right - m - bw, cr.bottom - m - bh, cr.right - m, cr.bottom - m);
	SetRect(&rcstatus, m, rcrec.bottom + S(8), cr.right - m, rcsettings.top - S(4));
}

int RecordWindow::Hit(int x, int y)
{
	POINT pt = { x, y };
	if (PtInRect(&rcrec, pt)) return hit_record;
	if (PtInRect(&rcsound, pt)) return hit_sound;
	if (PtInRect(&rcvideo, pt)) return hit_video;
	if (PtInRect(&rcsettings, pt)) return hit_settings;
	return hit_none;
}

void RecordWindow::Click(int item)
{
	if (!ui)
		return;
	switch (item)
	{
	case hit_record:
		ui->RecordToggle();
		break;
	case hit_sound:
	case hit_video:
		if (!ui->RecordActive())
			ui->SetRecordKind(item == hit_video ? 1 : 0);
		break;
	case hit_settings:
		ui->RecordSettings(hwnd);
		break;
	}
	InvalidateRect(hwnd, 0, FALSE);
}

void RecordWindow::Paint(HDC hdcw)
{
	RECT cr;
	GetClientRect(hwnd, &cr);
	HDC hdc = CreateCompatibleDC(hdcw);
	HBITMAP bmp = CreateCompatibleBitmap(hdcw, Max(1, int(cr.right)), Max(1, int(cr.bottom)));
	HGDIOBJ ob = SelectObject(hdc, bmp);
	COLORREF bg = TC(COLOR_WINDOW), fg = TC(COLOR_WINDOWTEXT), gray = TC(COLOR_GRAYTEXT), hl = TC(COLOR_HIGHLIGHT);
	HBRUSH b = CreateSolidBrush(bg);
	FillRect(hdc, &cr, b);
	DeleteObject(b);
	SetBkMode(hdc, TRANSPARENT);

	bool active = ui && ui->RecordActive();
	int kind = ui ? ui->GetRecordKind() : 0;
	bool canvideo = ui && ui->CanRecordVideo();

	// RECORD / STOP のボタン (丸いボタンに、止まっていれば赤い丸、録っていれば四角)
	{
		RECT r = rcrec;
		COLORREF face = TC(COLOR_BTNFACE);
		if (press == hit_record && hover == hit_record)
			face = Blend(face, hl, 96);
		else if (hover == hit_record)
			face = Blend(face, hl, 40);
		HBRUSH fb = CreateSolidBrush(face);
		HPEN pen = CreatePen(PS_SOLID, S(1), hover == hit_record ? hl : TC(COLOR_3DSHADOW));
		HGDIOBJ obr = SelectObject(hdc, fb), opn = SelectObject(hdc, pen);
		Ellipse(hdc, r.left, r.top, r.right, r.bottom);
		SelectObject(hdc, obr), SelectObject(hdc, opn);
		DeleteObject(fb), DeleteObject(pen);
		int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
		int sz = (r.right - r.left) * 3 / 10;
		HBRUSH red = CreateSolidBrush(RGB(220, 30, 30));
		HGDIOBJ orb = SelectObject(hdc, red);
		HGDIOBJ onp = SelectObject(hdc, GetStockObject(NULL_PEN));
		if (active)
			RoundRect(hdc, cx - sz, cy - sz, cx + sz, cy + sz, S(4), S(4));		// 止める (四角)
		else
			Ellipse(hdc, cx - sz, cy - sz, cx + sz, cy + sz);					// 録る (赤い丸)
		SelectObject(hdc, orb), SelectObject(hdc, onp);
		DeleteObject(red);
	}

	// 録音・録画の選択
	SelectObject(hdc, fnormal);
	for (int k = 0; k < 2; k++)
	{
		RECT r = k ? rcvideo : rcsound;
		bool en = !active && (k == 0 || canvideo);
		bool on = kind == k;
		int d = S(14), cy = (r.top + r.bottom) / 2;
		HPEN pen = CreatePen(PS_SOLID, S(1), en ? (hover == (k ? hit_video : hit_sound) ? hl : fg) : gray);
		HGDIOBJ opn = SelectObject(hdc, pen), obr = SelectObject(hdc, GetStockObject(NULL_BRUSH));
		Ellipse(hdc, r.left, cy - d / 2, r.left + d, cy + d / 2);
		SelectObject(hdc, opn), SelectObject(hdc, obr);
		DeleteObject(pen);
		if (on)
		{
			HBRUSH dot = CreateSolidBrush(en ? hl : gray);
			HGDIOBJ o2 = SelectObject(hdc, dot), o3 = SelectObject(hdc, GetStockObject(NULL_PEN));
			int q = S(4);
			Ellipse(hdc, r.left + q, cy - d / 2 + q, r.left + d - q + 1, cy + d / 2 - q + 1);
			SelectObject(hdc, o2), SelectObject(hdc, o3);
			DeleteObject(dot);
		}
		RECT tr = { r.left + d + S(8), r.top, r.right, r.bottom };
		SetTextColor(hdc, en ? fg : gray);
		DrawText(hdc, k ? (canvideo ? "Video (MP4)" : "Video (MP4)  - Direct3D 11 only") : "Sound (WAV)", -1, &tr,
				 DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_END_ELLIPSIS);
	}

	// 状態
	{
		char buf[MAX_PATH + 64];
		if (active)
		{
			DWORD sec = ui->RecordSeconds();
			wsprintf(buf, "Recording %d:%.2d  %s", int(sec / 60), int(sec % 60), ui->RecordFileName());
			SetTextColor(hdc, RGB(220, 30, 30));
		}
		else
		{
			std::string next = ui ? ui->RecordNextName() : std::string();
			wsprintf(buf, "Ready.  Next: %s", next.c_str());
			SetTextColor(hdc, gray);
		}
		DrawText(hdc, buf, -1, &rcstatus, DT_SINGLELINE | DT_VCENTER | DT_LEFT | DT_NOPREFIX | DT_PATH_ELLIPSIS);
	}

	// 設定のボタン
	{
		RECT r = rcsettings;
		bool en = !active;
		COLORREF face = TC(COLOR_BTNFACE);
		if (en && hover == hit_settings)
			face = Blend(face, hl, press == hit_settings ? 96 : 40);
		HBRUSH fb = CreateSolidBrush(face);
		HPEN pen = CreatePen(PS_SOLID, 1, en && hover == hit_settings ? hl : TC(COLOR_3DSHADOW));
		HGDIOBJ obr = SelectObject(hdc, fb), opn = SelectObject(hdc, pen);
		RoundRect(hdc, r.left, r.top, r.right, r.bottom, S(6), S(6));
		SelectObject(hdc, obr), SelectObject(hdc, opn);
		DeleteObject(fb), DeleteObject(pen);
		SetTextColor(hdc, en ? TC(COLOR_BTNTEXT) : gray);
		DrawText(hdc, "Settings...", -1, &r, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
	}

	BitBlt(hdcw, 0, 0, cr.right, cr.bottom, hdc, 0, 0, SRCCOPY);
	SelectObject(hdc, ob);
	DeleteObject(bmp);
	DeleteDC(hdc);
}

LRESULT CALLBACK RecordWindow::WndProcGate(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
	RecordWindow* w;
	if (msg == WM_NCCREATE)
	{
		w = (RecordWindow*) ((LPCREATESTRUCT) lp)->lpCreateParams;
		SetWindowLongPtr(hw, GWLP_USERDATA, (LONG_PTR) w);
		w->hwnd = hw;
	}
	else
		w = (RecordWindow*) GetWindowLongPtr(hw, GWLP_USERDATA);
	return w ? w->WndProc(hw, msg, wp, lp) : DefWindowProc(hw, msg, wp, lp);
}

LRESULT RecordWindow::WndProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
	switch (msg)
	{
	case WM_CREATE:
		dpi = Dpi::GetForWindow(hw);
		MakeFonts();
		Layout();
		AddDockMenu(GetSystemMenu(hw, FALSE));	// タイトルバーのメニューに「ペインにドック」
		return 0;

	case WM_SYSCOMMAND:
		if (DockSysCommand(wp))
			return 0;
		break;

	case WM_DPICHANGED_AFTERPARENT:
		dpi = Dpi::GetForWindow(hw);
		MakeFonts();
		Layout();
		InvalidateRect(hw, 0, FALSE);
		return 0;

	case WM_DPICHANGED:
		{
			dpi = HIWORD(wp);
			MakeFonts();
			const RECT* r = (const RECT*) lp;
			SetWindowPos(hw, 0, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
			Layout();
			InvalidateRect(hw, 0, FALSE);
		}
		return 0;

	case WM_DESTROY:
		KillTimer(hw, timerid);
		SavePlacement();
		if (fnormal) DeleteObject(fnormal), fnormal = 0;
		if (fbig) DeleteObject(fbig), fbig = 0;
		hwnd = 0;
		return 0;

	case WM_MOUSEACTIVATE:
		return MA_NOACTIVATE;			// クリックしても M88 のキー入力を取らない

	case WM_CLOSE:
		Show(false);
		return 0;

	case WM_TIMER:
		InvalidateRect(hw, 0, FALSE);	// 録っている時間
		return 0;

	case WM_GETMINMAXINFO:
		{
			int d = Dpi::GetForWindow(hw);
			((MINMAXINFO*) lp)->ptMinTrackSize.x = MulDiv(260, d, 96);
			((MINMAXINFO*) lp)->ptMinTrackSize.y = MulDiv(150, d, 96);
		}
		return 0;

	case WM_SIZE:
		Layout();
		InvalidateRect(hw, 0, FALSE);
		return 0;

	case WM_EXITSIZEMOVE:
		SavePlacement();
		return 0;

	case WM_ERASEBKGND:
		return 1;

	case WM_PAINT:
		{
			PAINTSTRUCT ps;
			HDC hdc = BeginPaint(hw, &ps);
			Paint(hdc);
			EndPaint(hw, &ps);
		}
		return 0;

	case WM_MOUSEMOVE:
		{
			int h = Hit((short) LOWORD(lp), (short) HIWORD(lp));
			if (h != hover)
			{
				hover = h;
				InvalidateRect(hw, 0, FALSE);
			}
			if (!tracking)
			{
				TRACKMOUSEEVENT tme;
				memset(&tme, 0, sizeof(tme));
				tme.cbSize = sizeof(tme);
				tme.dwFlags = TME_LEAVE;
				tme.hwndTrack = hw;
				tracking = !!TrackMouseEvent(&tme);
			}
		}
		return 0;

	case WM_MOUSELEAVE:
		tracking = false;
		if (hover != hit_none)
		{
			hover = hit_none;
			InvalidateRect(hw, 0, FALSE);
		}
		return 0;

	case WM_LBUTTONDOWN:
		press = Hit((short) LOWORD(lp), (short) HIWORD(lp));
		if (press != hit_none)
		{
			SetCapture(hw);
			InvalidateRect(hw, 0, FALSE);
		}
		return 0;

	case WM_LBUTTONUP:
		if (press != hit_none)
		{
			int p = press;
			press = hit_none;
			ReleaseCapture();
			if (Hit((short) LOWORD(lp), (short) HIWORD(lp)) == p)
				Click(p);
			InvalidateRect(hw, 0, FALSE);
		}
		return 0;

	case WM_CAPTURECHANGED:
		if (press != hit_none && (HWND) lp != hw)
		{
			press = hit_none;
			InvalidateRect(hw, 0, FALSE);
		}
		return 0;
	}
	return DefWindowProc(hw, msg, wp, lp);
}
