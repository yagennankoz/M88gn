// ---------------------------------------------------------------------------
//	M88gn: API 段階 2 (ブレークポイント・止まったときの情報・ステップ・イベント・書き込み・ラベル・トレース)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------
//	決まりは docs/api.yaml。M88gn のブレークポイントは 1 つの一覧 (実行・読み・書き・I/O・パターン) なので、
//	API も /breakpoints 1 つで扱う (/watchpoints は作らない)

#include "headers.h"
#include "ui.h"
#include "apiserver.h"
#include "apijson.h"
#include "labeledit.h"
#include "watchbank.h"
#include "misc.h"
#include "Z80diag.h"
#include "pc88/memview.h"
#include "pc88/memory.h"
#include "status.h"

using namespace PC8801;

// ---------------------------------------------------------------------------
//	共通
//
static bool QNum(const ApiRequest& req, const char* name, unsigned __int64 def, unsigned __int64* out, bool* present = 0)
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

static bool QCpu(const ApiRequest& req, ApiResponse& res, int* cpu)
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

// JSON の欄の cpu (省略は main)
static bool JCpu(const JsonValue& body, ApiResponse& res, int* cpu)
{
	const JsonValue* v = body.Find("cpu");
	if (!v || v->IsNull() || (v->type == JsonValue::t_string && v->str == "main"))
		*cpu = 0;
	else if (v->type == JsonValue::t_string && v->str == "sub")
		*cpu = 1;
	else
	{
		res.Error(400, "bad_request", "cpu must be main or sub");
		return false;
	}
	return true;
}

static bool JNum(const JsonValue& body, const char* name, double* out, bool* present)
{
	const JsonValue* v = body.Find(name);
	*present = v && !v->IsNull();
	if (!*present)
		return true;
	return v->GetNumber(out);
}

static bool ParseBody(const ApiRequest& req, ApiResponse& res, JsonValue* v)
{
	if (req.body.find_first_not_of(" \t\r\n") == std::string::npos)
	{
		*v = JsonValue();
		v->type = JsonValue::t_object;
		return true;
	}
	std::string err;
	if (!JsonValue::Parse(req.body.data(), req.body.size(), v, &err) || !v->IsObject())
	{
		res.Error(400, "bad_request", err.empty() ? "request body must be a JSON object" : err.c_str());
		return false;
	}
	return true;
}

static std::string HexOf(const uint8* p, size_t n)
{
	static const char hx[] = "0123456789abcdef";
	std::string s;
	for (size_t i = 0; i < n; i++)
		s += hx[p[i] >> 4], s += hx[p[i] & 15];
	return s;
}

static bool FromHex(const std::string& h, std::vector<uint8>* out)
{
	if (h.size() % 2)
		return false;
	out->clear();
	for (size_t i = 0; i < h.size(); i += 2)
	{
		if (!isxdigit((unsigned char) h[i]) || !isxdigit((unsigned char) h[i + 1]))
			return false;
		char b[3] = { h[i], h[i + 1], 0 };
		out->push_back(uint8(strtoul(b, 0, 16)));
	}
	return true;
}

// ---------------------------------------------------------------------------
//	バンクと space の名前 (Memory の MemID)
//
struct BankName { const char* name; int bank; };
static const BankName banknames[] =
{
	{ "ram", Memory::mRAM }, { "tvram", Memory::mTV },
	{ "n88rom", Memory::mN88 }, { "nrom", Memory::mN }, { "n80rom", Memory::mN80 }, { "n80srrom", Memory::mN80SR },
	{ "n80sr1", Memory::mN80SR1 },
	{ "n88e0", Memory::mN88E0 }, { "n88e1", Memory::mN88E1 }, { "n88e2", Memory::mN88E2 }, { "n88e3", Memory::mN88E3 },
	{ "gvram0", Memory::mG0 }, { "gvram1", Memory::mG1 }, { "gvram2", Memory::mG2 }, { "alu", Memory::mALU },
	{ "cdrom0", Memory::mCD0 }, { "cdrom1", Memory::mCD1 }, { "dic", Memory::mJISYO },
	{ "e1", Memory::mE1 }, { "e2", Memory::mE2 }, { "e3", Memory::mE3 }, { "e4", Memory::mE4 },
	{ "e5", Memory::mE5 }, { "e6", Memory::mE6 }, { "e7", Memory::mE7 },
	{ "eram0", Memory::mERAM }, { "eram1", Memory::mERAM + 1 }, { "eram2", Memory::mERAM + 2 }, { "eram3", Memory::mERAM + 3 },
};

static const char* BankApiName(int bank)
{
	for (int i = 0; i < int(sizeof(banknames) / sizeof(banknames[0])); i++)
		if (banknames[i].bank == bank)
			return banknames[i].name;
	return "other";
}

// ブレークポイント・ラベルで指定できるバンク (ウォッチと同じ一覧)。見つからなければ 0
static const WatchBank* BankByApiName(const std::string& name)
{
	for (int i = 0; i < nwatchbanks; i++)
		if (name == BankApiName(watchbanks[i].type))
			return &watchbanks[i];
	return 0;
}

void WinUI::ApiBreakpointSpaces(JsonWriter& w)
{
	w.BeginArray().Str("cpu");
	for (int i = 0; i < nwatchbanks; i++)
		w.Str(BankApiName(watchbanks[i].type));
	w.EndArray();
}

