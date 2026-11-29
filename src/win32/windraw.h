// ---------------------------------------------------------------------------
//  M88 - PC88 emulator
//  Copyright (C) cisc 1998, 1999.
// ---------------------------------------------------------------------------
//	画面描画関係
// ---------------------------------------------------------------------------
//	$Id: windraw.h,v 1.19 2002/04/07 05:40:11 cisc Exp $

#pragma once

#include "types.h"
#include "draw.h"
#include "critsect.h"

// ---------------------------------------------------------------------------

class WinDrawSub  
{
public:
	WinDrawSub() : status(0) {}
	virtual ~WinDrawSub() {}

	virtual bool Init(HWND hwnd, uint w, uint h, GUID* display, int mag) = 0;
	virtual bool Resize(uint width, uint height) { return false; }
	virtual bool Cleanup() = 0;
	virtual void SetPalette(PALETTEENTRY* pal, int index, int nentries) {}
	virtual void QueryNewPalette() {}
	virtual void DrawScreen(const RECT& rect, bool refresh) = 0;

	virtual bool Lock(uint8** pimage, int* pbpl) { return false; }
	virtual bool Unlock() { return true; }

	virtual void SetGUIMode(bool gui) { }
	virtual uint GetStatus() { return status; }
	virtual void Flip() {}
	virtual bool SetFlipMode(bool flip) { return false; }
	virtual void WindowMoved(int cx, int cy) { return; }
	virtual void SetLines(int lines) {}
	virtual void SetCrtFilter(int scan, int mask, int sharp, int bright, int glow, int pitch, int breath) {}
	virtual void SetRotation(int rot) {}
	// 全画面用 (縦横比を保って拡大) に作ったとき、子の窓を置く四角 (親の窓のクライアント座標)。
	// 0 なら親の窓のクライアント領域いっぱい (M88gn。ドックモード)
	virtual void SetViewRect(const RECT* r) {}

protected:
	uint status;
};

// ---------------------------------------------------------------------------

class WinDraw : public Draw
{
public:
	WinDraw();
	~WinDraw();
	bool Init0(HWND hwindow);
	
// - Draw Common Interface
	bool Init(uint w, uint h, uint bpp);
	bool Cleanup();

	bool Lock(uint8** pimage, int* pbpl);
	bool Unlock();
	
	void Resize(uint width, uint height);
	void SetPalette(uint index, uint nents, const Palette* pal);
	void DrawScreen(const Region& region);

	uint GetStatus();
	void Flip();
	bool SetFlipMode(bool f);
	void SetLines(int lines);
	
// - Unique Interface
	int GetDrawCount() { int ret = drawcount; drawcount = 0; return ret; }
	void RequestPaint();
	void QueryNewPalette(bool background);
	void Activate(bool f) { active = f; }
	
	void SetPriorityLow(bool low);
	void SetGUIFlag(bool flag);
	bool ChangeDisplayMode(bool fullscreen, bool force480 = true, int scale = 1);
	void Refresh() { refresh = 1; }
	void WindowMoved(int cx, int cy);
	void SetCrtFilter(int scan, int mask, int sharp, int bright, int glow, int pitch, int breath);
	void SetRotation(int rot);
	void SetViewRect(const RECT* r);	// ドックモード: 画面を置く四角 (0 なら窓いっぱい。M88gn)
	bool CanCrtFilter() { return drawtype == D3D11; }

	int CaptureScreen(uint8* dest);
	bool GetScreenBGR(uint8* dest);	// 640x400 の絵を B, G, R で (フィルター無し、パレットどおり。API。M88gn)

private:
	enum DisplayType { None, GDI, DDWin, DDFull, D2D, D3D11 };
	void PaintWindow();

	static BOOL WINAPI DDEnumCallback(GUID FAR* guid, LPSTR desc, LPSTR name, LPVOID context, HMONITOR hm);
	
	uint ThreadMain();
	static uint __stdcall ThreadEntry(LPVOID arg);
	
	uint idthread;
	HANDLE hthread;
	volatile bool shouldterminate;	// スレッド終了要求

	DisplayType drawtype;

	int palcngbegin;				// パレット変更エントリの最初
	int palcngend;					// パレット変更エントリの最後
	int palrgnbegin;				// 使用中パレットの最初
	int palrgnend;					// 使用中パレットの最後
	volatile bool drawing;			// 画面を書き換え中
	bool drawall;					// 画面全体を書き換える
	bool active;
	bool haspalette;				// パレットを持っている

	int  refresh;
	RECT drawarea;					// 書き換える領域
	int drawcount;
	int guicount;

	int width;
	int height;

	HWND hwnd;
	HANDLE hevredraw;
	WinDrawSub* draw;

	CriticalSection csdraw;
	bool locked;
	bool flipmode;

	HMONITOR hmonitor;				// 探索中の hmonitor
	GUID gmonitor;					// hmonitor に対応する GUID

	PALETTEENTRY palette[0x100];

	int nScale;			// ウィンドウの表示の倍率
	bool bFit;			// 全画面 (解像度は変えず、ウィンドウいっぱいに拡大する)

	int lines;			// 走査線の数 (200 / 400)
	int crtscan;		// CRT 風のフィルター: 走査線 (0～3)
	int crtmask;		// CRT 風のフィルター: マスク (0～3)
	int crtsharp;		// CRT 風のフィルター: 横のシャープさ (0: Sharp 1: Normal 2: Soft)
	int crtbright;		// CRT 風のフィルター: 明るさの補正 (0: Low 1: Normal 2: High)
	int crtpitch;		// CRT 風のフィルター: マスクの間隔 (0: Pixel 1: 0.25mm 2: 0.31mm 3: 0.39mm)
	int crtbreath;		// CRT 風のフィルター: 画面全体の明るさで絵が伸び縮みする (0: なし 1: 弱 2: 中 3: 強)
	RECT viewrect;		// ドックモードで画面を置く四角 (hasview のとき)
	bool hasview;
	int rotation;		// 画面の回転 (0～3、右に 90° ずつ。D3D11 で描くときだけ効く)
	int crtglow;		// CRT 風のフィルター: 明るい所の周りの丸いぼけ (0: なし 1: 弱 2: 中 3: 強)
};

