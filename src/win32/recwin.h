// ---------------------------------------------------------------------------
//	M88gn: 録音・録画の窓 (Tools → Record...)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------
//	RECORD / STOP のボタン、録音 (WAV) と録画 (MP4) の選択、設定 (保存先のフォルダー・ファイル名の頭・録画の絵と
//	フレームレート) のボタン。ペインに入れられる。録音・録画そのものは WinUI (uirecord.cpp) が行う
//
#pragma once

#include "dockclient.h"
#include <string>

class WinUI;

class RecordWindow : public DockClient
{
public:
	RecordWindow();
	~RecordWindow();

	bool Init(HINSTANCE hinst, HWND owner, WinUI* ui);
	void Show(bool show);
	bool IsShown() { return visible; }
	bool IsVisibleNow();			// 窓が見えている (ペインが閉じていたら見えていない)
	void Refresh();					// 録音・録画の状態が変わった

	// DockClient
	HWND DockWindow() { return hwnd; }
	const char* DockSection() { return "RecordWindow"; }
	void DockFloatRect(RECT* r);
	bool DockIsOpen() { return hwnd != 0; }
	void DockOpen(HINSTANCE, HWND) { Show(true); }

private:
	enum { timerid = 1, interval = 250 };
	enum { hit_none = -1, hit_record = 0, hit_sound, hit_video, hit_settings };

	static LRESULT CALLBACK WndProcGate(HWND, UINT, WPARAM, LPARAM);
	LRESULT WndProc(HWND, UINT, WPARAM, LPARAM);
	void Create();
	void MakeFonts();
	void Layout();
	void Paint(HDC hdc);
	int Hit(int x, int y);
	void Click(int item);
	int S(int x) { return MulDiv(x, dpi, 96); }
	void SavePlacement();

	HINSTANCE hinst;
	HWND owner;
	HWND hwnd;
	WinUI* ui;
	bool visible;
	int dpi;
	int posx, posy, width, height;
	bool placed;
	HFONT fnormal, fbig;
	RECT rcrec, rcsound, rcvideo, rcsettings, rcstatus;
	int hover, press;
	bool tracking;
};