// ---------------------------------------------------------------------------
//	ブレークポイント
//
static void BreakPointJson(JsonWriter& w, const Debugger::BreakPoint& bp)
{
	char id[16];
	wsprintf(id, "b%u", bp.id);
	w.BeginObject().Key("id").Str(id).Key("cpu").Str(bp.cpu == Debugger::cpu_sub ? "sub" : "main");
	if (bp.io)
	{
		w.Key("io").Bool(true).Key("port").Int(bp.addr & 0xff).Key("length").Int(bp.length)
		 .Key("read").Bool(bp.read).Key("write").Bool(bp.write);
	}
	else if (bp.pattern)
	{
		w.Key("space").Str(bp.cpu == Debugger::cpu_sub ? "cpu" : BankApiName(bp.patbank))
		 .Key("address").Int(bp.addr).Key("length").Int(bp.length);
		w.Key("pattern").BeginObject().Key("bytes").Str(HexOf(bp.pat, bp.patlen));
		if (!(bp.patflags & Debugger::pat_hex))
		{
			std::string t((const char*) bp.pat, bp.patlen);
			w.Key("text").Str(SjisToUtf8(t.c_str()));
		}
		w.Key("nocase").Bool((bp.patflags & Debugger::pat_nocase) != 0).EndObject();
	}
	else
	{
		w.Key("space").Str(bp.usebank && bp.cpu == Debugger::cpu_main ? BankApiName(bp.bank) : "cpu")
		 .Key("address").Int(bp.addr).Key("length").Int(bp.length)
		 .Key("exec").Bool(bp.exec).Key("read").Bool(bp.read).Key("write").Bool(bp.write);
	}
	w.Key("enabled").Bool(bp.enabled).Key("condition").Str(SjisToUtf8(bp.cond)).Key("hit_count").Int(bp.hitcount)
	 .Key("hits").Int(bp.hits).Key("comment").Str(SjisToUtf8(bp.comment)).EndObject();
}

// "b12" → 12 (違えば 0)
static uint ParseBpId(const std::string& s)
{
	if (s.size() < 2 || s[0] != 'b')
		return 0;
	char* e;
	unsigned long v = strtoul(s.c_str() + 1, &e, 10);
	return *e ? 0 : uint(v);
}

// 条件・回数・コメント・有効 (追加と PATCH で共通)。誤りなら false
static bool BpCommonFields(const JsonValue& body, ApiResponse& res, Debugger::BreakPoint* bp)
{
	if (const JsonValue* v = body.Find("enabled"))
	{
		if (v->type != JsonValue::t_bool)
			return res.Error(400, "bad_request", "enabled must be true or false"), false;
		bp->enabled = v->b;
	}
	if (const JsonValue* v = body.Find("condition"))
	{
		if (v->type != JsonValue::t_string && !v->IsNull())
			return res.Error(400, "bad_request", "condition must be a string"), false;
		std::string c = v->IsNull() ? "" : Utf8ToSjis(v->str.c_str());
		if (c.size() >= sizeof(bp->cond))
			return res.Error(400, "bad_request", "condition is too long (63 bytes)"), false;
		char err[128];
		if (!Debugger::CheckCondition(c.c_str(), err))
		{
			std::string m = "condition: " + SjisToUtf8(err);
			return res.Error(400, "bad_request", m.c_str()), false;
		}
		lstrcpy(bp->cond, c.c_str());
	}
	if (const JsonValue* v = body.Find("hit_count"))
	{
		double d;
		if (!v->GetNumber(&d) || d < 0 || d != floor(d) || d > 1e9)
			return res.Error(400, "bad_request", "hit_count must be a non-negative integer"), false;
		bp->hitcount = uint(d);
	}
	if (const JsonValue* v = body.Find("comment"))
	{
		if (v->type != JsonValue::t_string && !v->IsNull())
			return res.Error(400, "bad_request", "comment must be a string"), false;
		std::string c = v->IsNull() ? "" : Utf8ToSjis(v->str.c_str());
		if (c.size() >= sizeof(bp->comment))
			return res.Error(400, "bad_request", "comment is too long (63 bytes)"), false;
		lstrcpy(bp->comment, c.c_str());
	}
	return true;
}

