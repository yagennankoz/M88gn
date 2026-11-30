// ---------------------------------------------------------------------------
//	M88gn: API (速さ・レジスター・メモリ・逆アセンブル・テキスト画面・キー)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------

#include "headers.h"
#include "ui.h"
#include "apiserver.h"
#include "apijson.h"
#include "labeledit.h"
#include "watchbank.h"
#include "misc.h"
#include "Z80diag.h"
#include "pc88/memview.h"
#include "pc88/crtc.h"
#include "pc88/pd8257.h"

using namespace PC8801;

// クエリの数 (10 進か 0x の 16 進)。無ければ def を返し、読めなければ false
static bool QueryNum(const ApiRequest& req, const char* name, unsigned __int64 def, unsigned __int64* out, bool* present = 0)
{
	const char* s = req.Query(name);
	if (present)
		*present = s != 0;
	if (!s)
	{
		*out = def;
		return true;
	}
	char* e;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
		*out = _strtoui64(s + 2, &e, 16);
	else
		*out = _strtoui64(s, &e, 10);
	return *s && *e == 0;
}

// cpu=main|sub (省略は main)
static bool QueryCpu(const ApiRequest& req, ApiResponse& res, int* cpu)
{
	const char* c = req.Query("cpu");
	if (!c || !strcmp(c, "main"))
		*cpu = 0;
	else if (!strcmp(c, "sub"))
		*cpu = 1;
	else
	{
		res.Error(400, "bad_request", "cpu must be main or sub");
		return false;
	}
	return true;
}

static std::string Hex(const uint8* p, size_t n)
{
	static const char hx[] = "0123456789abcdef";
	std::string s;
	s.reserve(n * 2);
	for (size_t i = 0; i < n; i++)
		s += hx[p[i] >> 4], s += hx[p[i] & 15];
	return s;
}

// ---------------------------------------------------------------------------
//	POST /speed
//
void WinUI::ApiSpeed(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	if (req.method == "POST")
	{
		JsonValue body;
		std::string err;
		if (!JsonValue::Parse(req.body.data(), req.body.size(), &body, &err) || !body.IsObject())
			return res.Error(400, "bad_request", err.empty() ? "request body must be a JSON object" : err.c_str());
		const JsonValue* mv = body.Find("mode");
		const JsonValue* xv = body.Find("multiplier");
		// normal: 等速 (速さの設定 100%)。fast: Burst mode (中の時間を速く進める。CPU の速さは正しいまま)。
		// unlimited: 全力駆動 (CPU をできるだけ速く。中の時間の進み方は正しくない)。multiplier: 等速に対する倍率
		if (xv && !xv->IsNull())
		{
			double m;
			if (!xv->GetNumber(&m) || m < 0.1 || m > 10)
				return res.Error(400, "out_of_range", "multiplier must be 0.1 to 10");
			config.flags &= ~(Config::cpuburst | Config::fullspeed);
			config.speed = int(m * 1000 + 0.5);
		}
		else if (mv && mv->type == JsonValue::t_string)
		{
			config.flags &= ~(Config::cpuburst | Config::fullspeed);
			if (mv->str == "normal")
				config.speed = 1000;
			else if (mv->str == "fast")
				config.flags |= Config::cpuburst;
			else if (mv->str == "unlimited")
				config.flags |= Config::fullspeed;
			else
				return res.Error(400, "bad_request", "mode must be normal, fast or unlimited");
		}
		else
			return res.Error(400, "bad_request", "give mode or multiplier");
		ApplyConfig();
	}
	else if (req.method != "GET")
		return res.Error(405, "method_not_allowed", "use POST (or GET to read)");

	JsonWriter w;
	w.BeginObject();
	if (config.flags & Config::fullspeed)
		w.Key("mode").Str("unlimited").Key("multiplier").Null();
	else if (config.flags & Config::cpuburst)
		w.Key("mode").Str("fast").Key("multiplier").Null();
	else
	{
		w.Key("mode").Str(config.speed == 1000 ? "normal" : "multiplier");
		char buf[32];
		sprintf(buf, "%.3g", config.speed / 1000.0);
		w.Key("multiplier").Raw(buf);
	}
	w.EndObject();
	res.Json(w.Get());
}

