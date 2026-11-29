// ---------------------------------------------------------------------------
//	M88gn: テープの編集 (WinUI のうち、テープの編集の部分)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------
//	テープの窓の一覧の右クリックと、Tape メニューの Save・Save As・Undo edit。
//	編集は TapeManager がメモリの上で行い、保存するまでファイルは変わらない
//

#include "headers.h"
#include "resource.h"
#include "ui.h"
#include "messages.h"
#include "status.h"
#include "pc88/tapemgr.h"
#include "winvars.h"
#include "winexapi.h"
#include "tapeview.h"

using namespace PC8801;

static const char tapefilter[] =
	"T88 tape image (*.t88)\0*.t88\0"
	"CMT tape image (*.cmt)\0*.cmt\0";

// ---------------------------------------------------------------------------
//	テープのファイル名を聞く。save なら保存の窓 (上書きの確認つき)。
//	initial は最初に出す名前 (0 なら空)、cmt なら CMT の形式を先に選んでおく
//
bool WinUI::AskTapeFileName(char* filename, bool save, const char* title, const char* initial, bool cmt)
{
	OFNV5 ofn;
	memset(&ofn, 0, sizeof(ofn));
	ofn.lStructSize = WINVAR(OFNSIZE);
	ofn.FlagsEx = 0;

	filename[0] = 0;
	if (initial)
		strncpy_s(filename, MAX_PATH, initial, _TRUNCATE);
	ofn.hwndOwner = hwnd;
	ofn.lpstrFilter = save ? tapefilter :
		"Tape image (*.t88;*.cmt)\0*.t88;*.cmt\0"
		"T88 tape image (*.t88)\0*.t88\0"
		"CMT tape image (*.cmt)\0*.cmt\0";
	ofn.nFilterIndex = save && cmt ? 2 : 1;
	ofn.lpstrFile = filename;
	ofn.nMaxFile = MAX_PATH;
	ofn.Flags = save ? (OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOREADONLYRETURN)
					 : (OFN_FILEMUSTEXIST | OFN_HIDEREADONLY);
	ofn.lpstrDefExt = cmt ? "cmt" : "t88";
	ofn.lpstrTitle = title;

	SetGUIFlag(true);
	(*EnableIME)(hwnd, true);
	bool r = save ? !!GetSaveFileName(&ofn) : !!GetOpenFileName(&ofn);
	(*EnableIME)(hwnd, false);
	SetGUIFlag(false);
	if (r && save)
	{
		// 拡張子は選んだ種類に合わせる (.t88 / .cmt 以外を書いたら、選んだ種類の拡張子を足す)
		size_t len = strlen(filename);
		bool hasext = len >= 4 && (!_stricmp(filename + len - 4, ".t88") || !_stricmp(filename + len - 4, ".cmt"));
		if (!hasext && len + 4 < MAX_PATH)
			strcat_s(filename, MAX_PATH, ofn.nFilterIndex == 2 ? ".cmt" : ".t88");
	}
	return r;
}

// ---------------------------------------------------------------------------
//	Tape メニューのファイル名 (変更があれば * を付ける)
//
void WinUI::UpdateTapeMenuText()
{
	char buf[MAX_PATH + 48];
	MENUITEMINFO mii;
	memset(&mii, 0, sizeof(mii));
	mii.cbSize = WINVAR(MIISIZE);
	mii.fMask = MIIM_TYPE;
	mii.fType = MFT_STRING;
	core.Lock();
	bool open = tapemgr->IsOpen();
	bool wp = !tapemgr->CanSaveInPlace();		// 上書きできない (読み取り専用・RAW)
	bool mod = tapemgr->IsModified();
	core.Unlock();
	if (open && tapefile[0])
	{
		wsprintf(buf, wp ? "&Tape - %s%s (read only)..." : "&Tape - %s%s...", tapetitle, mod ? " *" : "");
		mii.dwTypeData = buf;
	}
	else
		mii.dwTypeData = "&Open...";
	SetMenuItemInfo(hmenumain, IDM_TAPE, false, &mii);
}

