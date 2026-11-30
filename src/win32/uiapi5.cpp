// ---------------------------------------------------------------------------
//	M88gn: API 段階 3 (イベントの push・メモリの検索・サブシステムの記録・画面の状態・ウォッチ)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------

#include "headers.h"
#include "ui.h"
#include "apiserver.h"
#include "apijson.h"
#include "watchbank.h"
#include "misc.h"
#include "pc88/memview.h"
#include "pc88/screen.h"
#include "pc88/crtc.h"
#include "pc88/pd8257.h"

using namespace PC8801;

static bool Q64(const ApiRequest& req, const char* name, unsigned __int64 def, unsigned __int64* out, bool* present = 0)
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

static bool QCpu5(const ApiRequest& req, ApiResponse& res, int* cpu)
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

static bool Body5(const ApiRequest& req, ApiResponse& res, JsonValue* v)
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

static std::string Hex5(const uint8* p, size_t n)
{
	static const char hx[] = "0123456789abcdef";
	std::string s;
	for (size_t i = 0; i < n; i++)
		s += hx[p[i] >> 4], s += hx[p[i] & 15];
	return s;
}

// MemoryViewer::Type (ウォッチのバンク) と API の space の名前
static const char* WatchSpaceName(int type)
{
	switch (type)
	{
	case MemoryViewer::mainram:	return "ram";
	case MemoryViewer::tvram:	return "tvram";
	case MemoryViewer::n88rom:	return "n88rom";
	case MemoryViewer::nrom:	return "nrom";
	case MemoryViewer::n80rom:	return "n80rom";
	case MemoryViewer::n80srrom:return "n80srrom";
	case MemoryViewer::n80sr1:	return "n80sr1";
	case MemoryViewer::n88e0:	return "n88e0";
	case MemoryViewer::n88e1:	return "n88e1";
	case MemoryViewer::n88e2:	return "n88e2";
	case MemoryViewer::n88e3:	return "n88e3";
	case MemoryViewer::gvram0:	return "gvram0";
	case MemoryViewer::gvram1:	return "gvram1";
	case MemoryViewer::gvram2:	return "gvram2";
	case MemoryViewer::eram0:	return "eram0";
	case MemoryViewer::eram1:	return "eram1";
	case MemoryViewer::eram2:	return "eram2";
	case MemoryViewer::eram3:	return "eram3";
	default:					return "ram";
	}
}

static const WatchBank* WatchBankByApi(const std::string& name)
{
	for (int i = 0; i < nwatchbanks; i++)
		if (name == WatchSpaceName(watchbanks[i].type))
			return &watchbanks[i];
	return 0;
}

// ---------------------------------------------------------------------------
//	イベントの push (GET /events/stream)
//	サーバーが接続をつないだまま、100ms ごとにこれを呼ぶ (path は /events/stream、since は前回の cursor)。
//	新しいイベントを SSE の形 (id・data) で返し、次の cursor を X-Cursor で返す。
//	つないだらイベントの記録をオンにする
//
void WinUI::ApiEventStream(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	apievents = true;
	res.type = "text/event-stream";
	unsigned __int64 since = apieventseq;		// since が無ければ、今から後のものだけ
	if (const char* s = req.Query("since"))
	{
		if (s[0] == 'e')
		{
			char* e;
			unsigned __int64 v = _strtoui64(s + 1, &e, 10);
			if (!*e)
				since = v;
		}
	}
	std::string out;
	if (!apieventlist.empty() && apieventlist.front().seq > since + 1)
		out += "event: dropped\ndata: {}\n\n";		// 持てる数を超えて捨てたものがある
	unsigned __int64 last = since;
	for (size_t i = 0; i < apieventlist.size(); i++)
	{
		if (apieventlist[i].seq <= since)
			continue;
		char id[32], nb[24];
		_ui64toa_s(apieventlist[i].seq, nb, sizeof(nb), 10);
		wsprintf(id, "id: e%s\n", nb);
		out += id;
		out += "data: " + apieventlist[i].json + "\n\n";
		last = apieventlist[i].seq;
	}
	char cur[32], nb[24];
	_ui64toa_s(last, nb, sizeof(nb), 10);
	wsprintf(cur, "e%s", nb);
	res.Header("X-Cursor", cur);
	res.body = out;
}