// ---------------------------------------------------------------------------
//	GET /registers
//
void WinUI::ApiRegisters(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	if (req.method != "GET" && req.method != "PUT")	// PUT は ApiRegistersWrite が書いた後に呼ぶ
		return res.Error(405, "method_not_allowed", "use GET or PUT");
	int cpu;
	if (!QueryCpu(req, res, &cpu))
		return;
	JsonWriter w;
	core.Lock();
	PC88::Z80* z = cpu ? core.GetCPU2() : core.GetCPU1();
	Z80Reg& r = z->GetRegRef();
	w.BeginObject();
	w.Key("cpu").Str(cpu ? "sub" : "main");
	w.Key("af").Int(z->GetAFSync() & 0xffff);
	w.Key("bc").Int(r.r.w.bc & 0xffff);
	w.Key("de").Int(r.r.w.de & 0xffff);
	w.Key("hl").Int(r.r.w.hl & 0xffff);
	w.Key("af_shadow").Int(r.r_af & 0xffff);
	w.Key("bc_shadow").Int(r.r_bc & 0xffff);
	w.Key("de_shadow").Int(r.r_de & 0xffff);
	w.Key("hl_shadow").Int(r.r_hl & 0xffff);
	w.Key("ix").Int(r.r.w.ix & 0xffff);
	w.Key("iy").Int(r.r.w.iy & 0xffff);
	w.Key("sp").Int(r.r.w.sp & 0xffff);
	w.Key("pc").Int(z->GetPC() & 0xffff);
	w.Key("i").Int(r.ireg);
	w.Key("r").Int(z->GetR() & 0xff);
	w.Key("iff1").Bool(r.iff1);
	w.Key("iff2").Bool(r.iff2);
	w.Key("im").Int(r.intmode);
	w.Key("halted").Bool(z->IsHalted());
	w.EndObject();
	core.Unlock();
	res.Json(w.Get());
}

// ---------------------------------------------------------------------------
//	メモリの space (仕様 §5)
//
enum { sp_cpu = -1, sp_textvram = -2, sp_subram = -3, sp_subrom = -4 };

struct ApiSpace
{
	const char* name;
	int type;			// MemoryViewer::Type か sp_*
	uint lo, hi;		// 置ける番地 (GVRAM は機種で決める)
};

static const ApiSpace apispaces[] =
{
	{ "cpu",      sp_cpu,                  0x0000, 0xffff },
	{ "ram",      MemoryViewer::mainram,   0x0000, 0xffff },
	{ "n88rom",   MemoryViewer::n88rom,    0x0000, 0x7fff },
	{ "nrom",     MemoryViewer::nrom,      0x0000, 0x7fff },
	{ "n88e0",    MemoryViewer::n88e0,     0x6000, 0x7fff },
	{ "n88e1",    MemoryViewer::n88e1,     0x6000, 0x7fff },
	{ "n88e2",    MemoryViewer::n88e2,     0x6000, 0x7fff },
	{ "n88e3",    MemoryViewer::n88e3,     0x6000, 0x7fff },
	{ "eram0",    MemoryViewer::eram0,     0x0000, 0x7fff },
	{ "eram1",    MemoryViewer::eram1,     0x0000, 0x7fff },
	{ "eram2",    MemoryViewer::eram2,     0x0000, 0x7fff },
	{ "eram3",    MemoryViewer::eram3,     0x0000, 0x7fff },
	{ "gvram0",   MemoryViewer::gvram0,    0xc000, 0xffff },
	{ "gvram1",   MemoryViewer::gvram1,    0xc000, 0xffff },
	{ "gvram2",   MemoryViewer::gvram2,    0xc000, 0xffff },
	{ "tvram",    MemoryViewer::tvram,     0xf000, 0xffff },
	{ "textvram", sp_textvram,             0, 0 },
	{ "n80rom",   MemoryViewer::n80rom,    0x0000, 0x7fff },
	{ "n80srrom", MemoryViewer::n80srrom,  0x0000, 0x7fff },
	{ "n80sr1",   MemoryViewer::n80sr1,    0x6000, 0x7fff },
	{ "subram",   sp_subram,               0x4000, 0x7fff },
	{ "subrom",   sp_subrom,               0x0000, 0x1fff },
};
static const int napispaces = sizeof(apispaces) / sizeof(apispaces[0]);

void WinUI::ApiSpaceNames(JsonWriter& w)
{
	w.BeginArray();
	for (int i = 0; i < napispaces; i++)
		w.Str(apispaces[i].name);
	w.EndArray();
}

// テキスト VRAM の行バッファ (DMA で読む所) を写す
void WinUI::ApiTextBuffer(std::vector<uint8>* buf, uint* w, uint* h, uint* attrs, uint* bytes, uint* mode, bool* wide)
{
	CRTC* crtc = core.GetCRTC();
	crtc->GetDebugInfo(w, h, attrs, bytes, mode);
	*wide = crtc->IsWideFont();
	if (!*bytes)
		*bytes = *w + *attrs * 2;
	PD8257* dmac = core.GetDMAC();
	uint base = dmac->GetTextBase();
	uint n = Min(*bytes * *h, 0x4000u);
	buf->resize(n);
	for (uint i = 0; i < n; i++)
		(*buf)[i] = uint8(dmac->ReadDebug(base + i));
}

