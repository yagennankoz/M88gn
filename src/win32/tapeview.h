// ---------------------------------------------------------------------------
//	M88gn: テープのファイルの中身を見る窓
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------
//	テープの窓の一覧の右クリックの View Contents... から開く。BASIC はリスト、
//	マシン語 (モニターの形式) はレコードごとにチェックサムを確かめて (合わないものは赤)、ほかは 16 進で出す
//
#pragma once

#include "types.h"
#include "tapedecode.h"
#include <string>
#include <vector>

class WinCore;

class TapeViewWindow
{
public:
	TapeViewWindow();
	~TapeViewWindow();

	void Init(HINSTANCE hinst, HWND owner, WinCore* core);
	void Show(const std::vector<uint8>& data, const char* title);

private:
	enum { mode_auto = 0, mode_n88, mode_n };
	static LRESULT CALLBACK WndProcGate(HWND, UINT, WPARAM, LPARAM);
	LRESULT WndProc(HWND, UINT, WPARAM, LPARAM);
	void Rebuild();
	void MakeFont();
	void UpdateScroll();
	void Scroll(int pos);
	void Paint(HDC hdc);
	void CopyAll();
	void ShowMenu();
	int Rows();

	HINSTANCE hinst;
	HWND owner;
	HWND hwnd;
	WinCore* core;
	HFONT font;
	int lineh, charw, dpi;
	int scroll;
	int mode;
	std::vector<uint8> data;
	std::string title;
	std::vector<TapeDecode::Line> lines;
	TapeDecode::Table tables[2];		// N88-BASIC・N-BASIC
	bool tablesloaded;
};

// テープのファイルの名前 (6 文字) を聞く窓 (IDD_TAPE_RENAME)。name は 7 バイト以上、入れた名前を返す
bool AskTapeName(HINSTANCE hinst, HWND parent, char* name, const char* caption);