void WinUI::ApiBreakpoints(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	const std::string& p = req.path;
	const std::string& m = req.method;
	Debugger* dbg = core.GetDebugger();

	if (p == "/breakpoints")
	{
		if (m == "GET")
		{
			JsonWriter w;
			w.BeginObject().Key("breakpoints").BeginArray();
			core.Lock();
			for (int i = 0; i < dbg->GetBreakPointCount(); i++)
			{
				Debugger::BreakPoint bp;
				if (dbg->GetBreakPoint(i, &bp))
					BreakPointJson(w, bp);
			}
			core.Unlock();
			w.EndArray().EndObject();
			return res.Json(w.Get());
		}
		if (m != "POST")
			return res.Error(405, "method_not_allowed", "use GET or POST");

		// 追加
		JsonValue body;
		if (!ParseBody(req, res, &body))
			return;
		int cpu;
		if (!JCpu(body, res, &cpu))
			return;
		Debugger::BreakPoint bp;
		bp.cpu = uint8(cpu);
		bp.enabled = true;
		double d;
		bool has;
		const JsonValue* iov = body.Find("io");
		const JsonValue* patv = body.Find("pattern");
		const JsonValue* spv = body.Find("space");
		std::string space = spv && spv->type == JsonValue::t_string ? spv->str : "";
		if (iov && iov->type == JsonValue::t_bool && iov->b)
		{
			// I/O ポート
			bp.io = true;
			if (!JNum(body, "port", &d, &has) || !has || d < 0 || d > 255 || d != floor(d))
				return res.Error(400, "bad_request", "port (0-255) is required");
			bp.addr = uint(d);
			bp.length = 1;
			if (!JNum(body, "length", &d, &has) || (has && (d < 1 || d != floor(d))))
				return res.Error(400, "bad_request", "length must be a positive integer");
			if (has)
				bp.length = uint(d);
			if (bp.addr + bp.length > 0x100)
				return res.Error(400, "out_of_range", "the ports must be within 00-FF");
			const JsonValue* rv = body.Find("read");
			const JsonValue* wv = body.Find("write");
			bp.read = rv && rv->type == JsonValue::t_bool && rv->b;
			bp.write = wv && wv->type == JsonValue::t_bool && wv->b;
			if (!bp.read && !bp.write)
				return res.Error(400, "bad_request", "an I/O breakpoint needs read (IN) or write (OUT)");
		}
		else
		{
			if (!JNum(body, "address", &d, &has) || !has || d < 0 || d > 0xffff || d != floor(d))
				return res.Error(400, "bad_request", "address (0-65535) is required");
			bp.addr = uint(d);
			bp.length = 1;
			if (!JNum(body, "length", &d, &has) || (has && (d < 1 || d != floor(d))))
				return res.Error(400, "bad_request", "length must be a positive integer");
			if (has)
				bp.length = uint(d);
			if (bp.addr + bp.length > 0x10000)
				return res.Error(400, "out_of_range", "the range must be within 0000-FFFF");

			if (patv && !patv->IsNull())
			{
				// パターン
				if (!patv->IsObject())
					return res.Error(400, "bad_request", "pattern must be an object");
				std::vector<uint8> bytes;
				const JsonValue* bv = patv->Find("bytes");
				const JsonValue* tv = patv->Find("text");
				if (bv && bv->type == JsonValue::t_string)
				{
					if (!FromHex(bv->str, &bytes))
						return res.Error(400, "bad_request", "pattern.bytes must be hex digits");
					bp.patflags = Debugger::pat_hex;
				}
				else if (tv && tv->type == JsonValue::t_string)
				{
					std::string t = Utf8ToSjis(tv->str.c_str());
					bytes.assign(t.begin(), t.end());
					const JsonValue* nv = patv->Find("nocase");
					if (nv && nv->type == JsonValue::t_bool && nv->b)
						bp.patflags = Debugger::pat_nocase;
				}
				else
					return res.Error(400, "bad_request", "pattern needs bytes or text");
				if (bytes.empty() || bytes.size() > Debugger::patmax)
					return res.Error(400, "out_of_range", "pattern must be 1 to 64 bytes");
				bp.pattern = true;
				bp.patlen = uint8(bytes.size());
				memcpy(bp.pat, &bytes[0], bytes.size());
				bp.patbank = uint8(Memory::mRAM);
				if (cpu == 0 && !space.empty() && space != "cpu")
				{
					const WatchBank* wb = BankByApiName(space);
					static const int patbanks[] = { Memory::mRAM, Memory::mTV, Memory::mG0, Memory::mG1, Memory::mG2,
													Memory::mERAM, Memory::mERAM + 1, Memory::mERAM + 2, Memory::mERAM + 3 };
					bool ok = false;
					for (int i = 0; wb && i < 9; i++)
						ok |= wb->type == patbanks[i];
					if (!ok)
						return res.Error(400, "unsupported_space", "a pattern can watch ram, eram0-3, gvram0-2 or tvram");
					bp.patbank = uint8(wb->type);
					if (!WatchBankFits(wb, bp.addr, bp.length))
						return res.Error(400, "out_of_range", "the range is out of the space");
				}
				if (bp.length < bp.patlen)
					return res.Error(400, "out_of_range", "length must not be shorter than the pattern");
			}
			else
			{
				// 実行・読み・書き
				const JsonValue* ev = body.Find("exec");
				const JsonValue* rv = body.Find("read");
				const JsonValue* wv = body.Find("write");
				bp.exec = ev && ev->type == JsonValue::t_bool && ev->b;
				bp.read = rv && rv->type == JsonValue::t_bool && rv->b;
				bp.write = wv && wv->type == JsonValue::t_bool && wv->b;
				if (!bp.exec && !bp.read && !bp.write)
					return res.Error(400, "bad_request", "give exec, read or write (or io / pattern)");
				if (!space.empty() && space != "cpu")
				{
					if (cpu == 1)
						return res.Error(400, "unsupported_space", "the sub CPU has no banks (use space cpu)");
					const WatchBank* wb = BankByApiName(space);
					if (!wb)
						return res.Error(400, "unsupported_space", "unknown or unsupported space for a breakpoint (see breakpoint_spaces in /info)");
					if (!WatchBankFits(wb, bp.addr, bp.length))
						return res.Error(400, "out_of_range", "the range is out of the space");
					bp.usebank = true;
					bp.bank = uint8(wb->type);
				}
			}
		}
		if (!BpCommonFields(body, res, &bp))
			return;
		core.Lock();
		int idx = dbg->AddBreakPoint(bp, false);		// API で足したものはまとめない
		Debugger::BreakPoint nb;
		dbg->GetBreakPoint(idx, &nb);
		core.Unlock();
		JsonWriter w;
		BreakPointJson(w, nb);
		res.status = 201;
		return res.Json(w.Get());
	}

	// /breakpoints/{id}
	uint id = ParseBpId(p.substr(13));
	core.Lock();
	int idx = id ? dbg->FindBreakPointById(id) : -1;
	Debugger::BreakPoint bp;
	bool found = idx >= 0 && dbg->GetBreakPoint(idx, &bp);
	core.Unlock();
	if (!found)
		return res.Error(404, "not_found", "no breakpoint with this id");
	if (m == "GET")
	{
		JsonWriter w;
		BreakPointJson(w, bp);
		return res.Json(w.Get());
	}
	if (m == "DELETE")
	{
		core.Lock();
		dbg->DeleteBreakPoint(idx);
		core.Unlock();
		res.status = 204;
		res.type = "application/json";
		res.body.clear();
		return;
	}
	if (m != "PATCH")
		return res.Error(405, "method_not_allowed", "use GET, PATCH or DELETE");
	JsonValue body;
	if (!ParseBody(req, res, &body))
		return;
	if (!BpCommonFields(body, res, &bp))
		return;
	core.Lock();
	dbg->SetBreakPoint(idx, bp);			// 回数 (hits) は 0 に戻る
	dbg->GetBreakPoint(idx, &bp);
	core.Unlock();
	JsonWriter w;
	BreakPointJson(w, bp);
	res.Json(w.Get());
}

