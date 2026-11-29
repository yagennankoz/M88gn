// ---------------------------------------------------------------------------
//	PC-8801 emulator
//	Copyright (C) cisc 1999.
// ---------------------------------------------------------------------------
//	$Id: pc88.h,v 1.45 2003/04/22 13:16:34 cisc Exp $

#pragma once

#include "schedule.h"
#include "device.h"
#include "draw.h"
#include "debugger.h"

// ---------------------------------------------------------------------------
//	使用する Z80 エンジンの種類を決める
//	標準では C++ 版の Z80 エンジンは Release 版ではコンパイルしない設定に
//	なっているので注意！
//
#ifdef USE_Z80_X86
  #define 	CPU_Z80X86			// x86 版の Z80 エンジンを使用する
#endif
//#define 	CPU_TEST			// 2 つの Z80 エンジンを比較実行する
//#define 	CPU_DEBUG			// Z80 エンジンテスト用

#ifdef CPU_Z80X86
 #include "Z80_x86.h"
#else
 #include "Z80C.h"
#endif

#ifdef CPU_TEST
 #include "Z80Test.h"
#endif

#ifdef CPU_DEBUG
 #include "Z80Debug.h"
#endif

// ---------------------------------------------------------------------------
//	仮宣言
//
class DiskManager;
class TapeManager;

namespace PC8801
{
	class Config;
	class Memory;
	class PD8257;
	class KanjiROM;
	class Screen;
	class INTC;
	class CRTC;
	class Base;
	class FDC;
	class SubSystem;
	class SIO;
	class CDIF;
	class OPNIF;
	class Calender;
	class DiskIO;
	class Beep;
	class JoyPad;
}

// ---------------------------------------------------------------------------
//	PC8801 クラス
//
class PC88 : public Scheduler, public ICPUTime
{
public:
#if defined(CPU_DEBUG)
	typedef Z80Debug Z80;
#elif defined(CPU_TEST)
	typedef Z80Test Z80;
#elif defined(CPU_Z80X86) && defined(USE_Z80_X86)
	typedef Z80_x86 Z80;
#else
	typedef Z80C Z80;
#endif

public:
	PC88();
	~PC88();
	
	bool Init(Draw* draw, DiskManager* diskmgr, TapeManager* tape);
	void DeInit();
	
	void Reset();
	void PowerOnMemory();		// 電源の入れ直し (M88gn): メモリを起動時の値に (この後に Reset)
	int Proceed(uint us, uint clock, uint eff);
	void ApplyConfig(PC8801::Config*);
	void SetVolume(PC8801::Config*);
	
	uint IFCALL GetCPUTick() { return cpu1.GetCount(); }
	uint IFCALL GetCPUSpeed() { return clock; }
	uint GetEffectiveSpeed() { return eclock; }
	void TimeSync();
	
	void UpdateScreen(bool refresh = false);
	bool IsCDSupported();
	bool IsN80Supported();
	bool IsN80V2Supported();

	// サブCPUが実際に駆動されているか (デバッガのステップ対象の判定用)。
	// 「Sub CPU の駆動を制御する」設定が有効なとき、サブシステムも FDC も
	// 動いていない間はサブCPUを1命令も実行しない (Execute 参照)
	bool IsSubCPUActive();

	PC8801::Memory* GetMem1() { return mem1; }
	PC8801::SubSystem* GetMem2() { return subsys; }
	PC8801::OPNIF*	GetOPN1() { return opn1; }
	PC8801::OPNIF*	GetOPN2() { return opn2; }
	Z80*			GetCPU1() { return &cpu1; }
	IOBus*			GetBus1() { return &bus1; }		// デバッガの I/O のブレーク・ログ用 (M88gn)
	IOBus*			GetBus2() { return &bus2; }
	Z80*			GetCPU2() { return &cpu2; }
	PC8801::PD8257*	GetDMAC() { return dmac; }
	PC8801::Screen*	GetScreen() { return scrn; }		// デバッガの Video の窓用 (M88gn)
	PC8801::CRTC*	GetCRTC() { return crtc; }
	PC8801::Beep*	GetBEEP() { return beep; }
	PC8801::Debugger* GetDebugger() { return &debugger; }
	IMemoryAccess* GetMemoryAccess1() { return &mm1; }
	IMemoryAccess* GetMemoryAccess2() { return &mm2; }
	IMemoryManager* GetMemoryManager1() { return &mm1; }
	IMemoryManager* GetMemoryManager2() { return &mm2; }
	TapeManager*	GetTapeManager() { return tapemgr; }
	ISoundSource*	GetFDDSound();
	void			FDDMechSound(bool insert);		// ディスクを入れる / 取り出す音