// ---------------------------------------------------------------------------
//	メモリの検索 (GET /memory/find)
//
void WinUI::ApiMemoryFind(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	if (req.method != "GET")
		return res.Error(405, "method_not_allowed", "use GET");
	int cpu;
	if (!QCpu5(req, res, &cpu))
		return;
	const char* sname = req.Query("space");
	if (!sname)
		return res.Error(400, "bad_request", "space is required");
	std::vector<uint8> pat;
	bool nocase = false;
	if (const char* h = req.Query("hex"))
	{
		std::string hs = h;
		if (hs.empty() || hs.size() % 2)
			return res.Error(400, "bad_request", "hex must be pairs of hex digits");
		for (size_t i = 0; i < hs.size(); i += 2)
		{
			if (!isxdigit((unsigned char) hs[i]) || !isxdigit((unsigned char) hs[i + 1]))
				return res.Error(400, "bad_request", "hex must be pairs of hex digits");
			char b[3] = { hs[i], hs[i + 1], 0 };
			pat.push_back(uint8(strtoul(b, 0, 16)));
		}
	}
	else if (const char* t = req.Query("text"))
	{
		std::string ts = Utf8ToSjis(t);
		pat.assign(ts.begin(), ts.end());
		const char* nc = req.Query("nocase");
		nocase = nc && (!strcmp(nc, "true") || !strcmp(nc, "1"));
	}
	else
		return res.Error(400, "bad_request", "give hex or text");
	if (pat.empty() || pat.size() > 64)
		return res.Error(400, "out_of_range", "the pattern must be 1 to 64 bytes");

	// 範囲 (省略はその space の全部)
	std::vector<uint8> dummy;
	const char* why;
	uint lo, hi;
	if (!ApiReadSpace(cpu, sname, 0, 0, &dummy, &why, &lo, &hi) && !strcmp(why, "unknown space"))
		return res.Error(400, "unknown_space", "unknown space");
	unsigned __int64 from, to, maxn;
	if (!Q64(req, "from", lo, &from) || !Q64(req, "to", hi, &to) || !Q64(req, "max", 256, &maxn))
		return res.Error(400, "bad_request", "from, to and max must be numbers");
	if (from < lo || to > hi || from > to)
		return res.Error(400, "out_of_range", "from-to must be within the space");
	if (maxn < 1 || maxn > 65536)
		return res.Error(400, "out_of_range", "max must be 1 to 65536");
	std::vector<uint8> data;
	std::vector<uint8> rommask;
	if (!ApiReadSpace(cpu, sname, from, to - from + 1, &data, &why, 0, 0, &rommask))
	{
		if (why == apiromwhy)
			return res.Error(403, "rom_protected", why);
		return res.Error(400, "out_of_range", why);
	}

	JsonWriter w;
	w.BeginObject().Key("cpu").Str(cpu ? "sub" : "main").Key("space").Str(sname).Key("hex").Str(Hex5(&pat[0], pat.size()))
	 .Key("matches").BeginArray();
	size_t n = 0;
	bool truncated = false;
	for (size_t i = 0; i + pat.size() <= data.size(); i++)
	{
		size_t k;
		for (k = 0; k < pat.size(); k++)
		{
			if (!rommask.empty() && rommask[i + k])		// ROM の所では探さない
				break;
			uint8 a = data[i + k], b = pat[k];
			if (nocase && a < 0x80 && b < 0x80)
				a = uint8(toupper(a)), b = uint8(toupper(b));
			if (a != b)
				break;
		}
		if (k < pat.size())
			continue;
		if (n >= maxn)
		{
			truncated = true;
			break;
		}
		w.UInt(from + i);
		n++;
	}
	w.EndArray().Key("truncated").Bool(truncated).EndObject();
	res.Json(w.Get());
}

