// ---------------------------------------------------------------------------
//	M88gn: 画面の設定の窓 (Screen → Screen settings...)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------

#include "headers.h"
#include "screencfg.h"
#include "drawd3d11.h"
#include "resource.h"
#include "misc.h"

using namespace PC8801;

// ---------------------------------------------------------------------------
//	描画の部品に渡す値 (WinUI::SetCrtFilter と同じ決め方)
//
void MakeCrtFilterArgs(const Config& c, int a[7])
{
	int disp = Limit(c.screendisplay, int(Config::disp_max), 0);
	// ブラウン管の周辺減光 (bit14-13) と周辺のぼけ (bit16-15)
	int edge = (Limit(c.crtvignette, 3, 0) << 13) | (Limit(c.crtcornerblur, 3, 0) << 15);
	a[0] = c.crtscan, a[1] = c.crtmask, a[2] = c.crtsharp, a[3] = c.crtbright, a[4] = c.crtglow, a[5] = c.crtpitch;
	if (disp == Config::disp_direct)
	{
		// 走査線・マスク・ぼけが無ければ、フィルター無し (最近傍)
		a[0] = a[1] = a[4] = 0;
		a[6] = 0;
	}
	else if (disp == Config::disp_plasma)
	{
		// 0x20: プラズマディスプレイ (ぼけはハレーション)、bit7-6: 階調 (2・4・8・16)、bit12: 黒も弱く光らせる
		a[0] = a[1] = 0;
		a[6] = 0x20 | (Limit(c.plasmalevels, 3, 0) << 6) | (c.plasmabg ? 0x1000 : 0);
	}
	else if (disp == Config::disp_green || disp == Config::disp_white || disp == Config::disp_amber)
	{
		// bit11-8: 白黒の管の蛍光体 (1: 緑 2: 白 3: 琥珀)。マスクは無い
		int phos = disp == Config::disp_green ? 1 : disp == Config::disp_white ? 2 : 3;
		a[1] = 0;
		a[6] = c.crtbreath | (c.crtbreathexp ? 0x10 : 0) | (phos << 8) | edge;
	}
	else
	{
		// 0x10: 明るいと膨らむ、bit11-8 = 4: デジタル RGB (R・G・B をそれぞれ点く・消えるの 2 値に)
		a[6] = c.crtbreath | (c.crtbreathexp ? 0x10 : 0) | (disp == Config::disp_digital ? 0x400 : 0) | edge;
	}
}

// ---------------------------------------------------------------------------
//	窓
//
namespace
{

static const char previewclass[] = "M88gn ScreenPreview";

// コンボの並びと設定の値
static const int dispvalue[7] = { Config::disp_direct, Config::disp_crt, Config::disp_digital, Config::disp_green,
								  Config::disp_amber, Config::disp_white, Config::disp_plasma };
static const char* const dispname[7] = { "Direct (no filter)", "Analogue RGB CRT", "Digital RGB CRT (8 colors)",
										 "Green monochrome CRT", "Amber monochrome CRT", "White monochrome CRT", "Plasma (orange)" };
static const int maskvalue[5] = { 0, 1, 4, 2, 3 };
static const char* const maskname[5] = { "None", "Aperture grille", "Aperture grille (FD, flat)", "Shadow mask", "Slot mask" };
static const char* const monitorname[4] =
{
	"15kHz - draw even lines (default)", "15kHz - don't draw even lines",
	"24kHz - don't draw even lines (default)", "24kHz - draw even lines",
};
static const char* const levelname4[4] = { "Off", "Weak", "Normal", "Strong" };
static const char* const scanname[4] = { "Off", "Weak", "Medium", "Strong" };
static const char* const pitchname[4] = { "Pixel", "0.25mm (14\")", "0.31mm (14\")", "0.39mm (14\")" };
static const char* const sharpname[3] = { "Sharp", "Normal", "Soft" };
static const char* const brightname[3] = { "Low", "Normal", "High" };
static const char* const plasmaname[4] = { "2 (on/off)", "4", "8", "16" };
static const char* const samplename[4] = { "200 lines (text + graphics)", "400 lines (text + graphics)", "White screen", "Black screen" };

// M88 のパレットの 0～7 の明るさ
static const uint8 lv[8] = { 0, 36, 73, 109, 146, 182, 219, 255 };

class ScreenDialog
{
public:
	ScreenDialog(Config& c) : cfg(c), work(c), draw(0), sample(0), hdlg(0) {}
	~ScreenDialog() { delete draw; }