// ---------------------------------------------------------------------------
//	止まったとき (ShowPauseStatus から): last_break を作り、イベントに残す
//
void WinUI::ApiOnStop()
{
	unsigned __int64 cycle;
	core.Lock();
	cycle = core.GetCycleCount();
	core.SetFrameStop(0);			// ほかの理由で止まったら、/run {frames} の残りは捨てる
	core.Unlock();
	if (apistopvalid && cycle == apistopcycle && !apilastbreak.empty())
		return;						// 同じ止まりの 2 回目の知らせ

	Debugger* dbg = core.GetDebugger();
	bool broken = dbg->IsBroken();
	Debugger::BreakReason r = broken ? dbg->GetBreakReason() : Debugger::brk_user;
	const char* access;
	switch (r)
	{
	case Debugger::brk_exec:		access = "exec"; break;
	case Debugger::brk_memread:		access = "read"; break;
	case Debugger::brk_memwrite:	access = "write"; break;
	case Debugger::brk_ioread:		access = "in"; break;
	case Debugger::brk_iowrite:		access = "out"; break;
	case Debugger::brk_pattern:		access = "pattern"; break;
	case Debugger::brk_step:		access = "step"; break;
	case Debugger::brk_frame:		access = apimanualpause ? "manual" : "frame"; break;
	default:						access = "manual"; break;
	}
	int cpu = broken ? dbg->GetBreakCpu() : 0;
	JsonWriter w;
	w.BeginObject();
	if (broken && dbg->GetBreakId())
	{
		char id[16];
		wsprintf(id, "b%u", dbg->GetBreakId());
		w.Key("id").Str(id);
	}
	w.Key("cpu").Str(cpu ? "sub" : "main").Key("access").Str(access);
	uint addr = broken ? dbg->GetBreakAddr() : ((cpu ? core.GetCPU2() : core.GetCPU1())->GetPC() & 0xffff);
	w.Key("addr").Int(addr);
	if (broken && (r == Debugger::brk_memread || r == Debugger::brk_memwrite || r == Debugger::brk_pattern || r == Debugger::brk_exec)
		&& dbg->GetBreakBank() >= 0)
		w.Key("space").Str(BankApiName(dbg->GetBreakBank()));
	// ROM から読んだ値は出さない (M88gn)
	if (broken && dbg->GetBreakData() >= 0 && r != Debugger::brk_exec && !(r == Debugger::brk_memread && ApiIsRom(cpu, addr)))
		w.Key("value").Int(dbg->GetBreakData() & 0xff);
	w.Key("pc").Int(broken ? dbg->GetBreakPC() & 0xffff : addr);
	w.Key("cycle").UInt(cycle);
	w.Key("cycles_since_last_break");
	if (apistopvalid && cycle >= apistopcycle)
		w.UInt(cycle - apistopcycle);
	else
		w.Null();
	w.EndObject();
	apilastbreak = w.Get();
	apistopcycle = cycle;
	apistopvalid = true;

	std::string ex = ",\"reason\":\"";
	ex += ApiReason();
	ex += "\",\"break\":" + apilastbreak;
	ApiEvent("break", ex);
}

void WinUI::ApiOnReset(bool hard)
{
	apilastbreak.clear();
	apistopvalid = false;
	ApiEvent("reset", hard ? ",\"hard\":true" : ",\"hard\":false");
}

// ---------------------------------------------------------------------------
//	イベント
//
void WinUI::ApiEvent(const char* type, const std::string& extra)
{
	if (!apievents)
		return;
	unsigned __int64 seq = ++apieventseq;
	core.Lock();
	unsigned __int64 cycle = core.GetCycleCount(), frame = core.GetFrameCount();
	core.Unlock();
	char head[160];
	char sb[24], cb[24], fb[24];
	_ui64toa_s(seq, sb, sizeof(sb), 10);
	_ui64toa_s(cycle, cb, sizeof(cb), 10);
	_ui64toa_s(frame, fb, sizeof(fb), 10);
	wsprintf(head, "{\"cursor\":\"e%s\",\"type\":\"%s\",\"cycle\":%s,\"frame\":%s", sb, type, cb, fb);
	ApiEventEntry e;
	e.seq = seq;
	e.json = std::string(head) + extra + "}";
	apieventlist.push_back(e);
	if (apieventlist.size() > size_t(apieventcap))
		apieventlist.erase(apieventlist.begin(), apieventlist.begin() + (apieventlist.size() - apieventcap));
}

