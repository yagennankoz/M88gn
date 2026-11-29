// ---------------------------------------------------------------------------
//	M88gn: テープのファイルの中身を見る窓
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------

#include "headers.h"
#include "tapeview.h"
#include "wincore.h"
#include "resource.h"
#include "dpi.h"
#include "misc.h"
#include "pc88/memory.h"

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

static const char viewclass[] = "M88gn Tape View";

TapeViewWindow::TapeViewWindow()
: hinst(0), owner(0), hwnd(0), core(0), font(0), lineh(16), charw(8), dpi(96), scroll(0), mode(mode_auto), tablesloaded(false)
{
}

TapeViewWindow::~TapeViewWindow()
{
	if (hwnd)
		DestroyWindow(hwnd);
	if (font)
		DeleteObject(font);
}

void TapeViewWindow::Init(HINSTANCE hi, HWND own, WinCore* c)
{
	hinst = hi, owner = own, core = c;
}

// ---------------------------------------------------------------------------
//	開く (開いていれば中身を入れ替える)
//
void TapeViewWindow::Show(const std::vector<uint8>& d, const char* t)
{
	data = d;
	title = t;
	if (!tablesloaded && core)
	{
		// 命令の表は、読み込んでいる ROM から (N88-BASIC は 0000～、N-BASIC は Memory::n80 から)
		core->Lock();
		uint8* rom = core->GetMem1()->GetROM();
		if (rom)
		{
			TapeDecode::LoadTable(rom + PC8801::Memory::n88, 0x8000, tables[0]);
			TapeDecode::LoadTable(rom + PC8801::Memory::n80, 0x8000, tables[1]);
		}
		core->Unlock();
		tablesloaded = true;
	}
	if (!hwnd)
	{
		WNDCLASS wc;
		memset(&wc, 0, sizeof(wc));
		wc.lpfnWndProc = WndProcGate;
		wc.hInstance = hinst;
		wc.hCursor = LoadCursor(0, IDC_ARROW);
		wc.hIcon = LoadIcon(hinst, MAKEINTRESOURCE(IDI_ICON_M88));
		wc.lpszClassName = viewclass;
		RegisterClass(&wc);
		dpi = Dpi::GetForWindow(owner);
		RECT r;
		GetWindowRect(owner, &r);
		int w = MulDiv(720, dpi, 96), h = MulDiv(620, dpi, 96);
		hwnd = CreateWindowEx(0, viewclass, "", WS_OVERLAPPEDWINDOW | WS_VSCROLL,
							  r.left + MulDiv(60, dpi, 96), r.top + MulDiv(60, dpi, 96), w, h, owner, 0, hinst, this);
		if (!hwnd)
			return;
	}
	scroll = 0;
	Rebuild();
	ShowWindow(hwnd, SW_SHOWNORMAL);
	SetForegroundWindow(hwnd);
}

void TapeViewWindow::Rebuild()
{
	// BASIC の表: 選んだもの。Auto なら、今の BASIC のモード (N88 か N) のもの
	int m = mode;
	if (m == mode_auto)
		m = core && !(core->GetBasicMode() & 0x20) ? mode_n : mode_n88;
	const TapeDecode::Table* t = &tables[m == mode_n ? 1 : 0];
	TapeDecode::Kind k = TapeDecode::Decode(data, t, lines);
	std::string cap = "Tape file - " + title;
	if (k == TapeDecode::kind_basic)
		cap += m == mode_n ? "  [N-BASIC]" : "  [N88-BASIC]";
	SetWindowText(hwnd, cap.c_str());
	UpdateScroll();
	InvalidateRect(hwnd, 0, TRUE);
}

void TapeViewWindow::MakeFont()
{
	if (font)
		DeleteObject(font);
	LOGFONT lf;
	memset(&lf, 0, sizeof(lf));
	lf.lfHeight = -MulDiv(14, dpi, 96);
	lf.lfCharSet = SHIFTJIS_CHARSET;
	lf.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
	lstrcpy(lf.lfFaceName, "ＭＳ ゴシック");
	font = CreateFontIndirect(&lf);
	HDC hdc = GetDC(hwnd);
	HGDIOBJ of = SelectObject(hdc, font);
	TEXTMETRIC tm;
	GetTextMetrics(hdc, &tm);
	lineh = tm.tmHeight + MulDiv(2, dpi, 96);
	charw = tm.tmAveCharWidth;
	SelectObject(hdc, of);
	ReleaseDC(hwnd, hdc);
}

