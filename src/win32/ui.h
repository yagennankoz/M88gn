// ---------------------------------------------------------------------------
//  M88 - PC-8801 emulator
//	Copyright (C) cisc 1998, 1999.
// ---------------------------------------------------------------------------
//	User Interface for Win32
// ---------------------------------------------------------------------------
//	$Id: ui.h,v 1.33 2002/05/31 09:45:21 cisc Exp $

#pragma once

#include "types.h"
#include "wincore.h"
#include "WinDraw.h"
#include "WinKeyIF.h"
#include "88config.h"
#include "wincfg.h"
#include "newdisk.h"
#include "soundmon.h"
#include "memmon.h"
#include "codemon.h"
#include "basmon.h"
#include "regmon.h"
#include "loadmon.h"
#include "iomon.h"
#include "bpmon.h"
#include "watchmon.h"
#include "tracemon.h"
#include "mnemmon.h"
#include "statmon.h"
#include "lapmon.h"
#include "labeledit.h"
#include "lblmon.h"
#include <vector>
#include "dockhost.h"
#include "sublogmon.h"
#include "videomon.h"
#include "dbgsettings.h"
#include "softkbd.h"
#include "tapewin.h"
#include "recwin.h"
#include "apiserver.h"

class JsonWriter;

// ---------------------------------------------------------------------------

class WinUI
{
public:
	WinUI(HINSTANCE hinst);
	~WinUI();
	
	bool InitWindow(int nwinmode);
	int  Main(const char* cmdline);
	uint GetMouseButton() { return mousebutton; }
	HWND GetHWnd() { return hwnd; }

private:
	struct DiskInfo
	{
		HMENU hmenu;
		int currentdisk;
		int idchgdisk;
		bool readonly;
		char filename[MAX_PATH];
	};
	struct ExtNode
	{
		ExtNode* next;
		IWinUIExtention* ext;
	};

private:
	bool InitM88(const char* cmdline);
	void CleanupM88();
	LRESULT WinProc(HWND, UINT, WPARAM, LPARAM);
	static LRESULT CALLBACK WinProcGate(HWND, UINT, WPARAM, LPARAM);
	void ReportError();
	void Reset();

	void ApplyConfig();
	void SetCrtFilter();
	void ApplyCommandLine(const char* cmdline);

	void ToggleDisplayMode();
	void ChangeDisplayType(bool savepos);

	void ChangeDiskImage(HWND hwnd, int drive);
	bool OpenDiskImage(int drive, const char* filename, bool readonly, int id, bool create);
	void OpenDiskImage(const char* filename);
	bool DiskMounted(int drive);
	bool SelectDisk(uint drive, int id, bool menuonly);
	bool CreateDiskMenu(uint drive);

	void ChangeTapeImage();
	void NewDiskImage(int drive);		// 新しいディスクイメージを作る (drive: 入れるドライブ、-1 なら入れない。M88gn)
	void NewTapeImage();				// 空の T88 を作って開く (M88gn)
	bool AskNewImageName(char* filename, const char* filter, const char* defext, const char* title);
	void OpenTapeImage(const char* filename, bool readonly = false);
	// テープの編集 (M88gn、uitape.cpp)
	bool AskTapeFileName(char* filename, bool save, const char* title, const char* initial, bool cmt);
	void UpdateTapeMenuText();
	bool SaveTapeImage(bool as);
	bool ConfirmTapeSave();				// 変更があれば保存するか聞く。続けてよければ true
	void TapeEdit(int op, int row);
	bool InsertTapeLoader(int row);		// ローダーを row 番目の前に差し込む (uiloader.cpp)
	static void TapeNotify(void* ctx, int code);
	void ShowOverlay(const char* msg);
	void ApplyFullScreenMenu();			// 全画面: メニューバーを隠す・出す、知らせとランプの置き場所 (M88gn)
	bool HideMenuBar();					// 今の表示 (全画面・ウィンドウ) でメニューバーを隠すか (M88gn)
	bool SetMenuBar(bool show);			// メニューバーを出す・隠す。変わったら true (M88gn)
	void ShowFullScreenMenu(int x, int y);	// 右クリックで本体のメニューを出す (全画面・ウィンドウとも。M88gn)

	void ShowStatusWindow();
	void ResizeWindow(uint width, uint height);
	void GetClientSize(uint& width, uint& height);
	void SetScaleFlag();
	void SetGUIFlag(bool);