// ---------------------------------------------------------------------------
//	サブシステムとの通信の記録 (/sublog)
//
void WinUI::ApiSubLog(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	const std::string& m = req.method;
	Debugger* dbg = core.GetDebugger();
	if (m == "POST")
	{
		JsonValue body;
		if (!Body5(req, res, &body))
			return;
		const JsonValue* ev = body.Find("enabled");
		const JsonValue* hv = body.Find("handshake");
		if ((ev && ev->type != JsonValue::t_bool) || (hv && hv->type != JsonValue::t_bool))
			return res.Error(400, "bad_request", "enabled and handshake must be true or false");
		core.Lock();
		if (hv)
			dbg->SetSubLogHandshake(hv->b);
		if (ev)
			dbg->SetSubLogEnabled(ev->b);
		core.Unlock();
	}
	else if (m == "DELETE")
	{
		core.Lock();
		dbg->ClearSubLog();
		core.Unlock();
	}
	else if (m != "GET")
		return res.Error(405, "method_not_allowed", "use GET, POST or DELETE");

	unsigned __int64 since = 0;
	bool hassince = false;
	if (const char* s = req.Query("since"))
	{
		char* e;
		if (s[0] != 's' || (since = _strtoui64(s + 1, &e, 10), *e))
			return res.Error(400, "bad_request", "since must be a cursor returned by this API");
		hassince = true;
	}
	JsonWriter w;
	core.Lock();
	unsigned __int64 seq = dbg->GetSubLogSeq();
	int count = dbg->GetSubLogCount();
	unsigned __int64 first = seq - count + 1;		// いちばん古いものの番号
	w.BeginObject().Key("enabled").Bool(dbg->IsSubLogEnabled()).Key("handshake").Bool(dbg->IsSubLogHandshake())
	 .Key("entries").BeginArray();
	unsigned __int64 last = hassince ? since : first - 1;
	bool dropped = hassince && count > 0 && first > since + 1;
	if (m == "GET")
	{
		for (int i = 0; i < count; i++)
		{
			unsigned __int64 n = first + i;
			if (hassince && n <= since)
				continue;
			Debugger::SubLogEntry e;
			if (!dbg->GetSubLogEntry(i, &e))
				continue;
			w.BeginObject().Key("cycle").UInt(e.cycle).Key("from").Str(e.cpu ? "sub" : "main")
			 .Key("port").Int(e.port).Key("value").Int(e.data).Key("pc").Int(e.pc).EndObject();
			last = n;
		}
	}
	else
		last = seq;
	core.Unlock();
	char cur[32], nb[24];
	_ui64toa_s(last, nb, sizeof(nb), 10);
	wsprintf(cur, "s%s", nb);
	w.EndArray().Key("cursor").Str(cur).Key("dropped").Bool(dropped).EndObject();
	res.Json(w.Get());
}

