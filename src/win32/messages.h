// ---------------------------------------------------------------------------
//	M88 - PC88 emulator
//	Copyright (c) cisc 1998.
// ---------------------------------------------------------------------------
//	$Id: messages.h,v 1.4 2001/02/21 11:58:55 cisc Exp $

#pragma once

#define WM_M88_SENDKEYSTATE		(WM_USER+0x200)
#define WM_M88_DISPLAYCHANGED	(WM_USER+0x201)
#define WM_M88_CHANGEDISPLAY	(WM_USER+0x202)
#define WM_M88_APPLYCONFIG		(WM_USER+0x203)	
#define WM_M88_CHANGEVOLUME		(WM_USER+0x204)	
#define WM_M88_CLIPCURSOR		(WM_USER+0x205)
#define WM_M88_TAPERECORD		(WM_USER+0x206)
#define WM_M88_STATUSMENU		(WM_USER+0x207)	// 全画面: メニューバーの知らせ・ランプを描き直す
#define WM_M88_TAPEEDIT			(WM_USER+0x20a)	// テープの窓の一覧の右クリック (wp = 操作 (下の tapeedit_*)、lp = 行。M88gn)
#define WM_M88_API				(WM_USER+0x20b)	// API の要求 (lp = ApiCall*。サーバーのスレッドから SendMessage。M88gn)
enum
{
	tapeedit_delete = 0, tapeedit_duplicate, tapeedit_up, tapeedit_down, tapeedit_rename, tapeedit_export,
	tapeedit_insertbefore, tapeedit_insertafter, tapeedit_insertend, tapeedit_undo, tapeedit_save, tapeedit_saveas,
	tapeedit_changed,		// テープの窓が自分で編集した (ドラッグ)。メニューの名前を直すだけ
	tapeedit_insertloader,	// ローダーをその行の前に差し込む
};
#define WM_M88_TITLEMENU		(WM_USER+0x209)	// タイトルの段のメニューを開く (wp = 位置、lp = キーボードで)
#define WM_M88_DEBUGBREAK		(WM_USER+0x208)	// デバッガがブレークした (Sequencer から)

#define CLIPCURSOR_MOUSE	1
#define CLIPCURSOR_WINDOW	2
#define CLIPCURSOR_RELEASE	4