void WinUI::ApiEvents(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	const std::string& m = req.method;
	if (m == "POST")
	{
		JsonValue body;
		if (!ParseBody(req, res, &body))
			return;
		if (const JsonValue* v = body.Find("enabled"))
		{
			if (v->type != JsonValue::t_bool)
				return res.Error(400, "bad_request", "enabled must be true or false");
			apievents = v->b;
		}
		double d;
		bool has;
		if (!JNum(body, "capacity", &d, &has) || (has && (d < 16 || d > 100000 || d != floor(d))))
			return res.Error(400, "out_of_range", "capacity must be 16 to 100000");
		if (has)
		{
			apieventcap = int(d);
			if (apieventlist.size() > size_t(apieventcap))
				apieventlist.erase(apieventlist.begin(), apieventlist.begin() + (apieventlist.size() - apieventcap));
		}
	}
	else if (m == "DELETE")
		apieventlist.clear();
	else if (m != "GET")
		return res.Error(405, "method_not_allowed", "use GET, POST or DELETE");

	// since のカーソルより後を返す
	unsigned __int64 since = 0;
	bool hassince = false;
	if (const char* s = req.Query("since"))
	{
		if (s[0] != 'e')
			return res.Error(400, "bad_request", "since must be a cursor returned by this API");
		char* e;
		since = _strtoui64(s + 1, &e, 10);
		if (*e)
			return res.Error(400, "bad_request", "since must be a cursor returned by this API");
		hassince = true;
	}
	JsonWriter w;
	w.BeginObject().Key("enabled").Bool(apievents).Key("capacity").Int(apieventcap).Key("events").BeginArray();
	unsigned __int64 last = hassince ? since : 0;
	bool dropped = false;
	if (hassince && !apieventlist.empty() && apieventlist.front().seq > since + 1)
		dropped = true;			// カーソルより後のものを捨ててしまった
	if (m == "GET")
	{
		for (size_t i = 0; i < apieventlist.size(); i++)
		{
			if (hassince && apieventlist[i].seq <= since)
				continue;
			w.Raw(apieventlist[i].json.c_str());
			last = apieventlist[i].seq;
		}
	}
	w.EndArray();
	char cur[32];
	char nb[24];
	_ui64toa_s(m == "GET" ? last : apieventseq, nb, sizeof(nb), 10);
	wsprintf(cur, "e%s", nb);
	w.Key("cursor").Str(cur).Key("dropped").Bool(dropped).EndObject();
	res.Json(w.Get());
}

// ---------------------------------------------------------------------------
//	ステップ (/step・/step-over・/step-out・/run-to)
//	止まるまで待って止まった状態を返す。timeout_ms (既定 10 秒) で止まらなければ、動いたままの状態を返す
//
void WinUI::ApiStep(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	const std::string& p = req.path;

	if (call->phase > 0)
	{
		bool stopped = core.IsStopped();
		if (stopped)
		{
			M88DebugBreak(hwnd, 0, 0);
			// 続きのステップ (count)。ステップで止まったときだけ続ける (ブレークポイントで止まったらそこまで)
			if (apisteprest > 0 && core.GetDebugger()->IsBroken() && core.GetDebugger()->GetBreakReason() == Debugger::brk_step)
			{
				apisteprest--;
				core.StepIn(apistepcpu);
				res.wait = true;
				res.waitms = 1;
				res.deadline = apistepdeadline + 5000;
				return;
			}
		}
		else if (int(GetTickCount() - apistepdeadline) < 0)
		{
			res.wait = true;
			res.waitms = 2;
			res.deadline = apistepdeadline + 5000;
			return;
		}
		// 終わり (止まった・時間切れ)
		if (apistepskipset)
		{
			core.GetDebugger()->SetIntSkipEnabled(apistepskipold);
			apistepskipset = false;
		}
		// 時間切れ (止まらずに timeout_ms が過ぎた) なら timed_out = true (M88gn)
		JsonWriter w;
		core.Lock();
		ApiState(w, stopped ? 0 : 1);
		core.Unlock();
		return res.Json(w.Get());
	}

	if (req.method != "POST")
		return res.Error(405, "method_not_allowed", "use POST");
	JsonValue body;
	if (!ParseBody(req, res, &body))
		return;
	int cpu;
	if (!JCpu(body, res, &cpu))
		return;
	Debugger::CpuTarget t = cpu ? Debugger::cpu_sub : Debugger::cpu_main;
	double d;
	bool has;
	unsigned timeout = 10000;
	if (!JNum(body, "timeout_ms", &d, &has) || (has && (d < 0 || d > 600000)))
		return res.Error(400, "out_of_range", "timeout_ms must be 0 to 600000");
	if (has)
		timeout = unsigned(d);
	bool runto = p == "/run-to";
	if (!runto && !core.IsStopped())
		return res.Error(409, "not_paused", "stop the emulation (POST /pause) before stepping");
	if (t == Debugger::cpu_sub && !core.IsSubCPUActive())
		return res.Error(409, "cpu_idle", "the sub CPU is not running now (it runs only while the disk system works)");

	apisteprest = 0;
	apistepcpu = t;
	apistepskipset = false;
	if (p == "/step")
	{
		int count = 1;
		if (!JNum(body, "count", &d, &has) || (has && (d < 1 || d > 100000 || d != floor(d))))
			return res.Error(400, "out_of_range", "count must be 1 to 100000");
		if (has)
			count = int(d);
		if (const JsonValue* v = body.Find("skip_interrupts"))
		{
			if (v->type != JsonValue::t_bool)
				return res.Error(400, "bad_request", "skip_interrupts must be true or false");
			apistepskipold = core.GetDebugger()->IsIntSkipEnabled();
			apistepskipset = true;
			core.GetDebugger()->SetIntSkipEnabled(v->b);
		}
		apisteprest = count - 1;
		core.StepIn(t);
	}
	else if (p == "/step-over")
		core.StepOver(t);
	else if (p == "/step-out")
	{
		if (!core.StepOut(t))
			return res.Error(409, "cannot_step_out", "the return address could not be found on the stack");
	}
	else
	{
		if (!JNum(body, "address", &d, &has) || !has || d < 0 || d > 0xffff || d != floor(d))
			return res.Error(400, "bad_request", "address (0-65535) is required");
		core.RunTo(t, uint(d));
	}
	apimanualpause = false;
	statusdisplay.SetStopped(false);
	ApiEvent("run", "");
	apistepdeadline = GetTickCount() + timeout;
	res.wait = true;
	res.waitms = 1;
	res.deadline = apistepdeadline + 5000;
}