// ---------------------------------------------------------------------------
//	画面の状態 (GET /video)
//
void WinUI::ApiVideo(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	if (req.method != "GET")
		return res.Error(405, "method_not_allowed", "use GET");
	Screen::DebugInfo si;
	uint tw, th, attrs, bytes, mode, lines;
	bool wide;
	uint base;
	core.Lock();
	core.GetScreen()->GetDebugInfo(&si);
	core.GetCRTC()->GetDebugInfo(&tw, &th, &attrs, &bytes, &mode, &lines);
	wide = core.GetCRTC()->IsWideFont();
	base = core.GetDMAC()->GetTextBase();
	core.Unlock();
	if (!bytes)
		bytes = tw + attrs * 2;

	JsonWriter w;
	w.BeginObject();
	w.Key("graphics").BeginObject()
	 .Key("lines").Int(si.line400 ? 400 : 200)
	 .Key("color").Bool(si.color)
	 .Key("width320").Bool(si.line320)
	 .Key("display").Bool(si.displaygraphics)
	 .Key("n80mode").Bool(si.n80mode)
	 .EndObject();
	w.Key("palette").BeginArray();
	for (int i = 0; i < 8; i++)
		w.BeginObject().Key("r").Int(si.pal[i][0]).Key("g").Int(si.pal[i][1]).Key("b").Int(si.pal[i][2]).EndObject();
	w.EndArray();
	w.Key("background").BeginObject().Key("r").Int(si.bg[0]).Key("g").Int(si.bg[1]).Key("b").Int(si.bg[2]).EndObject();
	w.Key("ports").BeginObject().Key("30").Int(si.port30).Key("31").Int(si.port31).Key("32").Int(si.port32)
	 .Key("53").Int(si.port53).EndObject();
	w.Key("text").BeginObject()
	 .Key("cols").Int(wide ? (tw + 1) / 2 : tw)
	 .Key("crtc_cols").Int(tw)
	 .Key("rows").Int(th)
	 .Key("width40").Bool(wide)
	 .Key("lines_per_row").Int(lines)
	 .Key("skip_line").Bool((mode & 8) != 0)
	 .Key("color_attributes").Bool((mode & 2) != 0)
	 .Key("attributes_per_row").Int(attrs)
	 .Key("bytes_per_row").Int(bytes)
	 .Key("base").Int(base)
	 .EndObject();
	w.EndObject();
	res.Json(w.Get());
}

// ---------------------------------------------------------------------------
//	ウォッチ (/watches)。値を眺める一覧 (止まらない)
//
void WinUI::ApiWatchJson(JsonWriter& w, const void* pw)
{
	const Debugger::WatchEntry& we = *(const Debugger::WatchEntry*) pw;
	char id[16];
	wsprintf(id, "w%u", we.id);
	const char* space = we.cpu ? "cpu" : WatchSpaceName(we.bank);
	w.BeginObject().Key("id").Str(id).Key("cpu").Str(we.cpu ? "sub" : "main").Key("space").Str(space)
	 .Key("address").Int(we.addr).Key("size").Int(we.size).Key("label").Str(SjisToUtf8(we.label));
	std::vector<uint8> v;
	const char* why;
	if (ApiReadSpace(we.cpu, space, we.addr, we.size, &v, &why) && v.size() == we.size)
		w.Key("value").Int(we.size == 2 ? (v[0] | (v[1] << 8)) : v[0]);
	else
		w.Key("value").Null();
	w.EndObject();
}

static uint ParseWatchId(const std::string& s)
{
	if (s.size() < 2 || s[0] != 'w')
		return 0;
	char* e;
	unsigned long v = strtoul(s.c_str() + 1, &e, 10);
	return *e ? 0 : uint(v);
}

