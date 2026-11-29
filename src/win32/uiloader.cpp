// ---------------------------------------------------------------------------
//	M88gn: テープにローダーを差し込む (テープの窓の一覧の右クリックの Insert Loader...)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------

#include "headers.h"
#include "resource.h"
#include "ui.h"
#include "status.h"
#include "tapedecode.h"
#include "pc88/tapemgr.h"
#include "misc.h"
#include "labeledit.h"
#include <algorithm>
#include <string>
#include <vector>

using namespace TapeDecode;

namespace
{

struct LoaderDialog
{
	TapeManager* tape;
	WinCore* core;
	int row;
	int target;					// 0: N-BASIC 1: N88-BASIC
	std::vector<LoaderStep> steps;
	std::string keys;
	bool baud1200;				// ローダーそのものの速さ
	bool ok;
};

LoaderDialog* dlg;
UINT dragmsg;				// 手順の一覧のドラッグ (MakeDragList の知らせ)
int dragfrom = -1;

// ドラッグで落とす所 (その行の前。一覧の最後の行より下なら最後)。一覧の外なら -1
int DropIndex(HWND lb, POINT pt)
{
	int i = LBItemFromPt(lb, pt, TRUE);
	if (i >= 0)
		return i;
	POINT cp = pt;
	ScreenToClient(lb, &cp);
	RECT cr;
	GetClientRect(lb, &cr);
	return PtInRect(&cr, cp) ? int(dlg->steps.size()) : -1;
}

const char* StepText(const LoaderStep& s, char* buf)
{
	switch (s.kind)
	{
	case loader_basic:		wsprintf(buf, "Load BASIC \"%s\" (%d baud)", s.name, s.baud1200 ? 1200 : 600); break;
	case loader_machine:	wsprintf(buf, "Load machine code (%d baud)", s.baud1200 ? 1200 : 600); break;
	case loader_run:		lstrcpy(buf, "Run BASIC"); break;
	default:				wsprintf(buf, "Execute machine code at %.4X", s.addr & 0xffff); break;
	}
	return buf;
}

void Refresh(HWND hdlg, int sel)
{
	HWND lb = GetDlgItem(hdlg, IDC_LDR_LIST);
	SendMessage(lb, LB_RESETCONTENT, 0, 0);
	char buf[64];
	for (size_t i = 0; i < dlg->steps.size(); i++)
		SendMessage(lb, LB_ADDSTRING, 0, (LPARAM) StepText(dlg->steps[i], buf));
	if (sel >= 0 && sel < int(dlg->steps.size()))
		SendMessage(lb, LB_SETCURSEL, sel, 0);

	LoaderKeys(dlg->target, dlg->steps, dlg->keys);
	SetDlgItemText(hdlg, IDC_LDR_PREVIEW, LoaderPreview(dlg->keys).c_str());
	int maxkeys = LoaderMaxKeys(dlg->target);
	char info[256];
	bool b1200 = SendDlgItemMessage(hdlg, IDC_LDR_BAUD, CB_GETCURSEL, 0, 0) == 0;
	wsprintf(info, "%d / %d characters.  Reset the PC-8801, then load the loader with %s.",
			 int(dlg->keys.size()), maxkeys, dlg->target ? (b1200 ? "MON, R" : "MON, R2:") : "MON, L");
	SetDlgItemText(hdlg, IDC_LDR_INFO, info);
	EnableWindow(GetDlgItem(hdlg, IDOK), !dlg->steps.empty() && int(dlg->keys.size()) <= maxkeys);
}

// 差し込む位置より後ろのファイルから手順を作る (次のローダーで止める)
void Auto(HWND hdlg)
{
	dlg->steps.clear();
	dlg->core->Lock();
	int n = dlg->tape->GetEntryCount();
	bool basic = false;
	uint firstmc = ~0u;
	for (int i = dlg->row; i < n; i++)
	{
		uint start;
		int baud;
		int kind = dlg->tape->GetEntryInfo(i, &start, &baud);
		if (kind == TapeImage::entry_machine && (start == GetLoaderTarget(0).start || start == 0xefbd || start == 0xefcd || start == 0xe6ce))
			break;						// 次のローダー
		LoaderStep s = { 0, 0, baud != 600 };
		s.name[0] = 0;
		if (kind == TapeImage::entry_basic)
		{
			s.kind = loader_basic;
			dlg->tape->GetEntryName(i, s.name);
			basic = true;
			dlg->steps.push_back(s);
		}
		else if (kind == TapeImage::entry_machine)
		{
			s.kind = loader_machine;
			if (firstmc == ~0u)
				firstmc = start;
			dlg->steps.push_back(s);
		}
	}
	dlg->core->Unlock();
	LoaderStep last = { basic ? loader_run : loader_exec, firstmc == ~0u ? 0 : firstmc, true };
	last.name[0] = 0;
	if (basic || firstmc != ~0u)
		dlg->steps.push_back(last);
	Refresh(hdlg, -1);
}

INT_PTR CALLBACK DlgProc(HWND hdlg, UINT msg, WPARAM wp, LPARAM lp)
{
	switch (msg)
	{
	case WM_INITDIALOG:
		{
			HWND cb = GetDlgItem(hdlg, IDC_LDR_TARGET);
			SendMessage(cb, CB_ADDSTRING, 0, (LPARAM) "N-BASIC");
			SendMessage(cb, CB_ADDSTRING, 0, (LPARAM) "N88-BASIC");
			SendMessage(cb, CB_SETCURSEL, dlg->target, 0);
			HWND bd = GetDlgItem(hdlg, IDC_LDR_BAUD);
			SendMessage(bd, CB_ADDSTRING, 0, (LPARAM) "1200 baud");
			SendMessage(bd, CB_ADDSTRING, 0, (LPARAM) "600 baud");
			SendMessage(bd, CB_SETCURSEL, dlg->target ? 0 : 1, 0);
			HWND sb = GetDlgItem(hdlg, IDC_LDR_STEPBAUD);
			SendMessage(sb, CB_ADDSTRING, 0, (LPARAM) "1200 baud");
			SendMessage(sb, CB_ADDSTRING, 0, (LPARAM) "600 baud");
			SendMessage(sb, CB_SETCURSEL, 0, 0);
			SetDlgItemText(hdlg, IDC_LDR_ADDR, "C000");
			// 手順はドラッグで並べ替えられる
			MakeDragList(GetDlgItem(hdlg, IDC_LDR_LIST));
			if (!dragmsg)
				dragmsg = RegisterWindowMessage(DRAGLISTMSGSTRING);
			SendDlgItemMessage(hdlg, IDC_LDR_NAME, EM_LIMITTEXT, 6, 0);
			PC8801::AddAddrTip(hdlg, IDC_LDR_ADDR);
			Auto(hdlg);
		}
		return TRUE;

	case WM_COMMAND:
		{
			HWND lb = GetDlgItem(hdlg, IDC_LDR_LIST);
			int sel = int(SendMessage(lb, LB_GETCURSEL, 0, 0));
			int n = int(dlg->steps.size());
			LoaderStep s = { 0, 0, SendDlgItemMessage(hdlg, IDC_LDR_STEPBAUD, CB_GETCURSEL, 0, 0) == 0 };
			GetDlgItemText(hdlg, IDC_LDR_NAME, s.name, sizeof(s.name));
			int at = sel >= 0 ? sel + 1 : n;
			switch (LOWORD(wp))
			{
			case IDC_LDR_BAUD:
				if (HIWORD(wp) == CBN_SELCHANGE)
					Refresh(hdlg, sel);
				return TRUE;
			case IDC_LDR_TARGET:
				if (HIWORD(wp) == CBN_SELCHANGE)
				{
					dlg->target = int(SendDlgItemMessage(hdlg, IDC_LDR_TARGET, CB_GETCURSEL, 0, 0));
					SendDlgItemMessage(hdlg, IDC_LDR_BAUD, CB_SETCURSEL, dlg->target ? 0 : 1, 0);
					Refresh(hdlg, sel);
				}
				return TRUE;
			case IDC_LDR_ADDBASIC:
			case IDC_LDR_ADDMC:
			case IDC_LDR_ADDRUN:
			case IDC_LDR_ADDEXEC:
				s.kind = LOWORD(wp) == IDC_LDR_ADDBASIC ? loader_basic : LOWORD(wp) == IDC_LDR_ADDMC ? loader_machine
					   : LOWORD(wp) == IDC_LDR_ADDRUN ? loader_run : loader_exec;
				if (s.kind == loader_basic && !dlg->target && !s.name[0])
				{
					MessageBox(hdlg, "N-BASIC の CLOAD にはファイルの名前が要ります。Name の欄に入れてください。", "Insert Loader", MB_OK | MB_ICONINFORMATION);
					return TRUE;
				}
				if (s.kind == loader_exec)
				{
					char buf[16];
					GetDlgItemText(hdlg, IDC_LDR_ADDR, buf, sizeof(buf));
					uint a;
					if (!PC8801::ParseAddrInput(buf, &a))		// 16 進か <ラベル> (M88gn)
					{
						MessageBox(hdlg, "番地は 16 進 (C000) か、<ラベルの名前> で入れてください。", "Insert Loader", MB_OK | MB_ICONWARNING);
						return TRUE;
					}
					s.addr = a & 0xffff;
				}
				dlg->steps.insert(dlg->steps.begin() + at, s);
				Refresh(hdlg, at);
				return TRUE;
			case IDC_LDR_REMOVE:
				if (sel >= 0)
				{
					dlg->steps.erase(dlg->steps.begin() + sel);
					Refresh(hdlg, Min(sel, int(dlg->steps.size()) - 1));
				}
				return TRUE;
			case IDC_LDR_UP:
				if (sel > 0)
				{
					std::swap(dlg->steps[sel], dlg->steps[sel - 1]);
					Refresh(hdlg, sel - 1);
				}
				return TRUE;
			case IDC_LDR_DOWN:
				if (sel >= 0 && sel + 1 < n)
				{
					std::swap(dlg->steps[sel], dlg->steps[sel + 1]);
					Refresh(hdlg, sel + 1);
				}
				return TRUE;
			case IDC_LDR_AUTO:
				Auto(hdlg);
				return TRUE;
			case IDOK:
				dlg->baud1200 = SendDlgItemMessage(hdlg, IDC_LDR_BAUD, CB_GETCURSEL, 0, 0) == 0;
				dlg->ok = true;
				EndDialog(hdlg, IDOK);
				return TRUE;
			case IDCANCEL:
				EndDialog(hdlg, IDCANCEL);
				return TRUE;
			}
		}
		break;

	case WM_CLOSE:
		EndDialog(hdlg, IDCANCEL);
		return TRUE;
	}
	if (dragmsg && msg == dragmsg)
	{
		DRAGLISTINFO* di = (DRAGLISTINFO*) lp;
		LRESULT r = 0;
		switch (di->uNotification)
		{
		case DL_BEGINDRAG:
			dragfrom = LBItemFromPt(di->hWnd, di->ptCursor, FALSE);
			r = dragfrom >= 0;
			break;
		case DL_DRAGGING:
			{
				int i = DropIndex(di->hWnd, di->ptCursor);
				DrawInsert(hdlg, di->hWnd, i >= 0 && i < int(dlg->steps.size()) ? i : -1);
				r = i >= 0 ? DL_MOVECURSOR : DL_STOPCURSOR;
			}
			break;
		case DL_DROPPED:
			{
				int i = DropIndex(di->hWnd, di->ptCursor);
				DrawInsert(hdlg, di->hWnd, -1);
				int n = int(dlg->steps.size());
				if (dragfrom >= 0 && dragfrom < n && i >= 0 && i != dragfrom && i != dragfrom + 1)
				{
					LoaderStep st = dlg->steps[dragfrom];
					dlg->steps.erase(dlg->steps.begin() + dragfrom);
					if (i > dragfrom)
						i--;
					dlg->steps.insert(dlg->steps.begin() + i, st);
					Refresh(hdlg, i);
				}
				dragfrom = -1;
			}
			break;
		case DL_CANCELDRAG:
			DrawInsert(hdlg, di->hWnd, -1);
			dragfrom = -1;
			break;
		}
		SetWindowLongPtr(hdlg, DWLP_MSGRESULT, r);
		return TRUE;
	}
	return FALSE;
}

}