// space を読む (/memory・/memory/find・/watches で共通)。lo・hi はその space の番地の範囲。
// 範囲の外なら false (why に理由)。len は範囲の終わりで切り詰める
// ROM の中身は API では返さない (M88gn)。ROM の space は読めず (why = apiromwhy)、cpu の space で ROM が見えている所は、
// rommask があれば 1 にして値を 0 に、無ければ読めない (why = apiromwhy)
const char* const WinUI::apiromwhy = "ROM contents are not available through the API";

// CPU がその番地で今 ROM を見ているか (core.Lock の中で呼ぶ)。サブ CPU は 0000-3FFF (ROM 0000-1FFF とその後ろ)
bool WinUI::ApiIsRom(int cpu, uint addr)
{
	addr &= 0xffff;
	if (cpu)
		return addr < 0x4000;
	switch (core.GetMem1()->GetRdBank(addr))
	{
	case Memory::mRAM: case Memory::mTV: case Memory::mG0: case Memory::mG1: case Memory::mG2:
	case Memory::mALU: case Memory::mERAM:
		return false;
	default:
		return true;
	}
}

static bool IsRomSpace(int type)
{
	switch (type)
	{
	case MemoryViewer::n88rom: case MemoryViewer::nrom:
	case MemoryViewer::n88e0: case MemoryViewer::n88e1: case MemoryViewer::n88e2: case MemoryViewer::n88e3:
	case MemoryViewer::n80rom: case MemoryViewer::n80srrom: case MemoryViewer::n80sr1:
	case sp_subrom:
		return true;
	default:
		return false;
	}
}

bool WinUI::ApiReadSpace(int cpu, const char* sname, unsigned __int64 addr, unsigned __int64 len, std::vector<uint8>* out, const char** why, uint* plo, uint* phi, std::vector<uint8>* rommask)
{
	const ApiSpace* sp = 0;
	for (int i = 0; i < napispaces; i++)
		if (!strcmp(apispaces[i].name, sname))
			sp = &apispaces[i];
	if (!sp)
	{
		*why = "unknown space";
		return false;
	}
	core.Lock();
	Memory* mem = core.GetMem1();
	uint lo = sp->lo, hi = sp->hi;
	bool ok = true;
	*why = "addr is out of the space";
	std::vector<uint8> data;
	std::vector<uint8> tb;
	if (sp->type == sp_textvram)
	{
		uint w, h, at, by, mo;
		bool wide;
		ApiTextBuffer(&tb, &w, &h, &at, &by, &mo, &wide);
		lo = 0, hi = tb.empty() ? 0 : uint(tb.size() - 1);
		ok = !tb.empty();
	}
	else if (sp->type == MemoryViewer::gvram0 || sp->type == MemoryViewer::gvram1 || sp->type == MemoryViewer::gvram2)
	{
		// GVRAM の番地は機種で決まる (仕様 §5 の表)
		if (mem->IsN80Mode())
		{
			lo = 0x8000, hi = 0xbfff;
			if (!mem->IsN80SRMode() && sp->type != MemoryViewer::gvram0)
				ok = false, *why = "PC-8001mkII has gvram0 only";
		}
	}
	if (plo)
		*plo = lo;
	if (phi)
		*phi = hi;
	if (ok && (addr < lo || addr > hi))
		ok = false;
	if (ok && IsRomSpace(sp->type))
		ok = false, *why = apiromwhy;
	if (ok)
	{
		unsigned __int64 room = unsigned __int64(hi) - addr + 1;
		uint n = uint(room < len ? room : len);
		data.resize(n);
		if (sp->type == sp_cpu)
		{
			if (rommask)
				rommask->assign(n, 0);
			for (uint i = 0; i < n && ok; i++)
			{
				if (ApiIsRom(cpu, uint(addr) + i))
				{
					if (!rommask)
						ok = false, *why = apiromwhy;
					else
						(*rommask)[i] = 1, data[i] = 0;
					continue;
				}
				data[i] = uint8(core.GetDebugger()->PeekCpu(cpu ? Debugger::cpu_sub : Debugger::cpu_main, uint(addr) + i));
			}
		}
		else if (sp->type == sp_subram)
		{
			for (uint i = 0; i < n; i++)
				data[i] = uint8(core.GetDebugger()->PeekCpu(Debugger::cpu_sub, uint(addr) + i));
		}
		else if (sp->type == sp_textvram)
		{
			for (uint i = 0; i < n; i++)
				data[i] = tb[uint(addr) + i];
		}
		else
		{
			MemoryViewer mv;
			mv.Init(&core);
			SelectWatchBank(mv, sp->type);
			for (uint i = 0; i < n; i++)
				data[i] = uint8(mv.GetBus()->Read8(uint(addr) + i));
		}
	}
	core.Unlock();
	if (!ok)
		return false;
	*out = data;
	return true;
}