void WinUI::ApiWatches(ApiCall* call)
{
	const ApiRequest& req = *call->req;
	ApiResponse& res = *call->res;
	const std::string& p = req.path;
	const std::string& m = req.method;
	Debugger* dbg = core.GetDebugger();

	if (p == "/watches")
	{
		if (m == "GET")
		{
			std::vector<Debugger::WatchEntry> list;
			core.Lock();
			for (int i = 0; i < dbg->GetWatchCount(); i++)
			{
				Debugger::WatchEntry we;
				if (dbg->GetWatch(i, &we))
					list.push_back(we);
			}
			core.Unlock();
			JsonWriter w;
			w.BeginObject().Key("watches").BeginArray();
			for (size_t i = 0; i < list.size(); i++)
				ApiWatchJson(w, &list[i]);
			w.EndArray().EndObject();
			return res.Json(w.Get());
		}
		if (m != "POST")
			return res.Error(405, "method_not_allowed", "use GET or POST");
	}

	uint id = 0;
	int idx = -1;
	Debugger::WatchEntry we;
	memset(&we, 0, sizeof(we));
	if (p != "/watches")
	{
		id = ParseWatchId(p.substr(9));
		core.Lock();
		idx = id ? dbg->FindWatchById(id) : -1;
		bool found = idx >= 0 && dbg->GetWatch(idx, &we);
		core.Unlock();
		if (!found)
			return res.Error(404, "not_found", "no watch with this id");
		if (m == "GET")
		{
			JsonWriter w;
			ApiWatchJson(w, &we);
			return res.Json(w.Get());
		}
		if (m == "DELETE")
		{
			core.Lock();
			dbg->DeleteWatch(idx);
			core.Unlock();
			res.status = 204;
			res.body.clear();
			return;
		}
		if (m != "PATCH")
			return res.Error(405, "method_not_allowed", "use GET, PATCH or DELETE");
	}

	// 足す (POST) か変える (PATCH)
	JsonValue body;
	if (!Body5(req, res, &body))
		return;
	if (m == "POST")
	{
		const JsonValue* cv = body.Find("cpu");
		we.cpu = uint8(cv && cv->type == JsonValue::t_string && cv->str == "sub" ? Debugger::cpu_sub : Debugger::cpu_main);
		we.bank = uint8(MemoryViewer::mainram);
		we.size = 1;
	}
	if (const JsonValue* av = body.Find("address"))
	{
		double d;
		if (!av->GetNumber(&d) || d < 0 || d > 0xffff || d != floor(d))
			return res.Error(400, "bad_request", "address must be 0 to 65535");
		we.addr = uint(d);
	}
	else if (m == "POST")
		return res.Error(400, "bad_request", "address is required");
	if (const JsonValue* sv = body.Find("size"))
	{
		double d;
		if (!sv->GetNumber(&d) || (d != 1 && d != 2))
			return res.Error(400, "bad_request", "size must be 1 or 2");
		we.size = uint8(d);
	}
	if (const JsonValue* sv = body.Find("space"))
	{
		if (sv->type != JsonValue::t_string)
			return res.Error(400, "bad_request", "space must be a string");
		if (we.cpu == Debugger::cpu_sub)
		{
			if (sv->str != "cpu")
				return res.Error(400, "unsupported_space", "watches of the sub CPU use space cpu");
		}
		else
		{
			const WatchBank* wb = WatchBankByApi(sv->str);
			if (!wb)
				return res.Error(400, "unsupported_space", "space must be a bank name (ram, n88rom, gvram0 ...)");
			we.bank = uint8(wb->type);
		}
	}
	// 番地がそのバンク (サブ CPU は 0000-7FFF) に入るか
	if (we.cpu == Debugger::cpu_sub)
	{
		if (we.addr + we.size - 1 > watchsub_hi)
			return res.Error(400, "out_of_range", "the address is out of the space");
	}
	else
	{
		const WatchBank* wb = FindWatchBank(we.bank);
		if (!WatchBankFits(wb, we.addr, we.size))
			return res.Error(400, "out_of_range", "the address is out of the space");
	}
	if (const JsonValue* lv = body.Find("label"))
	{
		if (lv->type != JsonValue::t_string && !lv->IsNull())
			return res.Error(400, "bad_request", "label must be a string");
		std::string l = lv->IsNull() ? "" : Utf8ToSjis(lv->str.c_str());
		if (l.size() >= sizeof(we.label))
			return res.Error(400, "bad_request", "label is too long (31 bytes)");
		lstrcpy(we.label, l.c_str());
	}
	core.Lock();
	if (m == "POST")
		idx = dbg->AddWatch(we);
	else
		dbg->SetWatch(idx, we);
	dbg->GetWatch(idx, &we);
	core.Unlock();
	JsonWriter w;
	ApiWatchJson(w, &we);
	if (m == "POST")
		res.status = 201;
	res.Json(w.Get());
}