	void SaveSnapshot(int n);
	void LoadSnapshot(int n);
	void GetSnapshotName(char*, int);
	bool MakeSnapshotMenu();

	void CaptureScreen();

	void SaveWindowPosition();
	void LoadWindowPosition();

	int AllocControlID();
	void FreeControlID(int);

	// ウインドウ関係
	HWND hwnd;
	HINSTANCE hinst;
	HACCEL accel;
	HACCEL accelnoalt;			// ショートカットにアプリケーションキーを使うときの表
	uint appswallow;			// アプリケーションキーのショートカットに使ったキー (離したのも PC-8801 に渡さない)
	bool AppShortcut(const MSG& msg);
	uint debugswallow;			// デバッガのキー (F5/F10/F11) に使ったキー (離したのも PC-8801 に渡さない)
	bool DebugKey(const MSG& msg);
	void ShowPauseStatus();
	PC8801::Debugger::CpuTarget GetStepTarget();
	void SetShortcutLabels(HMENU hmenu);
	HMENU hmenudbg;

	// 状態表示用
	UINT_PTR timerid;
	bool report;
	volatile bool active;

	// ウインドウの状態
	bool background;
	bool fullscreen;
	HMENU hmenumain;			// 本体のメニュー (全画面で隠している間は GetMenu(hwnd) が 0 を返すので、こちらを使う)
	uint displaychangedtime;
	uint resetwindowsize;
	DWORD wstyle;
	POINT point;
	int clipmode;
	bool guimodebymouse;
	bool dpimoved;			// 窓を動かしている間に DPI が変わった (動かし終えたら大きさを直す)
	int appliedrot;			// 窓の大きさに使った画面の回転 (変わったら窓の大きさを直す)
	bool cursorhidden;		// 全画面でマウスが止まっていたので、カーソルを消している
	POINT cursorpos;		// カーソルが動いたかを見るための前の位置
	enum { cursortimer = 10, cursorhidems = 3000 };
	void RestartCursorTimer();
	bool CursorOnScreen();
	
	// disk
	DiskInfo diskinfo[2];
	char tapetitle[MAX_PATH];

	// 画面の上に数秒出す知らせ (テープのセーブが記録されないときなど)
	HWND hoverlay;
	HFONT overlayfont;
	UINT overlaydpi;			// overlayfont を作ったときの DPI
	HBRUSH overlaybrush;
	
	// snapshot 関係
	HMENU hmenuss[2];
	int currentsnapshot;
	bool snapshotchanged;

	// PC88
	bool capturemouse;
	uint mousebutton;
	