// ---------------------------------------------------------------------------
//	書き込み (PUT /memory・PUT /registers)。止まっている間だけ
//
void WinUI::ApiMemoryWrite(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	if (!core.IsStopped())
		return res.Error(409, "not_paused", "stop the emulation (POST /pause) before writing");
	int cpu;
	if (!QCpu(req, res, &cpu))
		return;
	const char* sname = req.Query("space");
	if (!sname)
		return res.Error(400, "bad_request", "space is required");
	std::string space = sname;
	unsigned __int64 addr;
	if (!QNum(req, "addr", 0, &addr))
		return res.Error(400, "bad_request", "addr must be a number");

	std::vector<uint8> data;
	const char* ct = req.Header("content-type");
	if (ct && !_strnicmp(ct, "application/octet-stream", 24))
		data.assign(req.body.begin(), req.body.end());
	else
	{
		JsonValue body;
		if (!ParseBody(req, res, &body))
			return;
		const JsonValue* hv = body.Find("hex");
		if (!hv || hv->type != JsonValue::t_string || !FromHex(hv->str, &data))
			return res.Error(400, "bad_request", "give the bytes as {\"hex\": \"...\"} or application/octet-stream");
	}
	if (data.empty() || data.size() > 0x10000)
		return res.Error(400, "out_of_range", "1 to 65536 bytes");

	static const char* const rom[] = { "n88rom", "nrom", "n88e0", "n88e1", "n88e2", "n88e3", "n80rom", "n80srrom", "n80sr1", "subrom", "textvram" };
	for (int i = 0; i < int(sizeof(rom) / sizeof(rom[0])); i++)
		if (space == rom[i])
			return res.Error(400, "read_only_space", "this space cannot be written");

	core.Lock();
	Memory* mem = core.GetMem1();
	Debugger* dbg = core.GetDebugger();
	const char* err = 0;
	int errst = 400;
	const char* errcode = "out_of_range";
	if (space == "cpu" || space == "subram")
	{
		Debugger::CpuTarget t = (cpu || space == "subram") ? Debugger::cpu_sub : Debugger::cpu_main;
		uint lo = space == "subram" ? 0x4000 : 0, hi = space == "subram" ? 0x7fff : 0xffff;
		if (addr < lo || addr + data.size() - 1 > hi)
			err = "the range is out of the space";
		if (!err && t == Debugger::cpu_main)
			for (size_t i = 0; i < data.size(); i++)
				if (mem->GetWrBank(uint(addr + i)) == Memory::mALU)
				{
					err = "the GVRAM window is in ALU mode (a write would be an ALU operation); write gvram0-2 instead";
					errst = 409, errcode = "alu_mode";
					break;
				}
		if (!err)
			for (size_t i = 0; i < data.size(); i++)
				dbg->PokeCpu(t, uint(addr + i), data[i]);		// CPU が書くときと同じ所へ (ブレークポイントには掛からない)
	}
	else
	{
		const WatchBank* wb = BankByApiName(space);
		if (!wb)
			err = "unknown space", errcode = "unknown_space";
		else
		{
			uint lo = wb->lo, hi = wb->hi;
			if ((wb->type == MemoryViewer::gvram0 || wb->type == MemoryViewer::gvram1 || wb->type == MemoryViewer::gvram2) && mem->IsN80Mode())
				lo = 0x8000, hi = 0xbfff;
			if (addr < lo || addr + data.size() - 1 > hi)
				err = "the range is out of the space";
			else
			{
				MemoryViewer mv;
				mv.Init(&core);
				SelectWatchBank(mv, wb->type);
				for (size_t i = 0; i < data.size(); i++)
					mv.GetBus()->Write8(uint(addr + i), data[i]);
			}
		}
	}
	core.Unlock();
	if (err)
		return res.Error(errst, errcode, err);
	JsonWriter w;
	w.BeginObject().Key("cpu").Str(cpu ? "sub" : "main").Key("space").Str(space).Key("addr").UInt(addr)
	 .Key("len").UInt(data.size()).EndObject();
	res.Json(w.Get());
}