	bool Run(HINSTANCE hinst, HWND owner);

private:
	static INT_PTR CALLBACK DlgProcGate(HWND, UINT, WPARAM, LPARAM);
	INT_PTR DlgProc(HWND, UINT, WPARAM, LPARAM);

	void Init();
	void FillCombo(int id, const char* const* names, int n, int sel);
	int GetSel(int id) { return int(SendDlgItemMessage(hdlg, id, CB_GETCURSEL, 0, 0)); }
	void ReadControls();
	void UpdateEnable();
	void Layout();
	void BuildSample();
	void Apply(bool rebuild);

	Config& cfg;		// 本体の設定 (OK のときだけ書く)
	Config work;		// 窓の中で変えている設定
	WinDrawD3D11* draw;
	int sample;			// サンプルの種類 (0: 200 ライン 1: 400 ライン 2: 白 3: 黒)
	HWND hdlg;
	HWND hpreview;

	// 窓の大きさを変えたときの並べ方: 初めの位置と大きさ
	struct Item { HWND hwnd; RECT rc; int move; };	// move: bit0 = 右へ、bit1 = 下へ、bit2 = 大きさ (サンプルの画面)
	Item items[64];
	int nitems;
	SIZE initsize;
	SIZE minsize;		// 窓の最小の大きさ (外枠)
};

// サンプルの画面の窓 (描画の部品の子の窓を置く台。黒く塗る)
LRESULT CALLBACK PreviewProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	return DefWindowProc(hwnd, msg, wp, lp);
}

bool ScreenDialog::Run(HINSTANCE hinst, HWND owner)
{
	WNDCLASS wc;
	if (!GetClassInfo(hinst, previewclass, &wc))
	{
		memset(&wc, 0, sizeof(wc));
		wc.lpfnWndProc = PreviewProc;
		wc.hInstance = hinst;
		wc.lpszClassName = previewclass;
		wc.hbrBackground = (HBRUSH) GetStockObject(BLACK_BRUSH);
		wc.hCursor = LoadCursor(0, IDC_ARROW);
		RegisterClass(&wc);
	}
	return DialogBoxParam(hinst, MAKEINTRESOURCE(IDD_SCREENCFG), owner, DlgProcGate, (LPARAM) this) == IDOK;
}

INT_PTR CALLBACK ScreenDialog::DlgProcGate(HWND hdlg, UINT msg, WPARAM wp, LPARAM lp)
{
	ScreenDialog* d;
	if (msg == WM_INITDIALOG)
	{
		d = (ScreenDialog*) lp;
		SetWindowLongPtr(hdlg, DWLP_USER, (LONG_PTR) d);
	}
	else
		d = (ScreenDialog*) GetWindowLongPtr(hdlg, DWLP_USER);
	return d ? d->DlgProc(hdlg, msg, wp, lp) : FALSE;
}

void ScreenDialog::FillCombo(int id, const char* const* names, int n, int sel)
{
	HWND cb = GetDlgItem(hdlg, id);
	SendMessage(cb, CB_RESETCONTENT, 0, 0);
	for (int i = 0; i < n; i++)
		SendMessage(cb, CB_ADDSTRING, 0, (LPARAM) names[i]);
	SendMessage(cb, CB_SETCURSEL, Limit(sel, n - 1, 0), 0);
}