// ---------------------------------------------------------------------------
//	GET /memory
//
void WinUI::ApiMemory(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	if (req.method != "GET")
		return res.Error(405, "method_not_allowed", "use GET");
	int cpu;
	if (!QueryCpu(req, res, &cpu))
		return;
	const char* sname = req.Query("space");
	if (!sname)
		return res.Error(400, "bad_request", "space is required");
	const ApiSpace* sp = 0;
	for (int i = 0; i < napispaces; i++)
		if (!strcmp(apispaces[i].name, sname))
			sp = &apispaces[i];
	if (!sp)
		return res.Error(400, "unknown_space", "unknown space");
	unsigned __int64 addr, len;
	bool haslen;
	if (!QueryNum(req, "addr", 0, &addr) || !QueryNum(req, "len", 0, &len, &haslen))
		return res.Error(400, "bad_request", "addr and len must be numbers");
	if (!haslen)
		return res.Error(400, "bad_request", "len is required");
	if (len == 0 || len > 0x100000)
		return res.Error(400, "out_of_range", "len must be 1 to 1048576");
	const char* fmt = req.Query("format");
	bool hex = fmt && !strcmp(fmt, "hex");
	if (fmt && !hex && strcmp(fmt, "bin"))
		return res.Error(400, "bad_request", "format must be bin or hex");

	std::vector<uint8> data;
	const char* why;
	if (!ApiReadSpace(cpu, sp->name, addr, len, &data, &why))
	{
		if (why == apiromwhy)
			return res.Error(403, "rom_protected", why);
		return res.Error(400, "out_of_range", why);
	}

	if (hex)
	{
		JsonWriter w;
		w.BeginObject().Key("cpu").Str(cpu ? "sub" : "main").Key("space").Str(sp->name).Key("addr").UInt(addr)
		 .Key("len").UInt(data.size()).Key("hex").Str(Hex(&data[0], data.size())).EndObject();
		return res.Json(w.Get());
	}
	res.type = "application/octet-stream";
	res.body.assign((const char*) &data[0], data.size());
	char buf[32];
	res.Header("X-Cpu", cpu ? "sub" : "main");
	res.Header("X-Space", sp->name);
	_ui64toa_s(addr, buf, sizeof(buf), 10);
	res.Header("X-Addr", buf);
}

// ---------------------------------------------------------------------------
//	GET /disasm
//
namespace
{
// 逆アセンブラに渡す読み口 (CPU から見たメモリを、状態を変えずに)
struct PeekAccess : public IMemoryAccess
{
	Debugger* dbg;
	Debugger::CpuTarget cpu;
	uint IFCALL Read8(uint addr) { return dbg->PeekCpu(cpu, addr & 0xffff); }
	void IFCALL Write8(uint, uint) {}
};
}