	WinCore core;
	WinDraw draw;
	PC8801::WinKeyIF keyif;
	SoftKeyboard softkbd;
	RecordWindow recwin;			// 録音・録画の窓 (M88gn、recwin.cpp / uirecord.cpp)
	HWND hwndrecov;					// 録っている間の「● REC」の知らせ
	std::string recfile;			// 録っているファイル
	DWORD recstart;					// 録り始めた時刻 (GetTickCount)
	void UpdateRecordOverlay();
public:
	// Record の窓から (uirecord.cpp)
	int GetRecordKind();			// 0: 録音 (WAV) 1: 録画 (MP4)
	void SetRecordKind(int kind);
	bool CanRecordVideo();
	bool RecordActive();
	DWORD RecordSeconds();
	const char* RecordFileName();
	std::string RecordNextName();
	void RecordToggle();
	void RecordSettings(HWND parent);
private:
	TapeWindow tapewin;				// テープの窓 (M88gn)
	PC8801::Config config;
	PC8801::WinConfig winconfig;
	WinNewDisk newdisk;
	OPNMonitor opnmon;
	PC8801::MemoryMonitor memmon;
	PC8801::CodeMonitor codemon;
	PC8801::BasicMonitor basmon;
	PC8801::IOMonitor iomon;
	PC8801::BreakMonitor bpmon;
	PC8801::BreakMonitor iobpmon;		// I/O ポートのブレークポイント (M88gn)
	PC8801::WatchMonitor watchmon;
	PC8801::TraceMonitor tracemon;
	PC8801::MnemonicMonitor mnemmon;
	PC8801::LabelMonitor lblmon;		// ラベルの一覧 (M88gn)
	// ドックモード (M88gn): デバッグの窓を本体の窓の上下左右のペインに入れる
	PC8801::DockHost dock;
	RECT dockrect;						// 全画面にする前の窓の位置・大きさ (ドックモードのとき)
	bool dockactive;					// ペインを 1 つ以上出している (窓の枠で大きさを変えられ、画面は残りに拡大して描く)
	void DockChanged(int oldbits, int newbits);
	// 窓の大きさを自由に変えられる形にする (M88gn。起動してペインを作った後。全画面のとき以外ずっと)。
	// 画面は残りの所に縦横の比を保って拡大して描く
	void EnterLayoutMode();
	// Window scale の Free (M88gn): 窓の大きさ・ペインの開閉・仕切りで画面が倍率どおりでなくなったら Free。
	// ペインの開閉でも窓の大きさは変えない
	bool scalefree;
	void UpdateScaleFree();				// 画面が倍率どおりの大きさでなくなっていたら Free にする
	int layoutguard;					// M88 が自分で窓の大きさ・並びを変えている間 (Free にしない)
	static void DockChangeCb(void* ctx, int oldbits, int newbits);
	// タイトルの段 (M88gn。uititle.cpp): メニュー・ペインの開閉・最小化/最大化/閉じるを 1 段に
	enum { ti_icon, ti_menu, ti_pane, ti_min, ti_max, ti_close };
	struct TitleItem { int kind; int index; RECT rect; };
	bool TitleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT* ret);
	bool TitleActive();
	int TitleHeight();
	int TitleScale(int v);
	void AdjustMainRect(RECT* r, UINT dpi = 0);
	void TitleColors(COLORREF* bg, COLORREF* fg, COLORREF* hot, COLORREF* pushed);
	void TitleLayout();
	const TitleItem* TitleItemAt(POINT pt);
	HFONT TitleMenuFont();
	void InvalidateTitle();
	void PaintTitle(HDC hdc);
	void SetTitleHot(int hot, int pressed);
	void TrackTitleMenu(int index, bool keyboard);
	int TitleMenuByMnemonic(char c);
	static LRESULT CALLBACK TitleHookProc(int code, WPARAM wp, LPARAM lp);
	static HHOOK titlehook;
	std::vector<TitleItem> titleitems;
	int titlehot;					// マウスが載っている項目 (titleitems の番号、-1: 無し)
	int titlepressed;				// 押している項目
	bool titlepressedwas;			// ペインのボタンを押していた (離すまで)
	int titlemenuopen;				// 開いているメニュー (hmenumain の位置、-1: 無し)
	int titlenext;					// 閉じた後に開くメニュー
	bool titlenextkey;
	POINT titleorigin;				// メニューを開いたときの窓の中の左上 (画面の座標)
	HMENU titlemenusel;				// WM_MENUSELECT で選ばれている項目のメニュー
	UINT titlemenuselflags;
	bool titleactive;				// 窓がアクティブ
	int titlemenuend;				// メニューの名前の右の端
	int titlebuttonsleft;			// ペインのボタンの左の端
	HFONT titlefont, titleglyph, titlebold;	// titlebold: 窓の題 (太字)
	UINT titlefontdpi;
	void ToggleVideoRecord();			// 録画 (M88gn)
	static void VideoAudioCb(void* ctx, const int32* s, int samples, int rate);
	void UpdateDockButtons();			// メニューバーの右のペインの開閉ボタンを出す・消す・描き直す (M88gn)
	int dockbtnstate;					// ボタンを描いたときの状態 (-1: 出していない)
	static WinUI* dockui;
	static void DockViewCb(void* ctx, const RECT* r);
	static void DockHook(DockClient* mon, int side);
	static void DockShowHook(DockClient* mon);
	LRESULT WmParentNotify(HWND, WPARAM, LPARAM);
	LRESULT WmSetFocus(HWND, WPARAM, LPARAM);
	LRESULT WmKillFocus(HWND, WPARAM, LPARAM);
	// ペインを出している間の、PC-8801 の画面の周りの枠 (M88gn)。本体の窓にフォーカスがあれば強調の色、無ければ黒
	void PaintViewFrame(bool focused);
	bool viewframe;						// 枠を描く (画面を枠の分だけ内側に置いている)
	RECT viewframerect;					// 枠の外側 (ペインの間の四角)
	int viewframewidth;
	PC8801::LapMonitor lapmon;			// ラップタイムの窓 (M88gn)
	PC8801::StatusMonitor statmon;		// ステータスの窓 (M88gn)
	PC8801::SubLogMonitor sublogmon;
	PC8801::VideoMonitor videomon;
	uint32 stoptick;		// 前に止まったときのメインの CPU のクロック数 (ストップウォッチ、M88gn)
	bool stoptickvalid;
	char laptext[48];		// 前に出した差 (同じ時刻で 2 回呼ばれたときはこれを出す)
	bool debugnodiskwarned;		// ディスクが無いので保存できないことを一度知らせた
	void SyncDebugSettings(const char* oldkey, const char* newkey);
	char debugkey[MAX_PATH];	// デバッガの設定を保存・読み込みしている今のイメージ (ドライブ 1 のディスクかテープ。空: 無し)
	char tapefile[MAX_PATH];	// 開いているテープのファイル (空: 無し)
	void SetDebugKey(const char* newkey);
	Z80RegMonitor regmon;
	LoadMonitor loadmon;
	DiskManager* diskmgr;
	TapeManager* tapemgr;

	bool exec;