	bool SaveShapshot(const char* filename);
	bool LoadShapshot(const char* filename);

	int  GetFramePeriod();

	// API (M88gn): リセットからのフレーム (VSync) の数と、メインの CPU のクロック数 (ウェイト込み、64 ビット)。
	// SetFrameStop(n) は、フレームの数が n になった VSync で止める (デバッガのブレークの仕組みで。0 なら止めない)
	unsigned __int64 GetFrameCount() const { return framecount; }
	unsigned __int64 GetCycleCount() { int d = int(cpu1.GetCount() - cyclelast); return cyclecount + (d > 0 ? d : 0); }
	void SetFrameStop(unsigned __int64 n) { framestop = n; }
	unsigned __int64 GetFrameStop() const { return framestop; }

public:
	enum SpecialPort
	{
		pint0 = 0x100, 
		pint1, pint2, pint3, pint4, pint5, pint6, pint7,
		pres,			// reset
		pirq,			// IRQ
		piack,			// interrupt acknowledgement
		vrtc,			// vertical retrace
		popnio,			// OPN の入出力ポート 1
		popnio2,		// OPN の入出力ポート 2 (連番)
		psioin,			// SIO 関係
		psioreq,
		psiotx,			// SIO の送信 (テープへ)
		psiotxrdy,		// SIO の送信の終わり (テープから)
		psiomode,		// SIO のモード命令 (テープへ)
		ptimesync,
		portend
	};
	enum SpecialPort2
	{
		pres2 = 0x100,
		pirq2,
		piac2,
		pfdstat,		// FD の動作状況 (b0-1 = LAMP, b2-3 = MODE, b4=SEEK)
		portend2
	};

private:
	void VSync();
	
	int Execute(int ticks);
	void Shorten(int ticks);
	bool ConnectDevices();
	bool ConnectDevices2();
	int GetTicks();
			
private:
	enum CPUMode
	{
		ms11 = 0, ms21 = 1,		// bit 0
		stopwhenidle = 4,		// bit 2
	};
	
	Draw::Region region;
	
	int clock;
	int cpumode;
	int dexc;
	int eclock;

	uint cfgflags;
	uint cfgflag2;
	bool updated;
	
	PC8801::Memory* mem1;
	PC8801::KanjiROM* knj1;
	PC8801::KanjiROM* knj2;
	PC8801::Screen* scrn;
	PC8801::INTC* intc;
	PC8801::CRTC* crtc;
	PC8801::Base* base;
	PC8801::FDC* fdc;
	PC8801::SubSystem* subsys;
	PC8801::SIO* siotape;
	PC8801::SIO* siomidi;
	PC8801::OPNIF* opn1;
	PC8801::OPNIF* opn2;
	PC8801::Calender* caln;
	PC8801::Beep* beep;
	PC8801::PD8257* dmac;
	
protected:
	Draw* draw;
	DiskManager* diskmgr;
	TapeManager* tapemgr;
	PC8801::JoyPad* joypad;
	
	MemoryManager mm1, mm2;
	IOBus bus1, bus2;
	DeviceList devlist;
	
private:
	unsigned __int64 framecount;	// API (M88gn): リセットからのフレームの数
	unsigned __int64 cyclecount;	// リセットから前の VSync までのクロック数
	uint cyclelast;					// 前の VSync のときの cpu1.GetCount()
	unsigned __int64 framestop;		// このフレームの数になったら止める (0: 止めない)

	Z80 cpu1;
	Z80 cpu2;
	PC8801::Debugger debugger;

	friend class PC8801::Base;
};

inline bool PC88::IsCDSupported()
{
	return devlist.Find(DEV_ID('c', 'd', 'i', 'f')) != 0;
}