void WinUI::ApiDisasm(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	if (req.method != "GET")
		return res.Error(405, "method_not_allowed", "use GET");
	int cpu;
	if (!QueryCpu(req, res, &cpu))
		return;
	unsigned __int64 addr, count;
	bool hasaddr;
	if (!QueryNum(req, "addr", 0, &addr, &hasaddr) || !QueryNum(req, "count", 16, &count))
		return res.Error(400, "bad_request", "addr and count must be numbers");
	if (addr > 0xffff)
		return res.Error(400, "out_of_range", "addr must be 0 to 65535");
	if (count < 1 || count > 1024)
		return res.Error(400, "out_of_range", "count must be 1 to 1024");

	JsonWriter w;
	core.Lock();
	PeekAccess acc;
	acc.dbg = core.GetDebugger();
	acc.cpu = cpu ? Debugger::cpu_sub : Debugger::cpu_main;
	if (!hasaddr)
		addr = (cpu ? core.GetCPU2() : core.GetCPU1())->GetPC() & 0xffff;		// 省略は今の PC
	Z80Diag diag;
	diag.Init(&acc);
	w.BeginObject().Key("cpu").Str(cpu ? "sub" : "main").Key("addr").UInt(addr).Key("instructions").BeginArray();
	uint a = uint(addr);
	for (unsigned __int64 i = 0; i < count && a < 0x10000; i++)
	{
		// ROM の所は中身を出さない (M88gn)。続く ROM をまとめて 1 つにする
		if (ApiIsRom(cpu, a))
		{
			w.BeginObject().Key("addr").Int(a).Key("rom").Bool(true).EndObject();
			while (a < 0x10000 && ApiIsRom(cpu, a))
				a++;
			continue;
		}
		char text[128];
		uint next = diag.Disassemble(a, text);
		if (next <= a)
			next = a + 1;
		uint n = Min(next - a, 4u);
		bool romtail = false;
		for (uint k = 1; k < n; k++)
			if (ApiIsRom(cpu, a + k))
				romtail = true;
		if (romtail)
		{
			w.BeginObject().Key("addr").Int(a).Key("rom").Bool(true).EndObject();
			a = next;
			continue;
		}
		uint8 b[4];
		for (uint k = 0; k < n; k++)
			b[k] = uint8(acc.Read8(a + k));
		// 字の後ろの空白を落とす
		int tl = lstrlen(text);
		while (tl > 0 && text[tl - 1] == ' ')
			text[--tl] = 0;
		w.BeginObject().Key("addr").Int(a).Key("bytes").Str(Hex(b, n)).Key("text").Str(SjisToUtf8(text));
		const char* label = LabelNow(cpu, a);
		if (label && *label)
			w.Key("label").Str(SjisToUtf8(label));
		w.EndObject();
		a = next;
	}
	w.EndArray().EndObject();
	core.Unlock();
	res.Json(w.Get());
}

// ---------------------------------------------------------------------------
//	GET /text
//	属性の読み方は Video の窓の Text (CellAttrs) と同じ: 各行の後ろの属性の組 (桁, 値) の印の付いた桁に、
//	値を並び順に当てる。色のモード (CRTC の mode bit1) では、bit3 の立った値が色 (bit7-5 = 色、bit4 = セミグラフィック)、
//	ほかが装飾。白黒では装飾だけ (bit7 = セミグラフィック)。装飾: bit0 シークレット、bit1 点滅、bit2 反転、
//	bit4 上線、bit5 下線。色と装飾は行をまたいで引き継ぐ
//
void WinUI::ApiText(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	if (req.method != "GET")
		return res.Error(405, "method_not_allowed", "use GET");
	const char* fmt = req.Query("format");
	bool plain = fmt && !strcmp(fmt, "plain");
	if (fmt && !plain && strcmp(fmt, "full"))
		return res.Error(400, "bad_request", "format must be full or plain");

	std::vector<uint8> tb;
	uint tw, th, attrs, bytes, mode;
	bool wide;
	core.Lock();
	ApiTextBuffer(&tb, &tw, &th, &attrs, &bytes, &mode, &wide);
	core.Unlock();

	bool colormode = (mode & 2) != 0;
	uint step = wide ? 2 : 1;					// 40 桁は偶数の桁だけが出る
	uint cols = (tw + step - 1) / step;
	JsonWriter w;
	w.BeginObject().Key("cols").Int(cols).Key("rows").Int(th);
	std::string all;
	if (!plain)
		w.Key("lines").BeginArray();
	uint cc = 0xe8, dc = 0;
	for (uint y = 0; y < th && (y + 1) * bytes <= tb.size(); y++)
	{
		const uint8* line = &tb[y * bytes];
		const uint8* a = line + tw;
		bool mark[128];
		memset(mark, 0, sizeof(mark));
		for (uint i = 0; i < attrs; i++)
			mark[a[i * 2] & 0x7f] = true;
		uint k = 0;
		std::string text;
		if (!plain)
			w.BeginObject();
		JsonWriter cw;
		cw.BeginArray();
		for (uint x = 0; x < tw && x < 128; x++)
		{
			if (mark[x] && k < attrs)
			{
				uint code = a[k * 2 + 1];
				k++;
				if (colormode && (code & 0x08))
					cc = code;
				else
					dc = code;
			}
			if (x % step)
				continue;
			uint code = line[x];
			bool semi = colormode ? (cc & 0x10) != 0 : (dc & 0x80) != 0;
			int color = colormode ? int((cc >> 5) & 7) : 7;
			// 文字: ASCII (5C は円記号)・半角カナ。セミグラフィックと絵の字は null
			std::string ch;
			bool printable = false;
			if (!semi)
			{
				if (code == 0x5c)
					ch = "\xc2\xa5", printable = true;
				else if (code >= 0x20 && code < 0x7f)
					ch = char(code), printable = true;
				else if (code >= 0xa1 && code <= 0xdf)
				{
					char s[2] = { char(code), 0 };
					ch = SjisToUtf8(s), printable = true;
				}
			}
			text += printable ? ch : std::string(" ");
			if (!plain)
			{
				cw.BeginObject();
				cw.Key("char");
				if (printable)
					cw.Str(ch);
				else
					cw.Null();
				cw.Key("code").Int(code).Key("width").Int(1).Key("color").Int(color)
				  .Key("reverse").Bool((dc & 4) != 0).Key("blink").Bool((dc & 2) != 0).Key("semigraphic").Bool(semi)
				  .Key("secret").Bool((dc & 1) != 0).Key("upperline").Bool((dc & 0x10) != 0).Key("underline").Bool((dc & 0x20) != 0);
				cw.EndObject();
			}
		}
		cw.EndArray();
		// 行の後ろの空白は落とす
		size_t e = text.find_last_not_of(' ');
		std::string trimmed = e == std::string::npos ? std::string() : text.substr(0, e + 1);
		if (plain)
		{
			if (y)
				all += '\n';
			all += trimmed;
		}
		else
		{
			w.Key("text").Str(trimmed).Key("cells").Raw(cw.Get().c_str());
			w.EndObject();
		}
	}
	if (plain)
		w.Key("text").Str(all);
	else
		w.EndArray();
	w.EndObject();
	res.Json(w.Get());
}