void ScreenDialog::Init()
{
	int disp = Limit(work.screendisplay, int(Config::disp_max), 0);
	int dsel = 0, msel = 0;
	for (int i = 0; i < 7; i++)
		if (dispvalue[i] == disp)
			dsel = i;
	for (int i = 0; i < 5; i++)
		if (maskvalue[i] == work.crtmask)
			msel = i;
	bool k15 = (work.flags & Config::fv15k) != 0, full = (work.flags & Config::fullline) != 0;
	int mon = k15 ? (full ? 0 : 1) : (full ? 3 : 2);

	FillCombo(IDC_SCFG_MONITOR, monitorname, 4, mon);
	FillCombo(IDC_SCFG_DISPLAY, dispname, 7, dsel);
	FillCombo(IDC_SCFG_SCAN, scanname, 4, work.crtscan);
	FillCombo(IDC_SCFG_MASK, maskname, 5, msel);
	FillCombo(IDC_SCFG_PITCH, pitchname, 4, work.crtpitch);
	FillCombo(IDC_SCFG_SHARP, sharpname, 3, work.crtsharp);
	FillCombo(IDC_SCFG_BRIGHT, brightname, 3, work.crtbright);
	FillCombo(IDC_SCFG_GLOW, levelname4, 4, work.crtglow);
	FillCombo(IDC_SCFG_BREATH, levelname4, 4, work.crtbreath);
	FillCombo(IDC_SCFG_VIGNETTE, levelname4, 4, work.crtvignette);
	FillCombo(IDC_SCFG_CBLUR, levelname4, 4, work.crtcornerblur);
	FillCombo(IDC_SCFG_PLASMALV, plasmaname, 4, work.plasmalevels);
	FillCombo(IDC_SCFG_SAMPLE, samplename, 4, sample);
	CheckDlgButton(hdlg, IDC_SCFG_EXPAND, work.crtbreathexp ? BST_CHECKED : BST_UNCHECKED);
	CheckDlgButton(hdlg, IDC_SCFG_PLASMABG, work.plasmabg ? BST_CHECKED : BST_UNCHECKED);
	UpdateEnable();
}

void ScreenDialog::ReadControls()
{
	int mon = GetSel(IDC_SCFG_MONITOR);
	work.flags &= ~(Config::fv15k | Config::fullline);
	if (mon <= 1)
		work.flags |= Config::fv15k;
	if (mon == 0 || mon == 3)
		work.flags |= Config::fullline;
	work.screendisplay = dispvalue[Limit(GetSel(IDC_SCFG_DISPLAY), 6, 0)];
	work.crtscan = Limit(GetSel(IDC_SCFG_SCAN), 3, 0);
	work.crtmask = maskvalue[Limit(GetSel(IDC_SCFG_MASK), 4, 0)];
	work.crtpitch = Limit(GetSel(IDC_SCFG_PITCH), 3, 0);
	work.crtsharp = Limit(GetSel(IDC_SCFG_SHARP), 2, 0);
	work.crtbright = Limit(GetSel(IDC_SCFG_BRIGHT), 2, 0);
	work.crtglow = Limit(GetSel(IDC_SCFG_GLOW), 3, 0);
	work.crtbreath = Limit(GetSel(IDC_SCFG_BREATH), 3, 0);
	work.crtvignette = Limit(GetSel(IDC_SCFG_VIGNETTE), 3, 0);
	work.crtcornerblur = Limit(GetSel(IDC_SCFG_CBLUR), 3, 0);
	work.plasmalevels = Limit(GetSel(IDC_SCFG_PLASMALV), 3, 0);
	work.crtbreathexp = IsDlgButtonChecked(hdlg, IDC_SCFG_EXPAND) == BST_CHECKED;
	work.plasmabg = IsDlgButtonChecked(hdlg, IDC_SCFG_PLASMABG) == BST_CHECKED;
	sample = Limit(GetSel(IDC_SCFG_SAMPLE), 3, 0);
}