// ---------------------------------------------------------------------------
//	row 番目の前にローダーを差し込む
//
bool WinUI::InsertTapeLoader(int row)
{
	LoaderDialog d;
	d.tape = tapemgr;
	d.core = &core;
	d.row = row;
	d.target = (core.GetBasicMode() & 0x20) ? 1 : 0;
	d.ok = false;
	d.baud1200 = true;
	dlg = &d;
	SetGUIFlag(true);
	DialogBox(hinst, MAKEINTRESOURCE(IDD_TAPE_LOADER), hwnd, DlgProc);
	SetGUIFlag(false);
	dlg = 0;
	if (!d.ok)
		return false;

	std::vector<std::vector<uint8> > files;
	if (!MakeLoader(d.target, d.keys, files, d.baud1200))
		return false;
	core.Lock();
	bool ok = true;
	for (size_t i = 0; i < files.size() && ok; i++)
		ok = tapemgr->InsertBytes(row + int(i), files[i], d.baud1200 ? 0x01cc : 0x00cc);
	core.Unlock();
	if (!ok)
	{
		SetGUIFlag(true);
		MessageBox(hwnd, "ローダーを差し込めませんでした。", "M88", MB_OK | MB_ICONERROR);
		SetGUIFlag(false);
		return false;
	}
	statusdisplay.Show(20, 4000, "Tape: inserted a loader (%d characters)", int(d.keys.size()));
	UpdateTapeMenuText();
	return true;
}
