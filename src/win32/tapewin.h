// ---------------------------------------------------------------------------
//	M88gn - テープの窓
//	テープの位置 (カウンター)・長さ・状態と、頭出しできる所 (区切り) の一覧を出す。
//	一覧をクリックするとそこへ頭出しする。ボタンで Open・Rewind・前後の区切り・Record
// ---------------------------------------------------------------------------

#pragma once

#include "tapeview.h"

#include "types.h"
#include "pc88/tapemgr.h"
#include "dockclient.h"
#include <string>
#include <vector>

class WinCore;

class TapeWindow : public DockClient
{
public:
	TapeWindow();
	~TapeWindow();

	bool Init(HINSTANCE hinst, HWND owner, WinCore* core);
	void SetTape(TapeManager* t) { tape = t; }
	void Show(bool show);
	bool IsShown() { return visible; }		// 表示している (M88 の終わりで窓が先に閉じられても、表示していたことを覚えている)

	// 位置と大きさ (物理ピクセル。w = 0 なら既定)
	void SetPlacement(int x, int y, int w, int h);
	void GetPlacement(int* x, int* y, int* w, int* h);

	// DockClient (ペインに入れる。M88gn)
	HWND DockWindow() { return hwnd; }
	const char* DockSection() { return "TapeWindow"; }
	void DockFloatRect(RECT* r);
	bool DockIsOpen() { return hwnd != 0; }
	void DockOpen(HINSTANCE, HWND) { Show(true); }

private:
	enum
	{
		btn_open = 0, btn_rewind, btn_prev, btn_next, btn_rec, nbuttons,
		// 速さ (Normal/x2/x4/x8) と音量 (Off/25/50/75/100%) のプルダウン。ボタンの後ろに番号を続ける
		dd_speed = nbuttons, dd_vol, nitems,
		timerid = 1, interval = 200,		// 状態を読みに行く間隔 (ms)
		animid = 2, animinterval = 33,		// カセットの絵を動かす間隔 (ms。モーターが回っている間だけ)
	};
	struct State
	{
		bool open, wave, motor, recording, recarm, writeprotect, cancue;
		bool modified, canedit, canundo, saveinplace;	// テープの編集 (M88gn)
		int speed;
		int volume;
		uint ms, length;
		std::string file;
	};

	static LRESULT CALLBACK WndProcGate(HWND, UINT, WPARAM, LPARAM);
	LRESULT WndProc(HWND, UINT, WPARAM, LPARAM);
	void Create();
	void Refresh(bool force);
	void MakeFonts();
	void Layout();
	void Paint(HDC hdc);
	void PaintButton(HDC hdc, int i);
	void PaintDropdown(HDC hdc, int i);
	void ShowDropdown(int i);
	void DrawIcon(HDC hdc, int i, const RECT& r, bool enabled);
	bool ButtonEnabled(int i);
	int HitButton(int x, int y);
	int HitRow(int x, int y);
	void Press(int i);
	void CueRow(int row);
	void ShowRowMenu(int row);		// 一覧の右クリック: テープの編集 (M88gn)
	// 元のテープ (M88gn): 一覧の下に、ほかのテープを読むだけで開き、行を上の一覧へドラッグしてコピーする
	void OpenSource();
	void CloseSource();
	void ShowSourceMenu(int row);
	int HitSourceRow(int x, int y);
	int DropSlot(int y);				// 上の一覧の、落とす所 (その行の前。-1 なら落とせない)
	void EndDrag(bool drop, int x, int y);
	void Changed();						// 編集した: 本体のメニューの名前を直し、描き直す
	void ScrollSource(int p);
	void ViewEntry(bool source, int row);	// 中身を見る窓 (M88gn)
	TapeViewWindow viewer;
	int CurrentRow();
	void UpdateScroll();
	void DrawCassette(HDC hdc, const RECT& r);
	void PaintMeter(HDC hdc);		// レベルメーター (M88gn)
	void PaintDisplay(HDC hdc);		// デッキの表示窓 (状態・カウンター・メーター)
	bool UpdateMeter();				// メーターの値を読む。描き直すなら true
	void Animate();
	void SetAnimate(bool on);
	void Scroll(int pos);
	int S(int x) { return MulDiv(x, dpi, 96); }

	HINSTANCE hinst;
	HWND owner;
	HWND hwnd;
	WinCore* core;
	TapeManager* tape;

	int posx, posy, width, height;
	bool placed;
	bool visible;
	int dpi;

	HFONT fnormal, fbig, fsmall;
	HFONT fdisp, fdisps;			// 表示窓の字 (状態・目盛り)
	RECT rcfile, rccas, rccounter, rcbar, rclist;
	RECT rcdisp, rcstatus;			// 表示窓と、その中の状態の行
	RECT rcmeter;					// レベルメーター (カウンターの下)
	int meterseg, peakseg;			// 灯っている区切りの数・ピークの区切り (-1: 無し)
	DWORD peaktick;					// ピークを付けた時刻 (1.5 秒残す)
	RECT rcbtn[nitems];				// ボタンとプルダウン
	RECT rcspeedlabel, rcvollabel;	// プルダウンの左の字 (Speed・Volume)
	RECT rcsrchdr, rcsrcbtn, rcsrcclose, rcsrc;	// 元のテープの欄 (見出し・Browse・閉じる・一覧)
	TapeImage srcimg;
	std::string srcfile;
	std::vector<std::pair<std::string, std::string> > srcrows;	// 見当と、速さ・バイト数
	int srcscroll, srchover, hoversrcbtn;
	// ドラッグ (0: なし 1: 上の一覧の行を並べ替え 2: 元のテープの行をコピー)
	int dragkind, dragrow, dropslot;
	bool dragging;
	POINT dragstart;
	int rowh;
	int scroll;						// 一覧の最初に見えている行
	int hoverbtn, pressbtn, hoverrow;
	bool tracking;

	State st;
	uint serial;
	std::vector<TapeManager::CueInfo> cues;
	int shownsec;					// 描いたカウンターの秒

	// カセットの絵 (M88gn)。リールはテープの送りの速さ / 巻きの半径で回る。
	// 位置は 200ms ごとに読むので、その間は読んだ位置の進み方 (rate) から求める
	bool animating;
	double angle[2];				// リールの角度 (ラジアン。左・右)
	double animms;					// 絵の上のテープの位置 (ms)
	double rate;					// テープの位置の進み方 (実時間 1ms あたりのテープの ms)
	double accms, accdt;			// 進み方を求めるための、1 秒分の位置の進みと実時間
	DWORD polltick, frametick;
	int current;					// 描いた今の行
};