// ---------------------------------------------------------------------------
//	キー (POST/GET/DELETE /keys)
//
namespace
{
struct KeyName
{
	const char* name;
	uint8 rb[3];			// 行 << 4 | ビット。0xff で終わり
};
#define K(r, b)	uint8(((r) << 4) | (b))
static const KeyName keynames[] =
{
	{ "A", { K(2,1), 0xff } }, { "B", { K(2,2), 0xff } }, { "C", { K(2,3), 0xff } }, { "D", { K(2,4), 0xff } },
	{ "E", { K(2,5), 0xff } }, { "F", { K(2,6), 0xff } }, { "G", { K(2,7), 0xff } }, { "H", { K(3,0), 0xff } },
	{ "I", { K(3,1), 0xff } }, { "J", { K(3,2), 0xff } }, { "K", { K(3,3), 0xff } }, { "L", { K(3,4), 0xff } },
	{ "M", { K(3,5), 0xff } }, { "N", { K(3,6), 0xff } }, { "O", { K(3,7), 0xff } }, { "P", { K(4,0), 0xff } },
	{ "Q", { K(4,1), 0xff } }, { "R", { K(4,2), 0xff } }, { "S", { K(4,3), 0xff } }, { "T", { K(4,4), 0xff } },
	{ "U", { K(4,5), 0xff } }, { "V", { K(4,6), 0xff } }, { "W", { K(4,7), 0xff } }, { "X", { K(5,0), 0xff } },
	{ "Y", { K(5,1), 0xff } }, { "Z", { K(5,2), 0xff } },
	{ "0", { K(6,0), 0xff } }, { "1", { K(6,1), 0xff } }, { "2", { K(6,2), 0xff } }, { "3", { K(6,3), 0xff } },
	{ "4", { K(6,4), 0xff } }, { "5", { K(6,5), 0xff } }, { "6", { K(6,6), 0xff } }, { "7", { K(6,7), 0xff } },
	{ "8", { K(7,0), 0xff } }, { "9", { K(7,1), 0xff } },
	{ "RETURN", { K(1,7), K(14,0), 0xff } },
	{ "ESC", { K(9,7), 0xff } }, { "SPACE", { K(9,6), 0xff } },
	{ "SHIFT", { K(8,6), K(14,2), 0xff } }, { "RSHIFT", { K(8,6), K(14,3), 0xff } },
	{ "CTRL", { K(8,7), 0xff } }, { "GRPH", { K(8,4), 0xff } }, { "KANA", { K(8,5), 0xff } }, { "CAPS", { K(10,7), 0xff } },
	{ "UP", { K(8,1), 0xff } }, { "DOWN", { K(10,1), 0xff } }, { "LEFT", { K(10,2), 0xff } }, { "RIGHT", { K(8,2), 0xff } },
	{ "F1", { K(9,1), 0xff } }, { "F2", { K(9,2), 0xff } }, { "F3", { K(9,3), 0xff } }, { "F4", { K(9,4), 0xff } },
	{ "F5", { K(9,5), 0xff } },
	{ "F6", { K(8,6), K(9,1), K(12,0) } }, { "F7", { K(8,6), K(9,2), K(12,1) } }, { "F8", { K(8,6), K(9,3), K(12,2) } },
	{ "F9", { K(8,6), K(9,4), K(12,3) } }, { "F10", { K(8,6), K(9,5), K(12,4) } },
	{ "STOP", { K(9,0), 0xff } }, { "COPY", { K(10,4), 0xff } }, { "TAB", { K(10,0), 0xff } },
	{ "BS", { K(8,3), K(12,5), 0xff } }, { "INS", { K(8,3), K(8,6), K(12,6) } }, { "DEL", { K(8,3), K(12,7), 0xff } },
	{ "HOME", { K(8,0), 0xff } }, { "HELP", { K(10,3), 0xff } }, { "ROLLUP", { K(11,0), 0xff } }, { "ROLLDOWN", { K(11,1), 0xff } },
	{ "PC", { K(13,2), 0xff } }, { "ZENKAKU", { K(13,3), 0xff } }, { "KETTEI", { K(9,6), K(13,1), 0xff } }, { "HENKAN", { K(9,6), K(13,0), 0xff } },
	{ "@", { K(2,0), 0xff } }, { "[", { K(5,3), 0xff } }, { "YEN", { K(5,4), 0xff } }, { "]", { K(5,5), 0xff } },
	{ "^", { K(5,6), 0xff } }, { "-", { K(5,7), 0xff } }, { ":", { K(7,2), 0xff } }, { ";", { K(7,3), 0xff } },
	{ ",", { K(7,4), 0xff } }, { ".", { K(7,5), 0xff } }, { "/", { K(7,6), 0xff } }, { "_", { K(7,7), 0xff } },
	{ "NUM0", { K(0,0), 0xff } }, { "NUM1", { K(0,1), 0xff } }, { "NUM2", { K(0,2), 0xff } }, { "NUM3", { K(0,3), 0xff } },
	{ "NUM4", { K(0,4), 0xff } }, { "NUM5", { K(0,5), 0xff } }, { "NUM6", { K(0,6), 0xff } }, { "NUM7", { K(0,7), 0xff } },
	{ "NUM8", { K(1,0), 0xff } }, { "NUM9", { K(1,1), 0xff } }, { "NUM*", { K(1,2), 0xff } }, { "NUM+", { K(1,3), 0xff } },
	{ "NUM=", { K(1,4), 0xff } }, { "NUM,", { K(1,5), 0xff } }, { "NUM.", { K(1,6), 0xff } }, { "NUM-", { K(10,5), 0xff } },
	{ "NUM/", { K(10,6), 0xff } }, { "NUMRETURN", { K(1,7), K(14,1), 0xff } },
};
#undef K
static const int nkeynames = sizeof(keynames) / sizeof(keynames[0]);

// 別名 (仕様の例の「カナ」など)
static const char* KeyAlias(const std::string& n)
{
	if (n == "\xe3\x82\xab\xe3\x83\x8a" || n == "\xe3\x81\x8b\xe3\x81\xaa")	// カナ・かな
		return "KANA";
	if (n == "ENTER")
		return "RETURN";
	if (n == "\\" || n == "\xc2\xa5")		// バックスラッシュ・円記号
		return "YEN";
	if (n == "CLR")
		return "HOME";
	return 0;
}

static const KeyName* FindKey(const std::string& name)
{
	std::string n = name;
	if (const char* a = KeyAlias(n))
		n = a;
	for (size_t i = 0; i < n.size(); i++)
		n[i] = char(toupper((unsigned char) n[i]));
	if (const char* a = KeyAlias(n))
		n = a;
	for (int i = 0; i < nkeynames; i++)
		if (n == keynames[i].name)
			return &keynames[i];
	return 0;
}
}