// その表示の型で使える項目だけ選べるようにする (Screen メニューと同じ)
void ScreenDialog::UpdateEnable()
{
	int disp = Limit(work.screendisplay, int(Config::disp_max), 0);
	bool iscrt = disp == Config::disp_crt || disp == Config::disp_green || disp == Config::disp_white || disp == Config::disp_amber
			  || disp == Config::disp_digital;
	bool color = disp == Config::disp_crt || disp == Config::disp_digital;
	bool plasma = disp == Config::disp_plasma;
	static const int crtids[] = { IDC_SCFG_SCAN, IDC_SCFG_SCAN_L, IDC_SCFG_SHARP, IDC_SCFG_SHARP_L, IDC_SCFG_BRIGHT, IDC_SCFG_BRIGHT_L,
								  IDC_SCFG_BREATH, IDC_SCFG_BREATH_L, IDC_SCFG_EXPAND, IDC_SCFG_VIGNETTE, IDC_SCFG_VIGNETTE_L,
								  IDC_SCFG_CBLUR, IDC_SCFG_CBLUR_L };
	for (int i = 0; i < sizeof(crtids) / sizeof(crtids[0]); i++)
		EnableWindow(GetDlgItem(hdlg, crtids[i]), iscrt);
	static const int maskids[] = { IDC_SCFG_MASK, IDC_SCFG_MASK_L, IDC_SCFG_PITCH, IDC_SCFG_PITCH_L };
	for (int i = 0; i < sizeof(maskids) / sizeof(maskids[0]); i++)
		EnableWindow(GetDlgItem(hdlg, maskids[i]), color);
	EnableWindow(GetDlgItem(hdlg, IDC_SCFG_GLOW), disp != Config::disp_direct);
	EnableWindow(GetDlgItem(hdlg, IDC_SCFG_GLOW_L), disp != Config::disp_direct);
	static const int plasmaids[] = { IDC_SCFG_PLASMALV, IDC_SCFG_PLASMALV_L, IDC_SCFG_PLASMABG };
	for (int i = 0; i < sizeof(plasmaids) / sizeof(plasmaids[0]); i++)
		EnableWindow(GetDlgItem(hdlg, plasmaids[i]), plasma);
}