void WinUI::ApiRegistersWrite(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	if (!core.IsStopped())
		return res.Error(409, "not_paused", "stop the emulation (POST /pause) before writing");
	int cpu;
	if (!QCpu(req, res, &cpu))
		return;
	JsonValue body;
	if (!ParseBody(req, res, &body))
		return;
	// 先に全部確かめる
	static const char* const w16[] = { "af", "bc", "de", "hl", "af_shadow", "bc_shadow", "de_shadow", "hl_shadow", "ix", "iy", "sp", "pc" };
	static const char* const w8[] = { "i", "r", "im" };
	for (int i = 0; i < 12; i++)
	{
		double d;
		bool has;
		if (!JNum(body, w16[i], &d, &has) || (has && (d < 0 || d > 0xffff || d != floor(d))))
			return res.Error(400, "out_of_range", "16-bit registers must be 0 to 65535");
	}
	for (int i = 0; i < 3; i++)
	{
		double d;
		bool has;
		if (!JNum(body, w8[i], &d, &has) || (has && (d < 0 || d > (i == 2 ? 2 : 255) || d != floor(d))))
			return res.Error(400, "out_of_range", "i and r must be 0 to 255, im 0 to 2");
	}
	core.Lock();
	PC88::Z80* z = cpu ? core.GetCPU2() : core.GetCPU1();
	Z80Reg& r = z->GetRegRef();
	double d;
	bool has;
	if (JNum(body, "af", &d, &has) && has)	z->SetAFSync(uint(d));
	if (JNum(body, "bc", &d, &has) && has)	r.r.w.bc = Z80Reg::wordreg(d);
	if (JNum(body, "de", &d, &has) && has)	r.r.w.de = Z80Reg::wordreg(d);
	if (JNum(body, "hl", &d, &has) && has)	r.r.w.hl = Z80Reg::wordreg(d);
	if (JNum(body, "af_shadow", &d, &has) && has)	r.r_af = Z80Reg::wordreg(d);
	if (JNum(body, "bc_shadow", &d, &has) && has)	r.r_bc = Z80Reg::wordreg(d);
	if (JNum(body, "de_shadow", &d, &has) && has)	r.r_de = Z80Reg::wordreg(d);
	if (JNum(body, "hl_shadow", &d, &has) && has)	r.r_hl = Z80Reg::wordreg(d);
	if (JNum(body, "ix", &d, &has) && has)	r.r.w.ix = Z80Reg::wordreg(d);
	if (JNum(body, "iy", &d, &has) && has)	r.r.w.iy = Z80Reg::wordreg(d);
	if (JNum(body, "sp", &d, &has) && has)	r.r.w.sp = Z80Reg::wordreg(d);
	if (JNum(body, "pc", &d, &has) && has)	z->SetPC(uint(d));
	if (JNum(body, "i", &d, &has) && has)	r.ireg = uint8(d);
	if (JNum(body, "r", &d, &has) && has)
	{
		r.r.w.af = (r.r.w.af & 0x00ffffff) | ((uint(d) & 0x7f) << 24);	// R の下の 7 ビットは AF の最上位に持つ
		r.rreg7 = uint8(uint(d) & 0x80);
	}
	if (JNum(body, "im", &d, &has) && has)	r.intmode = uint8(d);
	if (const JsonValue* v = body.Find("iff1"))
		if (v->type == JsonValue::t_bool) r.iff1 = v->b;
	if (const JsonValue* v = body.Find("iff2"))
		if (v->type == JsonValue::t_bool) r.iff2 = v->b;
	core.Unlock();
	codemon.FollowPC();
	ApiRegisters(call);			// 書いた後のレジスターを返す
}

// ---------------------------------------------------------------------------
//	ラベル (/labels)。名前が ID (大文字・小文字を区別せずに重ならない)
//
static bool FindLabelByName(Debugger* dbg, const std::string& name, int* cpu, uint* addr, int* bank)
{
	for (int i = 0; i < dbg->GetLabelCount(); i++)
	{
		const char* n;
		if (dbg->GetLabelAt(i, cpu, addr, bank, &n) && !lstrcmpi(n, name.c_str()))
			return true;
	}
	return false;
}

static void LabelJson(JsonWriter& w, const char* name, int cpu, uint addr, int bank)
{
	w.BeginObject().Key("name").Str(SjisToUtf8(name)).Key("cpu").Str(cpu ? "sub" : "main")
	 .Key("space").Str(bank == Debugger::label_anybank ? "any" : BankApiName(bank)).Key("address").Int(addr).EndObject();
}

void WinUI::ApiLabels(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	const std::string& p = req.path;
	const std::string& m = req.method;
	Debugger* dbg = core.GetDebugger();

	if (p == "/labels")
	{
		if (m != "GET")
			return res.Error(405, "method_not_allowed", "use GET (PUT/DELETE /labels/{name} to change)");
		JsonWriter w;
		w.BeginObject().Key("labels").BeginArray();
		for (int i = 0; i < dbg->GetLabelCount(); i++)
		{
			int c, b;
			uint a;
			const char* n;
			if (dbg->GetLabelAt(i, &c, &a, &b, &n))
				LabelJson(w, n, c, a, b);
		}
		w.EndArray().EndObject();
		return res.Json(w.Get());
	}
	std::string name = Utf8ToSjis(p.substr(8).c_str());
	if (name.empty())
		return res.Error(404, "not_found", "label name is missing");
	int oc, ob;
	uint oa;
	bool exists = FindLabelByName(dbg, name, &oc, &oa, &ob);
	if (m == "GET")
	{
		if (!exists)
			return res.Error(404, "not_found", "no label with this name");
		JsonWriter w;
		const char* n = dbg->GetLabelExact(oc, oa, ob);
		LabelJson(w, n ? n : name.c_str(), oc, oa, ob);
		return res.Json(w.Get());
	}
	if (m == "DELETE")
	{
		if (!exists)
			return res.Error(404, "not_found", "no label with this name");
		dbg->SetLabel(oc, oa, ob, "");
		res.status = 204;
		res.body.clear();
		return;
	}
	if (m != "PUT")
		return res.Error(405, "method_not_allowed", "use GET, PUT or DELETE");
	JsonValue body;
	if (!ParseBody(req, res, &body))
		return;
	int cpu;
	if (!JCpu(body, res, &cpu))
		return;
	double d;
	bool has;
	if (!JNum(body, "address", &d, &has) || !has || d < 0 || d > 0xffff || d != floor(d))
		return res.Error(400, "bad_request", "address (0-65535) is required");
	uint addr = uint(d);
	int bank = Debugger::label_anybank;
	const JsonValue* sv = body.Find("space");
	if (sv && sv->type == JsonValue::t_string && sv->str != "any")
	{
		if (cpu == 1)
			return res.Error(400, "unsupported_space", "labels of the sub CPU have no bank (use any)");
		const WatchBank* wb = BankByApiName(sv->str);
		if (!wb)
			return res.Error(400, "unsupported_space", "space must be any or a bank name");
		if (!WatchBankFits(wb, addr, 1))
			return res.Error(400, "out_of_range", "the address is out of the space");
		bank = wb->type;
	}
	const char* why = LabelNameError(dbg, name.c_str(), cpu, addr, bank, exists ? oc : -1, oa, ob);
	if (why)
		return res.Error(400, "invalid_label", SjisToUtf8(why).c_str());
	if (exists)
		dbg->SetLabel(oc, oa, ob, "");		// 同じ名前のものは移す
	dbg->SetLabel(cpu, addr, bank, name.c_str());
	JsonWriter w;
	LabelJson(w, name.c_str(), cpu, addr, bank);
	res.Json(w.Get());
}