void WinUI::ApiKeyNames(JsonWriter& w)
{
	w.BeginArray();
	for (int i = 0; i < nkeynames; i++)
		w.Str(keynames[i].name);
	w.EndArray();
}

void WinUI::ApiHeld(JsonWriter& w)
{
	w.BeginObject().Key("held").BeginArray();
	for (size_t i = 0; i < apiheld.size(); i++)
	{
		const ApiHeldKey& h = apiheld[i];
		w.BeginObject();
		if (!h.name.empty())
			w.Key("key").Str(h.name);
		else
			w.Key("row").Int(h.row).Key("bit").Int(h.bit);
		w.EndObject();
	}
	w.EndArray().EndObject();
}

void WinUI::ApiKeysClear()
{
	keyif.ApiClear();
	apiheld.clear();
}

void WinUI::ApiKeys(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;

	if (call->phase > 0)
	{
		// tap を進め終わるまで待つ (止まったら、残りは動かしたときに進む)
		if (keyif.ApiBusy() && !core.IsStopped())
		{
			res.wait = true;
			res.waitms = 5;
			return;
		}
		JsonWriter w;
		ApiHeld(w);
		return res.Json(w.Get());
	}

	if (req.method == "GET")
	{
		JsonWriter w;
		ApiHeld(w);
		return res.Json(w.Get());
	}
	if (req.method == "DELETE")
	{
		ApiKeysClear();
		JsonWriter w;
		ApiHeld(w);
		return res.Json(w.Get());
	}
	if (req.method != "POST")
		return res.Error(405, "method_not_allowed", "use POST, GET or DELETE");

	JsonValue body;
	std::string err;
	if (!JsonValue::Parse(req.body.data(), req.body.size(), &body, &err) || !body.IsObject())
		return res.Error(400, "bad_request", err.empty() ? "request body must be a JSON object" : err.c_str());
	const JsonValue* ev = body.Find("events");
	if (!ev || ev->type != JsonValue::t_array)
		return res.Error(400, "bad_request", "events must be an array");

	// 先に全部確かめる (途中で誤りがあれば何もしない)
	std::vector<WinKeyIF::ApiKeyEvent> q;
	std::vector<ApiHeldKey> held = apiheld;
	int totalframes = 0;
	for (size_t i = 0; i < ev->arr.size(); i++)
	{
		const JsonValue& e = ev->arr[i];
		if (!e.IsObject())
			return res.Error(400, "bad_request", "each event must be an object");
		const JsonValue* av = e.Find("action");
		if (!av || av->type != JsonValue::t_string)
			return res.Error(400, "bad_request", "action is required (down, up or tap)");
		WinKeyIF::ApiKeyEvent k;
		memset(&k, 0, sizeof(k));
		if (av->str == "down")
			k.type = WinKeyIF::ApiKeyEvent::down;
		else if (av->str == "up")
			k.type = WinKeyIF::ApiKeyEvent::up;
		else if (av->str == "tap")
			k.type = WinKeyIF::ApiKeyEvent::tap;
		else
			return res.Error(400, "bad_request", "action must be down, up or tap");

		ApiHeldKey hk;
		hk.row = hk.bit = -1;
		const JsonValue* kv = e.Find("key");
		const JsonValue* rv = e.Find("row");
		const JsonValue* bv = e.Find("bit");
		if (kv && kv->type == JsonValue::t_string)
		{
			const KeyName* kn = FindKey(kv->str);
			if (!kn)
				return res.Error(400, "unknown_key", "unknown key name");
			for (int j = 0; j < 3 && kn->rb[j] != 0xff; j++)
				k.bits[kn->rb[j] >> 4] |= uint8(1 << (kn->rb[j] & 15));
			hk.name = kn->name;
		}
		else if (rv && bv)
		{
			double r, b;
			if (!rv->GetNumber(&r) || !bv->GetNumber(&b))
				return res.Error(400, "bad_request", "row and bit must be numbers");
			if (r < 0 || r > 14 || b < 0 || b > 7 || r != floor(r) || b != floor(b))
				return res.Error(400, "out_of_range", "row must be 0 to 14 and bit 0 to 7");
			k.bits[int(r)] = uint8(1 << int(b));
			hk.row = int(r), hk.bit = int(b);
		}
		else
			return res.Error(400, "bad_request", "give key, or row and bit");

		k.frames = 2;		// tap の既定は 2 フレーム
		if (const JsonValue* fv = e.Find("frames"))
		{
			double f;
			if (!fv->GetNumber(&f) || f != floor(f))
				return res.Error(400, "bad_request", "frames must be an integer");
			if (f < 1 || f > 3600)
				return res.Error(400, "out_of_range", "frames must be 1 to 3600");
			k.frames = int(f);
		}
		if (k.type == WinKeyIF::ApiKeyEvent::tap)
			totalframes += k.frames + 2;
		else
			totalframes += 6;			// down・up の後の待ち

		// 保持の一覧 (同じ名前・同じ座標で同じものとみなす)
		size_t j;
		for (j = 0; j < held.size(); j++)
			if (held[j].name == hk.name && held[j].row == hk.row && held[j].bit == hk.bit)
				break;
		if (k.type == WinKeyIF::ApiKeyEvent::down && j == held.size())
			held.push_back(hk);
		if (k.type == WinKeyIF::ApiKeyEvent::up && j < held.size())
			held.erase(held.begin() + j);
		q.push_back(k);
	}
	apiheld = held;
	keyif.ApiQueue(q);

	// 動いている間は、tap を進め終わってから返す
	if (!core.IsStopped() && keyif.ApiBusy())
	{
		res.wait = true;
		res.waitms = 5;
		res.deadline = GetTickCount() + 10000 + DWORD(totalframes) * 100;
		return;
	}
	JsonWriter w;
	ApiHeld(w);
	res.Json(w.Get());
}