int TapeViewWindow::Rows()
{
	RECT cr;
	GetClientRect(hwnd, &cr);
	return Max(1, int(cr.bottom / Max(1, lineh)));
}

void TapeViewWindow::UpdateScroll()
{
	int rows = Rows();
	int n = int(lines.size());
	scroll = Limit(scroll, Max(0, n - rows), 0);
	SCROLLINFO si;
	memset(&si, 0, sizeof(si));
	si.cbSize = sizeof(si);
	si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL;
	si.nMax = Max(0, n - 1);
	si.nPage = rows;
	si.nPos = scroll;
	SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
}

void TapeViewWindow::Scroll(int p)
{
	p = Limit(p, Max(0, int(lines.size()) - Rows()), 0);
	if (p != scroll)
	{
		scroll = p;
		UpdateScroll();
		InvalidateRect(hwnd, 0, FALSE);
	}
}

void TapeViewWindow::Paint(HDC hdcw)
{
	RECT cr;
	GetClientRect(hwnd, &cr);
	HDC hdc = CreateCompatibleDC(hdcw);
	HBITMAP bmp = CreateCompatibleBitmap(hdcw, Max(1, int(cr.right)), Max(1, int(cr.bottom)));
	HGDIOBJ ob = SelectObject(hdc, bmp);
	HGDIOBJ of = SelectObject(hdc, font);
	HBRUSH bg = CreateSolidBrush(GetSysColor(COLOR_WINDOW));
	FillRect(hdc, &cr, bg);
	DeleteObject(bg);
	SetBkMode(hdc, TRANSPARENT);
	static const COLORREF colors[4] = { 0, RGB(210, 0, 0), RGB(128, 128, 128), RGB(0, 80, 170) };
	int x = MulDiv(6, dpi, 96);
	for (int i = scroll, y = 0; i < int(lines.size()) && y < cr.bottom; i++, y += lineh)
	{
		const TapeDecode::Line& l = lines[i];
		SetTextColor(hdc, l.color ? colors[l.color & 3] : GetSysColor(COLOR_WINDOWTEXT));
		TextOut(hdc, x, y, l.text.c_str(), int(l.text.size()));
	}
	BitBlt(hdcw, 0, 0, cr.right, cr.bottom, hdc, 0, 0, SRCCOPY);
	SelectObject(hdc, of);
	SelectObject(hdc, ob);
	DeleteObject(bmp);
	DeleteDC(hdc);
}

void TapeViewWindow::CopyAll()
{
	std::string s;
	for (size_t i = 0; i < lines.size(); i++)
		s += lines[i].text + "\r\n";
	if (!OpenClipboard(hwnd))
		return;
	EmptyClipboard();
	HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, s.size() + 1);
	if (h)
	{
		memcpy(GlobalLock(h), s.c_str(), s.size() + 1);
		GlobalUnlock(h);
		SetClipboardData(CF_TEXT, h);
	}
	CloseClipboard();
}

void TapeViewWindow::ShowMenu()
{
	HMENU hm = CreatePopupMenu();
	AppendMenu(hm, MF_STRING | (mode == mode_auto ? MF_CHECKED : 0), 1, "BASIC: &Auto (current BASIC mode)");
	AppendMenu(hm, MF_STRING | (mode == mode_n88 ? MF_CHECKED : 0) | (tables[0].ok ? 0 : MF_GRAYED), 2, "BASIC: N&88-BASIC");
	AppendMenu(hm, MF_STRING | (mode == mode_n ? MF_CHECKED : 0) | (tables[1].ok ? 0 : MF_GRAYED), 3, "BASIC: &N-BASIC");
	AppendMenu(hm, MF_SEPARATOR, 0, 0);
	AppendMenu(hm, MF_STRING, 4, "&Copy All\tCtrl+C");
	POINT pt;
	GetCursorPos(&pt);
	int id = TrackPopupMenu(hm, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, 0);
	DestroyMenu(hm);
	if (id >= 1 && id <= 3)
	{
		mode = id - 1;
		Rebuild();
	}
	else if (id == 4)
		CopyAll();
}

