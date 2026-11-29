// ---------------------------------------------------------------------------
//	M88 - PC-88 Emulator.
//	Copyright (C) cisc 1997, 1999.
// ---------------------------------------------------------------------------
//  画面制御とグラフィックス画面合成
// ---------------------------------------------------------------------------
//	$Id: screen.h,v 1.17 2003/09/28 14:35:35 cisc Exp $

#pragma once

#include "types.h"
#include "device.h"
#include "draw.h"
#include "config.h"

// ---------------------------------------------------------------------------
//	color mode
//	BITMAP BIT 配置		-- GG GR GB TE TG TR TB 
//	ATTR BIT 配置		G  R  B  CG UL OL SE RE
//
//	b/w mode
//	BITMAP BIT 配置		-- -- G  RE TE TG TB TR
//	ATTR BIT 配置		G  R  B  CG UL OL SE RE
//
namespace PC8801
{

class Memory;
class CRTC;

// ---------------------------------------------------------------------------
//	88 の画面に関するクラス
//
class Screen : public Device
{
public:
	enum IDOut
	{
		reset=0, out30, out31, out32, out33, out52, out53, out54, out55to5b
	};

public:
	Screen(const ID& id);
	~Screen();
	
	bool Init(IOBus* bus, Memory* memory, CRTC* crtc);
	void IOCALL Reset(uint=0, uint=0);
	bool UpdatePalette(Draw* draw);
	bool Is400Line() const { return line400 && !n80mode; }
	// 描画の走査線の本数 (M88gn)。15kHz のモニターは 200 ラインの画面を 200 本で走査する (偶数ラインの設定は走査線の
	// フィルターでは効かない)。24kHz のモニターは 200 ラインの画面も 400 本で走査する (偶数ラインを描かなければ 1 本置きに黒)
	int ScanLines() const { return (!Is400Line() && fv15k) ? 200 : 400; }

	// デバッガの Video の窓用 (M88gn)。パレットは 0～7 の 3 ビットの値
	struct DebugInfo
	{
		uint8 pal[8][3];		// [色][0 = 赤, 1 = 緑, 2 = 青]
		uint8 bg[3];
		uint8 port30, port31, port32, port53;
		bool color, line400, line320, n80mode, displaygraphics;
	};
	void GetDebugInfo(DebugInfo* d) const
	{
		for (int i = 0; i < 8; i++)
			d->pal[i][0] = pal[i].red, d->pal[i][1] = pal[i].green, d->pal[i][2] = pal[i].blue;
		d->bg[0] = bgpal.red, d->bg[1] = bgpal.green, d->bg[2] = bgpal.blue;
		d->port30 = port30, d->port31 = port31, d->port32 = port32, d->port53 = port53;
		d->color = color, d->line400 = line400 && !n80mode, d->line320 = line320;
		d->n80mode = n80mode, d->displaygraphics = displaygraphics;
	}	// 400 ライン (200 ラインなら 640x400 の偶数の行だけが絵)
	void UpdateScreen(uint8* image, int bpl, Draw::Region& region, bool refresh);
	void ApplyConfig(const Config* config);
	
	void IOCALL Out30(uint port, uint data);
	void IOCALL Out31(uint port, uint data);
	void IOCALL Out32(uint port, uint data);
	void IOCALL Out33(uint port, uint data);
	void IOCALL Out52(uint port, uint data);
	void IOCALL Out53(uint port, uint data);
	void IOCALL Out54(uint port, uint data);
	void IOCALL Out55to5b(uint port, uint data);
	
	const Descriptor* IFCALL GetDesc() const { return &descriptor; } 

	uint IFCALL GetStatusSize();
	bool IFCALL SaveStatus(uint8* status);
	bool IFCALL LoadStatus(const uint8* status);

private:
	struct Pal
	{
		uint8 red, blue, green, _pad;
	};
	enum
	{
		ssrev = 1,
	};
	struct Status
	{
		uint rev;
		Pal pal[8], bgpal;
		uint8 p30, p31, p32, p33, p53;
	};

	void CreateTable();
	
	void ClearScreen(uint8* image, int bpl);
	void UpdateScreen200c(uint8* image, int bpl, Draw::Region& region);
	void UpdateScreen200b(uint8* image, int bpl, Draw::Region& region);
	void UpdateScreen400b(uint8* image, int bpl, Draw::Region& region);
	
	void UpdateScreen80c(uint8* image, int bpl, Draw::Region& region);
	void UpdateScreen80b(uint8* image, int bpl, Draw::Region& region);
	void UpdateScreen320c(uint8* image, int bpl, Draw::Region& region);
	void UpdateScreen320b(uint8* image, int bpl, Draw::Region& region);
	
	IOBus* bus;
	Memory* memory;
	CRTC* crtc;
	
	Pal pal[8];
	Pal bgpal;
	int prevgmode;
	int prevpmode;

	static const Draw::Palette palcolor[8];

	const uint8* pex;

	uint8 port30;
	uint8 port31;
	uint8 port32;
	uint8 port33;
	uint8 port53;
	
	bool fullline;
	bool fv15k;
	bool line400;	
	bool line320;		// 320x200 mode
	uint8 displayplane;
	bool displaytext;
	bool palettechanged;
	bool modechanged;
	bool color;
	bool displaygraphics;
	bool texttp;
	bool n80mode;
	bool textpriority;
	bool grphpriority;
	uint8 gmask;
	Config::BASICMode newmode;
	
	static packed BETable0[1 << sizeof(packed)];
	static packed BETable1[1 << sizeof(packed)];
	static packed BETable2[1 << sizeof(packed)];
	static packed E80Table[1 << sizeof(packed)];
	static packed E80SRTable[64];
	static packed E80SRMask[4];
	static packed BE80Table[4];
	static const uint8 palextable[2][8];

private:
	static const Descriptor descriptor;
//	static const InFuncPtr indef[];
	static const OutFuncPtr outdef[];
	static const int16 RegionTable[];
};

}