// ---------------------------------------------------------------------------
//	サンプルの画面を作る (640x400 のパレット番号。エミュレーターの画面と同じ形)
//	パレット: 0～7 デジタルの 8 色 (グラフィック)、8～15 アナログの中間色、16～23 灰色の段、24～31 テキストの 8 色
//	200 ライン: グラフィックは 640x200 を偶数の行に描き、奇数の行は「偶数ラインを描く」なら同じもの、描かなければ黒。
//	テキストは両方の行に描く (CRTC は上下 2 行に書く)。15kHz で偶数ラインを描かないときは、奇数の行はテキストも黒
//	(M88 の Screen と同じ)。15kHz のテキストは 1 文字 8 ライン (16 ラインの字を 2 行ずつ重ねて 2 倍に伸ばす)
//
void ScreenDialog::BuildSample()
{
	if (!draw)
		return;
	uint8* img;
	int bpl;
	if (!draw->Lock(&img, &bpl))
		return;

	PALETTEENTRY pal[32];
	memset(pal, 0, sizeof(pal));
	for (int i = 0; i < 8; i++)
	{
		// PC-8801 のデジタルの色の番号: bit0 = 青、bit1 = 赤、bit2 = 緑
		uint8 b = (i & 1) ? 255 : 0, r = (i & 2) ? 255 : 0, g = (i & 4) ? 255 : 0;
		pal[i].peRed = pal[i + 24].peRed = r;
		pal[i].peGreen = pal[i + 24].peGreen = g;
		pal[i].peBlue = pal[i + 24].peBlue = b;
		pal[i + 16].peRed = pal[i + 16].peGreen = pal[i + 16].peBlue = lv[i];
	}
	// アナログの中間色 (R, G, B の 0～7): 橙・桃・空色・オリーブ・紫・灰・深緑・茶
	static const uint8 analog[8][3] = { {7,3,0}, {7,4,5}, {2,5,7}, {4,4,1}, {4,2,6}, {3,3,3}, {0,3,1}, {4,2,1} };
	for (int i = 0; i < 8; i++)
	{
		pal[8 + i].peRed = lv[analog[i][0]];
		pal[8 + i].peGreen = lv[analog[i][1]];
		pal[8 + i].peBlue = lv[analog[i][2]];
	}
	draw->SetPalette(pal, 0, 32);

	bool line400 = sample == 1;
	bool k15 = (work.flags & Config::fv15k) || (work.basicmode & 2);
	bool full = (work.flags & Config::fullline) != 0;

	// グラフィック (200 ラインなら 640x200、400 ラインなら 640x400。400 ラインは白黒)
	const int gh = line400 ? 400 : 200;
	static uint8 gr[640 * 400];
	memset(gr, sample == 2 ? 7 : 0, sizeof(gr));
	auto pset = [&](int x, int y, int c) { if (x >= 0 && x < 640 && y >= 0 && y < gh) gr[y * 640 + x] = uint8(c); };
	auto box = [&](int x0, int y0, int x1, int y1, int c) { for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) pset(x, y, c); };
	auto line = [&](int x0, int y0, int x1, int y1, int c)
	{
		int dx = abs(x1 - x0), dy = abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx - dy;
		for (;;)
		{
			pset(x0, y0, c);
			if (x0 == x1 && y0 == y1)
				break;
			int e2 = 2 * e;
			if (e2 > -dy) e -= dy, x0 += sx;
			if (e2 < dx) e += dx, y0 += sy;
		}
	};
	if (sample < 2)
	{
		int ys = line400 ? 2 : 1;	// 縦の倍率 (200 ラインの座標で描く)
		auto c = [&](int col) { return line400 ? (col ? 7 : 0) : col; };
		// 色の帯 (デジタルの 8 色・アナログの中間色・灰色の段)
		for (int i = 0; i < 8; i++)
		{
			box(i * 80, 112 * ys, i * 80 + 79, 135 * ys - 1, c(i == 0 ? 16 + 1 : i));
			box(i * 80, 136 * ys, i * 80 + 79, 155 * ys - 1, c(8 + i));
			box(i * 80, 156 * ys, i * 80 + 79, 175 * ys - 1, c(16 + i));
		}
		// 円 (200 ラインでは縦が半分)
		for (int a = 0; a < 720; a++)
		{
			double t = a * 3.14159265358979 / 360;
			pset(int(500 + 62 * cos(t)), int((52 + 31 * sin(t)) * ys), c(6));
			pset(int(500 + 40 * cos(t)), int((52 + 20 * sin(t)) * ys), c(5));
		}
		// 斜めの線
		for (int i = 0; i < 6; i++)
			line(352 + i * 6, 6 * ys, 400 + i * 20, 100 * ys, c(i + 1 < 8 ? i + 2 : 7));
		// 細かい模様 (1 ドットの市松・縦の縞・横の縞)
		for (int y = 6 * ys; y < 36 * ys; y++)
			for (int x = 572; x < 636; x++)
				pset(x, y, ((x + y) & 1) ? c(7) : 0);
		for (int y = 40 * ys; y < 70 * ys; y++)
			for (int x = 572; x < 636; x++)
				pset(x, y, (x & 1) ? c(7) : 0);
		for (int y = 74 * ys; y < 104 * ys; y++)
			for (int x = 572; x < 636; x++)
				pset(x, y, (y & 1) ? c(7) : 0);
		// 白い四角 (明るい所の周りのぼけ)
		box(440, 72 * ys, 470, 96 * ys - 1, c(7));
		box(20, 182 * ys, 300, 189 * ys - 1, c(7));
	}

	// テキスト (80x25、1 文字 8x16。字は GDI で 1 ビットの絵に描く)
	static uint8 tx[640 * 400];		// 字の点 (1)
	static uint8 tcol[80 * 25];		// 字の色 (0～7)
	static uint8 trev[80 * 25];		// 反転
	memset(tx, 0, sizeof(tx));
	memset(tcol, 7, sizeof(tcol));
	memset(trev, 0, sizeof(trev));
	struct TextLine { int row, col, color, rev; const char* s; };
	static const TextLine lines200[] =
	{
		{ 0, 0, 7, 0, "M88gn screen preview" },
		{ 1, 0, 7, 0, "How many files(0-15)?" },
		{ 2, 0, 7, 0, "Ok" },
		{ 3, 0, 5, 0, "10 SCREEN 0,0,0:CLS 3" },
		{ 4, 0, 5, 0, "20 LINE(0,0)-(639,199),7,B" },
		{ 5, 0, 5, 0, "30 CIRCLE(500,52),62,6" },
		{ 6, 0, 6, 0, "ABCDEFGHIJKLMNOPQRSTUVWXYZ" },
		{ 7, 0, 4, 0, "abcdefghijklmnopqrstuvwxyz" },
		{ 8, 0, 7, 0, "0123456789 !\"#$%&'()*+-=" },
		{ 9, 0, 7, 0, "\xb1\xb2\xb3\xb4\xb5 \xb6\xb7\xb8\xb9\xba \xbb\xbc\xbd\xbe\xbf" },	// ｱｲｳｴｵ ｶｷｸｹｺ ｻｼｽｾｿ
		{ 10, 0, 1, 0, "BLUE" }, { 10, 5, 2, 0, "RED" }, { 10, 9, 3, 0, "MAGENTA" }, { 10, 17, 4, 0, "GREEN" },
		{ 10, 23, 5, 0, "CYAN" }, { 10, 28, 6, 0, "YELLOW" }, { 10, 35, 7, 0, "WHITE" },
		{ 11, 0, 7, 1, " REVERSE " }, { 11, 10, 6, 1, " TEXT " },
		{ 24, 0, 7, 1, "color " }, { 24, 7, 7, 1, "auto  " }, { 24, 14, 7, 1, "go to " }, { 24, 21, 7, 1, "list  " },
		{ 24, 28, 7, 1, "run   " },
	};
	static const TextLine linesbw[] =
	{
		{ 0, 0, 0, 0, "M88gn screen preview" },
		{ 1, 0, 0, 0, "Ok" },
	};
	static const TextLine linesblack[] =
	{
		{ 0, 0, 7, 0, "M88gn screen preview" },
		{ 1, 0, 7, 0, "Ok" },
	};
	const TextLine* tl = sample == 2 ? linesbw : sample == 3 ? linesblack : lines200;
	int ntl = sample >= 2 ? 2 : sizeof(lines200) / sizeof(lines200[0]);

	HDC hdc = CreateCompatibleDC(0);
	struct { BITMAPINFOHEADER h; RGBQUAD c[2]; } bi;
	memset(&bi, 0, sizeof(bi));
	bi.h.biSize = sizeof(BITMAPINFOHEADER);
	bi.h.biWidth = 640, bi.h.biHeight = -400;
	bi.h.biPlanes = 1, bi.h.biBitCount = 1;
	bi.c[1].rgbRed = bi.c[1].rgbGreen = bi.c[1].rgbBlue = 255;
	void* bits = 0;
	HBITMAP hbm = CreateDIBSection(hdc, (BITMAPINFO*) &bi, DIB_RGB_COLORS, &bits, 0, 0);
	if (hbm && bits)
	{
		HGDIOBJ oldbm = SelectObject(hdc, hbm);
		PatBlt(hdc, 0, 0, 640, 400, BLACKNESS);
		HFONT font = CreateFont(16, 8, 0, 0, FW_NORMAL, 0, 0, 0, SHIFTJIS_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
								NONANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, "\x82\x6c\x82\x72 \x83\x53\x83\x56\x83\x62\x83\x4e");	// ＭＳ ゴシック
		HGDIOBJ oldf = SelectObject(hdc, font);
		SetTextColor(hdc, RGB(255, 255, 255));
		SetBkMode(hdc, TRANSPARENT);
		for (int i = 0; i < ntl; i++)
		{
			int n = lstrlen(tl[i].s);
			TextOut(hdc, tl[i].col * 8, tl[i].row * 16, tl[i].s, n);
			for (int k = 0; k < n && tl[i].col + k < 80; k++)
			{
				int cell = tl[i].row * 80 + tl[i].col + k;
				tcol[cell] = uint8(tl[i].color);
				trev[cell] = uint8(tl[i].rev);
			}
		}
		SelectObject(hdc, oldf);
		DeleteObject(font);
		GdiFlush();
		const uint8* src = (const uint8*) bits;
		for (int y = 0; y < 400; y++)
			for (int x = 0; x < 640; x++)
				tx[y * 640 + x] = (src[y * 80 + (x >> 3)] >> (7 - (x & 7))) & 1;
		SelectObject(hdc, oldbm);
		DeleteObject(hbm);
	}
	DeleteDC(hdc);
	// 15kHz (200 ライン) のテキストは 1 文字 8 ライン: 16 ラインの字を 2 行ずつ重ね、2 行に同じものを出す
	if (!line400 && k15)
	{
		static uint8 tmp[640 * 400];
		for (int y = 0; y < 400; y++)
		{
			int top = y / 16 * 16 + (y % 16) / 2 * 2;	// 8 ラインの字の (y % 16) / 2 番目 = 16 ラインの字の 2 行を重ねたもの
			for (int x = 0; x < 640; x++)
				tmp[y * 640 + x] = tx[top * 640 + x] | tx[(top + 1) * 640 + x];
		}
		memcpy(tx, tmp, sizeof(tmp));
	}

	// 合わせる
	for (int y = 0; y < 400; y++)
	{
		uint8* d = img + y * bpl;
		bool odd = !line400 && (y & 1);
		bool blankall = odd && !full && k15;		// 15kHz で偶数ラインを描かない: テキストも黒
		bool blankgr = odd && !full;				// 偶数ラインを描かない: グラフィックは黒
		const uint8* g = gr + (line400 ? y : y / 2) * 640;
		for (int x = 0; x < 640; x++)
		{
			int cell = (y / 16) * 80 + x / 8;
			uint8 t = tx[y * 640 + x];
			if (trev[cell])
				t ^= 1;
			uint8 v;
			if (blankall)
				v = 0;
			else if (t)
				v = uint8(24 + tcol[cell]);
			else
				v = blankgr ? 0 : g[x];
			d[x] = v;
		}
	}
	draw->Unlock();
	draw->SetLines((!line400 && k15) ? 200 : 400);	// Screen::ScanLines と同じ
}