LRESULT CALLBACK TapeViewWindow::WndProcGate(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
	TapeViewWindow* w;
	if (msg == WM_NCCREATE)
	{
		w = (TapeViewWindow*) ((CREATESTRUCT*) lp)->lpCreateParams;
		SetWindowLongPtr(hw, GWLP_USERDATA, (LONG_PTR) w);
		w->hwnd = hw;
	}
	else
		w = (TapeViewWindow*) GetWindowLongPtr(hw, GWLP_USERDATA);
	return w ? w->WndProc(hw, msg, wp, lp) : DefWindowProc(hw, msg, wp, lp);
}

LRESULT TapeViewWindow::WndProc(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
	switch (msg)
	{
	case WM_CREATE:
		MakeFont();
		return 0;
	case WM_DPICHANGED:
		{
			dpi = HIWORD(wp);
			MakeFont();
			RECT* r = (RECT*) lp;
			SetWindowPos(hw, 0, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
			UpdateScroll();
			InvalidateRect(hw, 0, FALSE);
		}
		return 0;
	case WM_SIZE:
		UpdateScroll();
		InvalidateRect(hw, 0, FALSE);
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
	case WM_VSCROLL:
		{
			int rows = Rows(), p = scroll;
			switch (LOWORD(wp))
			{
			case SB_LINEUP:		p--; break;
			case SB_LINEDOWN:	p++; break;
			case SB_PAGEUP:		p -= rows; break;
			case SB_PAGEDOWN:	p += rows; break;
			case SB_TOP:		p = 0; break;
			case SB_BOTTOM:		p = int(lines.size()); break;
			case SB_THUMBTRACK:
			case SB_THUMBPOSITION:
				{
					SCROLLINFO si;
					memset(&si, 0, sizeof(si));
					si.cbSize = sizeof(si);
					si.fMask = SIF_TRACKPOS;
					GetScrollInfo(hw, SB_VERT, &si);
					p = si.nTrackPos;
				}
				break;
			}
			Scroll(p);
		}
		return 0;
	case WM_MOUSEWHEEL:
		Scroll(scroll - (short) HIWORD(wp) / WHEEL_DELTA * 3);
		return 0;
	case WM_KEYDOWN:
		switch (wp)
		{
		case VK_UP:		Scroll(scroll - 1); return 0;
		case VK_DOWN:	Scroll(scroll + 1); return 0;
		case VK_PRIOR:	Scroll(scroll - Rows()); return 0;
		case VK_NEXT:	Scroll(scroll + Rows()); return 0;
		case VK_HOME:	Scroll(0); return 0;
		case VK_END:	Scroll(int(lines.size())); return 0;
		case VK_ESCAPE:	DestroyWindow(hw); return 0;
		case 'C':
			if (GetKeyState(VK_CONTROL) & 0x8000)
				CopyAll();
			return 0;
		}
		break;
	case WM_RBUTTONUP:
		ShowMenu();
		return 0;
	case WM_DESTROY:
		hwnd = 0;
		return 0;
	}
	return DefWindowProc(hw, msg, wp, lp);
}

// ---------------------------------------------------------------------------
//	名前を聞く窓
//
static char namebuf[16];
static const char* namecaption;

static INT_PTR CALLBACK NameDlgProc(HWND hdlg, UINT msg, WPARAM wp, LPARAM)
{
	switch (msg)
	{
	case WM_INITDIALOG:
		if (namecaption)
			SetWindowText(hdlg, namecaption);
		SendDlgItemMessage(hdlg, IDC_TAPE_NAME, EM_LIMITTEXT, 6, 0);
		SetDlgItemText(hdlg, IDC_TAPE_NAME, namebuf);
		SendDlgItemMessage(hdlg, IDC_TAPE_NAME, EM_SETSEL, 0, -1);
		SetFocus(GetDlgItem(hdlg, IDC_TAPE_NAME));
		return FALSE;
	case WM_COMMAND:
		if (LOWORD(wp) == IDOK)
		{
			GetDlgItemText(hdlg, IDC_TAPE_NAME, namebuf, sizeof(namebuf));
			EndDialog(hdlg, IDOK);
			return TRUE;
		}
		if (LOWORD(wp) == IDCANCEL)
		{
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

bool AskTapeName(HINSTANCE hinst, HWND parent, char* name, const char* caption)
{
	strncpy_s(namebuf, sizeof(namebuf), name, _TRUNCATE);
	namecaption = caption;
	if (DialogBox(hinst, MAKEINTRESOURCE(IDD_TAPE_RENAME), parent, NameDlgProc) != IDOK)
		return false;
	strncpy_s(name, 7, namebuf, _TRUNCATE);
	return true;
}