private:
	// メッセージ関数
	LRESULT M88ChangeDisplay(HWND, WPARAM, LPARAM);
	LRESULT M88ChangeVolume(HWND, WPARAM, LPARAM);
	LRESULT M88ApplyConfig(HWND, WPARAM, LPARAM);
	LRESULT M88SendKeyState(HWND, WPARAM, LPARAM);
	LRESULT M88ClipCursor(HWND, WPARAM, LPARAM);
	LRESULT M88TapeNotify(HWND, WPARAM, LPARAM);
	LRESULT M88DebugBreak(HWND, WPARAM, LPARAM);
	LRESULT M88Api(HWND, WPARAM, LPARAM);

	// API (M88gn、uiapi.cpp)
	ApiServer apiserver;
	bool apienabled;				// M88.ini の [API] の Enabled
	int apiport;
	char apitoken[128];
	bool apimanualpause;			// /pause で止めた (止まった理由を manual にする)
	void PowerCycle(bool ask);		// 電源の入れ直し (Control → Power cycle、API の /reset {hard})
	void ApiLoadSettings();
	void ApiSaveSettings();
	void ApiApply();
	void ApiSettingsDialog();
	static INT_PTR CALLBACK ApiDlgProc(HWND, UINT, WPARAM, LPARAM);
	void ApiDispatch(ApiCall* call);
	void ApiControl(ApiCall* call);
	void ApiState(JsonWriter& w, int timedout = -1);
	void ApiDriveObject(JsonWriter& w, int dr);
	void ApiTapeObject(JsonWriter& w);
	const char* ApiReason();
	void ApiSpeed(ApiCall* call);
	void ApiRegisters(ApiCall* call);
	void ApiMemory(ApiCall* call);
	bool ApiReadSpace(int cpu, const char* sname, unsigned __int64 addr, unsigned __int64 len, std::vector<uint8>* out, const char** why, uint* plo = 0, uint* phi = 0, std::vector<uint8>* rommask = 0);
	bool ApiIsRom(int cpu, uint addr);
	static const char* const apiromwhy;
	// 段階 3 (uiapi5.cpp)
	void ApiEventStream(ApiCall* call);
	void ApiMemoryFind(ApiCall* call);
	void ApiSubLog(ApiCall* call);
	void ApiVideo(ApiCall* call);
	void ApiWatches(ApiCall* call);
	void ApiWatchJson(JsonWriter& w, const void* watch);
	void ApiDisasm(ApiCall* call);
	void ApiText(ApiCall* call);
	void ApiKeys(ApiCall* call);
	void ApiKeysClear();
	void ApiHeld(JsonWriter& w);
	void ApiKeyNames(JsonWriter& w);
	void ApiSpaceNames(JsonWriter& w);
	void ApiTextBuffer(std::vector<uint8>* buf, uint* w, uint* h, uint* attrs, uint* bytes, uint* mode, bool* wide);
	struct ApiHeldKey { std::string name; int row, bit; };	// API で押したままのキー (名前か行とビット)
	std::vector<ApiHeldKey> apiheld;
	void ApiScreenshot(ApiCall* call);
	void ApiDrives(ApiCall* call);
	void ApiTape(ApiCall* call);
	void ApiEjectDisk(int dr);
	void ApiEjectTape();
	// アップロードで入れたイメージ (一時ファイル。取り出すと消す)
	struct ApiImageSource { bool upload; std::string temp, name; ApiImageSource() : upload(false) {} };
	ApiImageSource apidisk[2], apitape;
	// 段階 2 (uiapi4.cpp)
	void ApiBreakpoints(ApiCall* call);
	void ApiBreakpointSpaces(JsonWriter& w);
	void ApiStep(ApiCall* call);
	void ApiEvents(ApiCall* call);
	void ApiMemoryWrite(ApiCall* call);
	void ApiRegistersWrite(ApiCall* call);
	void ApiLabels(ApiCall* call);
	void ApiTrace(ApiCall* call);
	void ApiOnStop();					// 止まったとき (ShowPauseStatus から)
	void ApiOnReset(bool hard);
	void ApiEvent(const char* type, const std::string& extra);	// extra は ",\"key\":値" の並び
	std::string apilastbreak;			// 直近の止まり (JSON。空なら無い)
	unsigned __int64 apistopcycle;		// そのときのクロック数
	bool apistopvalid;
	struct ApiEventEntry { unsigned __int64 seq; std::string json; };
	std::vector<ApiEventEntry> apieventlist;
	bool apievents;						// イベントを記録する (既定はオフ)
	int apieventcap;
	unsigned __int64 apieventseq;
	int apisteprest;					// /step の残りの回数
	PC8801::Debugger::CpuTarget apistepcpu;
	DWORD apistepdeadline;
	bool apistepskipset, apistepskipold;	// /step の skip_interrupts (終わったら戻す)
	LRESULT WmDropFiles(HWND, WPARAM, LPARAM);
	LRESULT WmDisplayChange(HWND, WPARAM, LPARAM);
	LRESULT WmKeyDown(HWND, WPARAM, LPARAM);
	LRESULT WmKeyUp(HWND, WPARAM, LPARAM);
	LRESULT WmSysKeyDown(HWND, WPARAM, LPARAM);
	LRESULT WmSysKeyUp(HWND, WPARAM, LPARAM);
	LRESULT WmInitMenu(HWND, WPARAM, LPARAM);
	LRESULT WmQueryNewPalette(HWND, WPARAM, LPARAM);
	LRESULT WmPaletteChanged(HWND, WPARAM, LPARAM);
	LRESULT WmActivate(HWND, WPARAM, LPARAM);
	LRESULT WmTimer(HWND, WPARAM, LPARAM);
	LRESULT WmClose(HWND, WPARAM, LPARAM);
	LRESULT WmCreate(HWND, WPARAM, LPARAM);
	LRESULT WmDestroy(HWND, WPARAM, LPARAM);
	LRESULT WmPaint(HWND, WPARAM, LPARAM);
	LRESULT WmCommand(HWND, WPARAM, LPARAM);
	LRESULT WmSize(HWND, WPARAM, LPARAM);
	LRESULT WmDpiChanged(HWND, WPARAM, LPARAM);
	LRESULT WmGetDpiScaledSize(HWND, WPARAM, LPARAM);
	LRESULT WmDrawItem(HWND, WPARAM, LPARAM);
	LRESULT WmMeasureItem(HWND, WPARAM, LPARAM);
	LRESULT M88StatusMenu(HWND, WPARAM, LPARAM);
	LRESULT WmEnterMenuLoop(HWND, WPARAM, LPARAM);
	LRESULT WmExitMenuLoop(HWND, WPARAM, LPARAM);
	LRESULT WmLButtonDown(HWND, WPARAM, LPARAM);
	LRESULT WmLButtonUp(HWND, WPARAM, LPARAM);
	LRESULT WmRButtonDown(HWND, WPARAM, LPARAM);
	LRESULT WmRButtonUp(HWND, WPARAM, LPARAM);
	LRESULT WmContextMenu(HWND, WPARAM, LPARAM);
	LRESULT WmEnterSizeMove(HWND, WPARAM, LPARAM);
	LRESULT WmExitSizeMove(HWND, WPARAM, LPARAM);
	LRESULT WmMove(HWND, WPARAM, LPARAM);
	LRESULT WmMouseMove(HWND, WPARAM, LPARAM);
	LRESULT WmSetCursor(HWND, WPARAM, LPARAM);
};