// ---------------------------------------------------------------------------
//	トレース (/trace)
//
namespace
{
struct TracePeek : public IMemoryAccess
{
	Debugger* dbg;
	Debugger::CpuTarget cpu;
	uint IFCALL Read8(uint addr) { return dbg->PeekCpu(cpu, addr & 0xffff); }
	void IFCALL Write8(uint, uint) {}
};
}

void WinUI::ApiTrace(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	const std::string& m = req.method;
	Debugger* dbg = core.GetDebugger();
	if (m == "POST")
	{
		JsonValue body;
		if (!ParseBody(req, res, &body))
			return;
		double d;
		bool has;
		if (!JNum(body, "capacity", &d, &has) || (has && (d < Debugger::tracecapacity_min || d > Debugger::tracecapacity_max || d != floor(d))))
			return res.Error(400, "out_of_range", "capacity must be 100 to 1000");
		const JsonValue* ev = body.Find("enabled");
		if (ev && ev->type != JsonValue::t_bool)
			return res.Error(400, "bad_request", "enabled must be true or false");
		core.Lock();
		if (has)
			dbg->SetTraceCapacity(int(d));
		if (ev)
			dbg->SetTraceEnabled(ev->b);
		core.Unlock();
	}
	else if (m == "DELETE")
	{
		core.Lock();
		dbg->ClearTrace();
		core.Unlock();
	}
	else if (m != "GET")
		return res.Error(405, "method_not_allowed", "use GET, POST or DELETE");

	unsigned __int64 count;
	if (!QNum(req, "count", 100, &count) || count < 1 || count > 1000)
		return res.Error(400, "out_of_range", "count must be 1 to 1000");
	JsonWriter w;
	core.Lock();
	w.BeginObject().Key("enabled").Bool(dbg->IsTraceEnabled()).Key("capacity").Int(dbg->GetTraceCapacity())
	 .Key("count").Int(dbg->GetTraceCount()).Key("entries").BeginArray();
	if (m == "GET")
	{
		TracePeek acc[2];
		Z80Diag diag[2];
		for (int c = 0; c < 2; c++)
		{
			acc[c].dbg = dbg;
			acc[c].cpu = c ? Debugger::cpu_sub : Debugger::cpu_main;
			diag[c].Init(&acc[c]);
		}
		for (int i = 0; i < dbg->GetTraceCount() && i < int(count); i++)
		{
			Debugger::TraceEntry e;
			if (!dbg->GetTraceEntry(i, &e))
				continue;
			char text[128];
			uint next = diag[e.cpu & 1].Disassemble(e.pc, text);
			int tl = lstrlen(text);
			while (tl > 0 && text[tl - 1] == ' ')
				text[--tl] = 0;
			// ROM の命令は出さない (M88gn。今の割り当てで決める)
			bool rom = false;
			for (int k = 0; k < Max(1, Min(int(next) - int(e.pc), 4)); k++)
				if (ApiIsRom(e.cpu & 1, e.pc + k))
					rom = true;
			const Z80Reg& r = e.reg;
			w.BeginObject().Key("cpu").Str(e.cpu ? "sub" : "main").Key("pc").Int(e.pc).Key("sp").Int(e.sp)
			 .Key("depth").Int(e.depth);
			if (rom)
				w.Key("text").Null().Key("rom").Bool(true);
			else
				w.Key("text").Str(SjisToUtf8(text));
			w.Key("registers").BeginObject()
			 .Key("af").Int(r.r.w.af & 0xffff)		// 記録のときに Z80 の並び (GetAFSync) にしてある
			 .Key("bc").Int(r.r.w.bc & 0xffff).Key("de").Int(r.r.w.de & 0xffff).Key("hl").Int(r.r.w.hl & 0xffff)
			 .Key("ix").Int(r.r.w.ix & 0xffff).Key("iy").Int(r.r.w.iy & 0xffff).Key("sp").Int(r.r.w.sp & 0xffff)
			 .EndObject();
			w.EndObject();
		}
	}
	w.EndArray().EndObject();
	core.Unlock();
	res.Json(w.Get());
}