// 設定を描画の部品に渡して描き直す
void ScreenDialog::Apply(bool rebuild)
{
	if (!draw)
		return;
	if (rebuild)
		BuildSample();
	int a[7];
	MakeCrtFilterArgs(work, a);
	draw->SetCrtFilter(a[0], a[1], a[2], a[3], a[4], a[5], a[6]);
	RECT rc = { 0, 0, 640, 400 };
	draw->DrawScreen(rc, true);
}

// 窓の大きさに合わせて並べ直す (サンプルの画面は広げ、右の列は右へ、下の段は下へ)
void ScreenDialog::Layout()
{
	RECT rc;
	GetClientRect(hdlg, &rc);
	int dx = rc.right - initsize.cx, dy = rc.bottom - initsize.cy;
	HDWP dwp = BeginDeferWindowPos(nitems);
	for (int i = 0; i < nitems; i++)
	{
		const Item& it = items[i];
		RECT r = it.rc;
		if (it.move & 4)
			r.right += dx, r.bottom += dy;
		else
		{
			if (it.move & 1)
				OffsetRect(&r, dx, 0);
			if (it.move & 2)
				OffsetRect(&r, 0, dy);
		}
		if (dwp)
			dwp = DeferWindowPos(dwp, it.hwnd, 0, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
	}
	if (dwp)
		EndDeferWindowPos(dwp);
	if (draw)
	{
		RECT pr;
		GetClientRect(hpreview, &pr);
		draw->Resize(Max(1, int(pr.right)), Max(1, int(pr.bottom)));
		RECT all = { 0, 0, 640, 400 };
		draw->DrawScreen(all, true);
	}
}

INT_PTR ScreenDialog::DlgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	switch (msg)
	{
	case WM_INITDIALOG:
		{
			hdlg = hwnd;
			hpreview = GetDlgItem(hdlg, IDC_SCFG_PREVIEW);
			Init();

			// 並べ方を覚える: サンプルの画面の右にあるものは右へ、下にあるものは下へ
			RECT rc, pv;
			GetClientRect(hdlg, &rc);
			initsize.cx = rc.right, initsize.cy = rc.bottom;
			GetWindowRect(hpreview, &pv);
			MapWindowPoints(0, hdlg, (POINT*) &pv, 2);
			nitems = 0;
			for (HWND c = GetWindow(hdlg, GW_CHILD); c && nitems < 64; c = GetWindow(c, GW_HWNDNEXT))
			{
				Item& it = items[nitems++];
				it.hwnd = c;
				GetWindowRect(c, &it.rc);
				MapWindowPoints(0, hdlg, (POINT*) &it.rc, 2);
				it.move = 0;
				if (c == hpreview)
					it.move = 4;
				else
				{
					if (it.rc.left >= pv.right)
						it.move |= 1;
					if (it.rc.top >= pv.bottom)
						it.move |= 2;
				}
			}
			GetWindowRect(hdlg, &rc);
			minsize.cx = rc.right - rc.left, minsize.cy = rc.bottom - rc.top;

			// サンプルの画面 (Direct3D 11 の描画の部品。全画面と同じく、台の窓いっぱいに縦横比を保って描く)
			draw = new WinDrawD3D11;
			draw->SetPreview();
			RECT pr;
			GetClientRect(hpreview, &pr);
			if (!draw->Init(hpreview, Max(1, int(pr.right)), Max(1, int(pr.bottom)), 0, 0))
			{
				delete draw;
				draw = 0;
			}
			Apply(true);
			SetTimer(hdlg, 1, 33, 0);		// 伸び縮み (Breathing) を動かす
		}
		return TRUE;

	case WM_TIMER:
		if (wp == 1 && draw)
		{
			RECT none = { 0, 0, 0, 0 };
			draw->DrawScreen(none, false);
		}
		return TRUE;

	case WM_GETMINMAXINFO:
		if (nitems)
		{
			MINMAXINFO* mm = (MINMAXINFO*) lp;
			mm->ptMinTrackSize.x = minsize.cx;
			mm->ptMinTrackSize.y = minsize.cy;
		}
		return TRUE;

	case WM_SIZE:
		if (nitems && wp != SIZE_MINIMIZED)
			Layout();
		return TRUE;

	case WM_COMMAND:
		switch (LOWORD(wp))
		{
		case IDOK:
			ReadControls();
			cfg.flags = (cfg.flags & ~(Config::fv15k | Config::fullline)) | (work.flags & (Config::fv15k | Config::fullline));
			cfg.screendisplay = work.screendisplay;
			cfg.crtdirect = work.screendisplay == Config::disp_direct;	// 前の版のために合わせて書く
			cfg.crtscan = work.crtscan;
			cfg.crtmask = work.crtmask;
			cfg.crtpitch = work.crtpitch;
			cfg.crtsharp = work.crtsharp;
			cfg.crtbright = work.crtbright;
			cfg.crtglow = work.crtglow;
			cfg.crtbreath = work.crtbreath;
			cfg.crtbreathexp = work.crtbreathexp;
			cfg.crtvignette = work.crtvignette;
			cfg.crtcornerblur = work.crtcornerblur;
			cfg.plasmalevels = work.plasmalevels;
			cfg.plasmabg = work.plasmabg;
			EndDialog(hdlg, IDOK);
			return TRUE;
		case IDCANCEL:
			EndDialog(hdlg, IDCANCEL);
			return TRUE;
		default:
			if (HIWORD(wp) == CBN_SELCHANGE || HIWORD(wp) == BN_CLICKED)
			{
				int oldsample = sample;
				uint oldflags = work.flags;
				ReadControls();
				UpdateEnable();
				Apply(sample != oldsample || ((oldflags ^ work.flags) & (Config::fv15k | Config::fullline)) != 0);
				return TRUE;
			}
			break;
		}
		break;

	case WM_DESTROY:
		KillTimer(hdlg, 1);
		if (draw)
		{
			draw->Cleanup();
			delete draw;
			draw = 0;
		}
		break;
	}
	return FALSE;
}

}	// namespace

bool ShowScreenSettings(HINSTANCE hinst, HWND owner, Config& cfg)
{
	ScreenDialog dlg(cfg);
	return dlg.Run(hinst, owner);
}