// ---------------------------------------------------------------------------
//	保存する。as なら名前を聞く。開いているファイルに書けないとき (読み取り専用・形式が違う) も聞く。
//	別の名前で保存したら、そのファイルを開き直す
//
bool WinUI::SaveTapeImage(bool as)
{
	core.Lock();
	bool open = tapemgr->IsOpen() && !tapemgr->IsWave();
	bool inplace = tapemgr->CanSaveInPlace();
	bool cmt = tapemgr->IsCmt();
	std::string cur = tapemgr->GetFileName();
	core.Unlock();
	if (!open)
		return false;

	if (!as && inplace)
	{
		core.Lock();
		bool r = tapemgr->SaveTape(0);
		core.Unlock();
		if (!r)
		{
			SetGUIFlag(true);
			MessageBox(hwnd, "テープを保存できませんでした。", "M88", MB_OK | MB_ICONERROR);
			SetGUIFlag(false);
			return false;
		}
		statusdisplay.Show(20, 3000, "Tape: saved");
		UpdateTapeMenuText();
		return true;
	}

	char filename[MAX_PATH];
	if (!AskTapeFileName(filename, true, "Save tape image as", cur.c_str(), cmt))
		return false;
	if (!_stricmp(filename, cur.c_str()) && !inplace)
	{
		SetGUIFlag(true);
		MessageBox(hwnd, "このファイルは読み取り専用で開いているため、上書きできません。", "M88", MB_OK | MB_ICONERROR);
		SetGUIFlag(false);
		return false;
	}
	core.Lock();
	bool r = tapemgr->SaveTape(filename);
	bool same = !_stricmp(filename, cur.c_str()) && (TapeManager::FormatOf(filename) == (cmt ? TapeImage::cmt : TapeImage::t88));
	core.Unlock();
	if (!r)
	{
		SetGUIFlag(true);
		MessageBox(hwnd, "テープを保存できませんでした。", "M88", MB_OK | MB_ICONERROR);
		SetGUIFlag(false);
		return false;
	}
	if (!same)
		OpenTapeImage(filename, false);		// 保存したファイルを開き直す (位置は先頭)
	statusdisplay.Show(20, 3000, "Tape: saved");
	UpdateTapeMenuText();
	return true;
}

// ---------------------------------------------------------------------------
//	変更があれば保存するか聞く。続けてよければ true (キャンセルなら false)
//
bool WinUI::ConfirmTapeSave()
{
	core.Lock();
	bool mod = tapemgr->IsModified();
	core.Unlock();
	if (!mod)
		return true;
	char buf[MAX_PATH + 64];
	wsprintf(buf, "テープ「%s」の変更を保存しますか？", tapetitle);
	SetGUIFlag(true);
	int r = MessageBox(hwnd, buf, "M88", MB_YESNOCANCEL | MB_ICONQUESTION);
	SetGUIFlag(false);
	if (r == IDCANCEL)
		return false;
	if (r == IDYES)
		return SaveTapeImage(false);
	return true;
}

// ---------------------------------------------------------------------------
//	テープの窓の一覧の右クリックから (WM_M88_TAPEEDIT。op = TapeEditOp、row = 行)
//
void WinUI::TapeEdit(int op, int row)
{
	char filename[MAX_PATH];
	bool ok = true;
	const char* fail = 0;
	switch (op)
	{
	case tapeedit_delete:
	case tapeedit_duplicate:
	case tapeedit_up:
	case tapeedit_down:
		{
			static const int ops[4] = { TapeManager::edit_delete, TapeManager::edit_duplicate, TapeManager::edit_up, TapeManager::edit_down };
			core.Lock();
			ok = tapemgr->Edit(ops[op - tapeedit_delete], row);
			core.Unlock();
		}
		break;

	case tapeedit_rename:
		{
			char name[8];
			core.Lock();
			TapeImage::NameKind kind = tapemgr->GetEntryName(row, name);
			core.Unlock();
			if (kind == TapeImage::name_none)
				return;
			SetGUIFlag(true);
			bool r = AskTapeName(hinst, hwnd, name, "Rename");
			SetGUIFlag(false);
			if (!r)
				return;
			core.Lock();
			ok = tapemgr->RenameEntry(row, name);
			core.Unlock();
		}
		break;

	case tapeedit_export:
		{
			core.Lock();
			bool cmt = tapemgr->IsCmt();
			core.Unlock();
			if (!AskTapeFileName(filename, true, "Export file", 0, cmt))
				return;
			core.Lock();
			ok = tapemgr->ExportEntry(row, filename);
			core.Unlock();
			if (ok)
				statusdisplay.Show(20, 3000, "Tape: exported");
			else
				fail = "書き出せませんでした。";
		}
		break;

	case tapeedit_insertbefore:
	case tapeedit_insertafter:
	case tapeedit_insertend:
		{
			if (!AskTapeFileName(filename, false, "Insert tape image", 0, false))
				return;
			core.Lock();
			int at = op == tapeedit_insertbefore ? row : op == tapeedit_insertafter ? row + 1 : 0x7fffffff;
			ok = tapemgr->InsertTape(at, filename);
			core.Unlock();
			if (!ok)
				fail = "テープのファイルを読めませんでした。";
		}
		break;

	case tapeedit_undo:
		core.Lock();
		ok = tapemgr->UndoEdit();
		core.Unlock();
		break;

	case tapeedit_save:
		SaveTapeImage(false);
		return;

	case tapeedit_saveas:
		SaveTapeImage(true);
		return;

	case tapeedit_changed:
		break;

	case tapeedit_insertloader:
		{
			core.Lock();
			bool can = tapemgr->CanEdit();
			core.Unlock();
			if (can)
				InsertTapeLoader(row);
		}
		return;
	}
	if (fail)
	{
		SetGUIFlag(true);
		MessageBox(hwnd, fail, "M88", MB_OK | MB_ICONERROR);
		SetGUIFlag(false);
	}
	UpdateTapeMenuText();
	snapshotchanged = true;
}
