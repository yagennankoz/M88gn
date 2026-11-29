// ---------------------------------------------------------------------------
//	M88gn: テープのファイルの中身を読む・作る (BASIC のリスト、マシン語のレコード)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------

#include "headers.h"
#include "tapedecode.h"
#include "misc.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>

namespace TapeDecode
{

// ---------------------------------------------------------------------------
//	命令の表を ROM から読む。
//	表は A～Z の文字ごとの組 (2 文字目からの字、最後の字は bit7 を立てる、その後に値。組の終わりは 00) と、
//	その後の演算子の表 (+ - * / ...)。組の始まりを指す 26 個の番地の表もある
//
bool LoadTable(const uint8* rom, int size, Table& t)
{
	t = Table();
	if (!rom || size < 0x1000)
		return false;
	static const uint8 ops[8] = { 0xab, 0xf3, 0xad, 0xf4, 0xaa, 0xf5, 0xaf, 0xf6 };
	int opsat = -1;
	for (int i = 0; i + 8 <= size; i++)
		if (!memcmp(rom + i, ops, 8))
		{
			opsat = i;
			break;
		}
	if (opsat < 64)
		return false;
	// 後ろから 26 個の 00 (Z～A の組の終わり)
	int ends[26], n = 0;
	for (int p = opsat - 1; p >= 0 && n < 26; p--)
		if (rom[p] == 0)
			ends[n++] = p;
	if (n < 26)
		return false;
	// B・C の組の始まりを指す番地の表を探し、その前の A の始まりを読む
	int b = ends[25] + 1, c = ends[24] + 1;		// ends[25] は A の組の終わり
	int a = -1;
	for (int i = 2; i + 4 <= size; i++)
		if (rom[i] == (b & 0xff) && rom[i + 1] == (b >> 8) && rom[i + 2] == (c & 0xff) && rom[i + 3] == (c >> 8))
		{
			a = rom[i - 2] | (rom[i - 1] << 8);
			break;
		}
	if (a < 0 || a >= ends[25])
		return false;
	int p = a;
	for (int g = 0; g < 26; g++)
	{
		while (p < size && rom[p] != 0)
		{
			std::string w(1, char('A' + g));
			while (p < size && !(rom[p] & 0x80))
				w += char(rom[p++]);
			if (p + 1 >= size)
				return false;
			w += char(rom[p++] & 0x7f);
			int v = rom[p++];
			std::string& dst = v >= 0x80 ? t.stmt[v] : t.func[v & 0x7f];
			if (dst.empty() || dst.find(' ') != std::string::npos)		// GO TO より GOTO
				dst = w;
		}
		p++;
	}
	if (p - 1 != ends[0])
		return false;
	for (p = opsat; p + 1 < size && rom[p] != 0; p += 2)
		t.stmt[rom[p + 1]] = std::string(1, char(rom[p] & 0x7f));
	for (int v = 0x80; v < 0x100; v++)
	{
		if (t.stmt[v] == "REM") t.rem = v;
		if (t.stmt[v] == "'") t.apos = v;
		if (t.stmt[v] == "DATA") t.data = v;
		if (t.stmt[v] == "ELSE") t.els = v;
	}
	t.ok = t.rem >= 0;
	return t.ok;
}

// ---------------------------------------------------------------------------
//	表示の手伝い
//
static void Add(std::vector<Line>& out, int color, const char* fmt, ...)
{
	char buf[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	Line l;
	l.text = buf;
	l.color = color;
	out.push_back(l);
}

static char Printable(uint8 c)
{
	return (c >= 0x20 && c < 0x7f) || (c >= 0xa1 && c <= 0xdf) ? char(c) : '.';
}

static void HexDump(const std::vector<uint8>& d, size_t from, size_t to, uint addr, std::vector<Line>& out, int color = 0)
{
	for (size_t p = from; p < to; p += 16)
	{
		char hex[64], asc[20];
		int h = 0, a = 0;
		for (size_t k = p; k < p + 16; k++)
		{
			if (k < to)
			{
				h += sprintf_s(hex + h, sizeof(hex) - h, "%.2X ", d[k]);
				asc[a++] = Printable(d[k]);
			}
			else
				h += sprintf_s(hex + h, sizeof(hex) - h, "   ");
		}
		asc[a] = 0;
		Add(out, color, "%.4X: %s %s", uint(addr + (p - from)) & 0xffff, hex, asc);
	}
}

// MBF (Microsoft の浮動小数点数)。bytes は仮数の下位から、最後が指数
static double MBF(const uint8* b, int bytes)
{
	int e = b[bytes - 1];
	if (!e)
		return 0;
	double m = 0;
	for (int i = 0; i < bytes - 1; i++)
	{
		uint8 v = b[i];
		if (i == bytes - 2)
			v |= 0x80;
		m = m / 256.0 + v;
	}
	m /= 256.0;
	double r = ldexp(m, e - 128);
	return (b[bytes - 2] & 0x80) ? -r : r;
}

static std::string Num(double v, int digits)
{
	char buf[48];
	sprintf_s(buf, sizeof(buf), "%.*g", digits, v);
	return buf;
}

// ---------------------------------------------------------------------------
//	BASIC の 1 行 (p は行番号の後)。終わりの 00 の次を返す (足りなければ -1)
//
static int BasicLine(const std::vector<uint8>& d, int p, const Table& t, std::string& s)
{
	int n = int(d.size());
	bool str = false, rem = false, data = false;
	while (p < n)
	{
		uint8 c = d[p];
		if (c == 0)
			return p + 1;
		if (str || rem)
		{
			s += Printable(c);
			if (c == '"' && str)
				str = false;
			p++;
			continue;
		}
		if (data)
		{
			if (c == '"')
				str = true;
			else if (c == ':')
				data = false;
			s += Printable(c);
			p++;
			continue;
		}
		if (c == '"')
		{
			str = true;
			s += '"';
			p++;
			continue;
		}
		if (c == ':' && p + 1 < n && d[p + 1] == t.els)
		{
			p++;						// : ELSE は ELSE だけを出す
			continue;
		}
		if (c == ':' && p + 2 < n && d[p + 1] == t.rem && d[p + 2] == t.apos)
		{
			s += "'";					// ' は : REM ' の形で入っている
			rem = true;
			p += 3;
			continue;
		}
		if (c >= 0x80 && c != 0xff)
		{
			s += t.stmt[c].empty() ? "{?}" : t.stmt[c];
			if (c == t.rem || c == t.apos)
				rem = true;
			if (c == t.data)
				data = true;
			p++;
			continue;
		}
		if (c == 0xff)
		{
			if (p + 1 >= n)
				return -1;
			const std::string& f = t.func[d[p + 1] & 0x7f];
			s += f.empty() ? "{?}" : f;
			p += 2;
			continue;
		}
		char buf[32];
		switch (c)
		{
		case 0x0b:		// &O
			if (p + 2 >= n) return -1;
			sprintf_s(buf, sizeof(buf), "&O%o", d[p + 1] | (d[p + 2] << 8));
			s += buf, p += 3;
			continue;
		case 0x0c:		// &H
			if (p + 2 >= n) return -1;
			sprintf_s(buf, sizeof(buf), "&H%X", d[p + 1] | (d[p + 2] << 8));
			s += buf, p += 3;
			continue;
		case 0x0d:		// 行の番地 (実行した後のもの)
		case 0x0e:		// 行番号
			if (p + 2 >= n) return -1;
			sprintf_s(buf, sizeof(buf), "%u", d[p + 1] | (d[p + 2] << 8));
			s += buf, p += 3;
			continue;
		case 0x0f:		// 10～255
			if (p + 1 >= n) return -1;
			sprintf_s(buf, sizeof(buf), "%u", d[p + 1]);
			s += buf, p += 2;
			continue;
		case 0x1c:		// 2 バイトの整数
			if (p + 2 >= n) return -1;
			sprintf_s(buf, sizeof(buf), "%d", int(sint16(d[p + 1] | (d[p + 2] << 8))));
			s += buf, p += 3;
			continue;
		case 0x1d:		// 単精度
			if (p + 4 >= n) return -1;
			s += Num(MBF(&d[p + 1], 4), 7), p += 5;
			continue;
		case 0x1f:		// 倍精度
			if (p + 8 >= n) return -1;
			s += Num(MBF(&d[p + 1], 8), 16) + "#", p += 9;
			continue;
		}
		if (c >= 0x11 && c <= 0x1a)
		{
			s += char('0' + c - 0x11);
			p++;
			continue;
		}
		s += Printable(c);
		p++;
	}
	return -1;
}

// ---------------------------------------------------------------------------
//	テープの 1 ファイルを行にする
//
Kind Decode(const std::vector<uint8>& d, const Table* basic, std::vector<Line>& out)
{
	out.clear();
	size_t n = d.size(), k = 0;
	while (k < n && d[k] == 0)
		k++;
	if (k >= n)
	{
		Add(out, 2, "(no data)");
		return kind_empty;
	}

	// BASIC: D3 x10 + 名前 6 バイト
	bool d3 = n - k >= 16;
	for (size_t i = 0; d3 && i < 10; i++)
		d3 = d[k + i] == 0xd3;
	if (d3)
	{
		char name[8];
		for (int i = 0; i < 6; i++)
			name[i] = d[k + 10 + i] ? Printable(d[k + 10 + i]) : ' ';
		name[6] = 0;
		Add(out, 3, "BASIC program  \"%s\"  (%d bytes)", name, int(n));
		if (!basic || !basic->ok)
		{
			Add(out, 1, "The BASIC ROM is not loaded; the program is shown in hex.");
			HexDump(d, k + 16, n, 0, out);
			return kind_basic;
		}
		int p = int(k + 16), lines = 0;
		while (p + 2 <= int(n))
		{
			int link = d[p] | (d[p + 1] << 8);
			if (link == 0)
			{
				p += 2;
				break;
			}
			if (p + 4 > int(n))
			{
				Add(out, 1, "(the program is cut off)");
				p = int(n);
				break;
			}
			std::string s;
			char buf[16];
			sprintf_s(buf, sizeof(buf), "%u ", d[p + 2] | (d[p + 3] << 8));
			s = buf;
			int q = BasicLine(d, p + 4, *basic, s);
			if (q < 0)
			{
				Add(out, 1, "%s   (the line is cut off)", s.c_str());
				p = int(n);
				break;
			}
			Add(out, 0, "%s", s.c_str());
			lines++;
			p = q;
		}
		size_t rest = p < int(n) ? n - p : 0;
		Add(out, 2, "(%d lines%s)", lines, rest ? "" : "");
		if (rest)
		{
			bool zero = true;
			for (size_t i = p; i < n; i++)
				zero = zero && d[i] == 0;
			if (!zero)
			{
				Add(out, 2, "%d bytes after the end of the program:", int(rest));
				HexDump(d, p, n, 0, out, 2);
			}
		}
		return kind_basic;
	}

	// モニターの $$$ + 名前 (N88-BASIC のモニター)
	if (n - k >= 9 && d[k] == '$' && d[k + 1] == '$' && d[k + 2] == '$')
	{
		char name[8];
		for (int i = 0; i < 6; i++)
			name[i] = d[k + 3 + i] ? Printable(d[k + 3 + i]) : ' ';
		name[6] = 0;
		Add(out, 3, "Monitor file  \"%s\"", name);
		k += 9;
		while (k < n && d[k] == 0)
			k++;
	}

	// マシン語 (モニターの形式)
	if (k + 4 <= n && d[k] == 0x3a)
	{
		std::vector<Line> body;
		uint addr = (d[k + 1] << 8) | d[k + 2];
		bool hok = uint8(d[k + 1] + d[k + 2] + d[k + 3]) == 0;
		Add(body, hok ? 0 : 1, "Start address %.4X  (header checksum %s)", addr, hok ? "OK" : "NG");
		size_t p = k + 4;
		int recs = 0, bad = 0, bytes = 0;
		uint start = addr;
		bool end = false;
		while (p < n)
		{
			if (d[p] != 0x3a)
			{
				Add(body, 1, "No record mark (3A) at offset %d:", int(p));
				HexDump(d, p, n, 0, body, 1);
				bad++;
				p = n;
				break;
			}
			if (p + 1 >= n)
				break;
			int len = d[p + 1];
			if (len == 0)
			{
				Add(body, 2, "End mark (3A 00)");
				p += 3;
				end = true;
				break;
			}
			if (p + len + 3 > n)
			{
				Add(body, 1, "Record %d is cut off:", recs + 1);
				HexDump(d, p, n, addr, body, 1);
				bad++;
				p = n;
				break;
			}
			uint8 sum = 0;
			for (size_t i = p + 1; i < p + len + 3; i++)
				sum += d[i];
			recs++;
			if (sum)
				bad++;
			Add(body, sum ? 1 : 2, "Record %d  %.4X-%.4X  %d bytes  checksum %s", recs, addr & 0xffff, (addr + len - 1) & 0xffff, len, sum ? "NG" : "OK");
			HexDump(d, p + 2, p + 2 + len, addr, body, sum ? 1 : 0);
			addr += len;
			bytes += len;
			p += len + 3;
		}
		if (!end && bad == 0)
		{
			Add(body, 1, "No end mark (3A 00)");
			bad++;
		}
		if (p < n)
		{
			bool zero = true;
			for (size_t i = p; i < n; i++)
				zero = zero && d[i] == 0;
			if (!zero)
			{
				Add(body, 2, "%d bytes after the end mark:", int(n - p));
				HexDump(d, p, n, 0, body, 2);
			}
		}
		Add(out, 3, "Machine code  %.4X-%.4X  %d bytes  %d records  %s", start & 0xffff, (start + Max(bytes, 1) - 1) & 0xffff, bytes, recs,
			bad ? "ERRORS" : "all checksums OK");
		if (bad)
			Add(out, 1, "%d bad record(s) (shown in red)", bad);
		out.insert(out.end(), body.begin(), body.end());
		return kind_machine;
	}

	Add(out, 3, "Data  (%d bytes)", int(n));
	HexDump(d, 0, n, 0, out);
	return kind_data;
}

// ---------------------------------------------------------------------------
//	メモリからテープのファイルを作る
//
void MakeMonitor(const uint8* mem, uint start, uint end, std::vector<uint8>& out)
{
	out.clear();
	uint8 hi = uint8(start >> 8), lo = uint8(start);
	out.push_back(0x3a);
	out.push_back(hi);
	out.push_back(lo);
	out.push_back(uint8(-(hi + lo)));
	uint a = start;
	while (a <= end)
	{
		uint len = Min(255, int(end - a + 1));
		uint8 sum = uint8(len);
		out.push_back(0x3a);
		out.push_back(uint8(len));
		for (uint i = 0; i < len; i++)
		{
			uint8 v = mem[(a + i) & 0xffff];
			out.push_back(v);
			sum += v;
		}
		out.push_back(uint8(-sum));
		a += len;
	}
	out.push_back(0x3a);
	out.push_back(0x00);
	out.push_back(0x00);
}

bool FindBasic(const uint8* ram, uint* start, uint* end, int* lines)
{
	int best = 0;
	for (uint a = 1; a < 0xfff0; a++)
	{
		if (ram[a - 1] != 0)
			continue;				// 行の並びの前は 00
		uint cur = a;
		int n = 0, prev = -1;
		bool ok = false;
		while (n < 20000)
		{
			if (cur + 4 > 0x10000)
				break;
			uint link = ram[cur] | (ram[cur + 1] << 8);
			if (link == 0)
			{
				ok = n > 0;
				break;
			}
			uint line = ram[cur + 2] | (ram[cur + 3] << 8);
			if (link <= cur + 4 || link - cur > 300 || int(line) <= prev || ram[link - 1] != 0)
				break;
			prev = int(line);
			cur = link;
			n++;
		}
		if (ok && n > best)
		{
			best = n;
			*start = a;
			*end = cur + 2;
			*lines = n;
		}
	}
	return best > 0;
}

void MakeBasic(const uint8* ram, uint start, uint end, const char* name, std::vector<uint8>& out)
{
	out.assign(10, 0xd3);
	size_t len = strlen(name);
	for (int i = 0; i < 6; i++)
		out.push_back(i < int(len) ? uint8(name[i]) : 0);
	for (uint a = start; a < end; a++)
		out.push_back(ram[a & 0xffff]);
	for (int i = 0; i < 9; i++)
		out.push_back(0);
}


// ---------------------------------------------------------------------------
//	ローダー (M88gn)
//	BASIC の「ファンクションキーの文字を打っている途中」の印と、作業域のファンクションキーの文字の表を、
//	モニターの形式のファイルで読み込ませる。読み終えると、BASIC (モニター) がキーボードの代わりに
//	並べた文字を読むので、続きのファイルの読み込みと実行がひとりでに進む (DumpListEditor のローダーと同じ仕組み)。
//	起動した直後は、次に打つ文字の番地 (N: EDC0、N88: F003) が run(Return) のキーの文字の直後を指しているので、そこへ文字を置く
//	(起動した後にファンクションキーを使うと番地が動くので、読む前にリセットしてもらう)
//
// 起動直後の作業域 (印から、run(Return) のキーの文字の終わりまで)。印は 01 にして使う
static const uint8 workn[0x58] =		// N-BASIC: EA68～EABF
{
	0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x01, 0x01, 0x85, 0x09, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 'a', 'u', 't', 'o', ' ', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 'g', 'o', ' ', 't', 'o', ' ', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 'l', 'i', 's', 't', ' ', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 'r', 'u', 'n', 0x0d,
};
static const uint8 workn88[0x68] =		// N88-BASIC (V2): E6CE～E735
{
	0x00, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0x00,
	0x15, 0xcb, 0xee, 0x00, 'l', 'o', 'a', 'd', ' ', '"', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 'a', 'u', 't', 'o', ' ', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 'g', 'o', ' ', 't', 'o', ' ', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 'l', 'i', 's', 't', ' ', 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 'r', 'u', 'n', 0x0d,
};

static const LoaderTarget targets[2] =
{
	{ 0xea68, workn, sizeof(workn), 0xeb1c },	// 文字は EAC0～EB1B (F5～F10 の欄を上書きする)
	{ 0xefcd, 0, 0x0c, 0xefd9 + 0x20 },		// N88: キー入力のバッファ (EFD9 から 32 バイトの輪) に 31 字まで (MakeLoader)
};

const LoaderTarget& GetLoaderTarget(int target)
{
	return targets[target ? 1 : 0];
}

// 手順から打たせる文字の並びを作る。読み込んだ直後はモニターにいる
void LoaderKeys(int target, const std::vector<LoaderStep>& steps, std::string& keys)
{
	keys.clear();
	bool mon = true;
	auto basic = [&]()
	{
		if (mon)
			keys += '\x02';				// Ctrl+B: モニターから BASIC へ
		mon = false;
	};
	auto monitor = [&]()
	{
		if (!mon)
			keys += "MON\r";
		mon = true;
	};
	char buf[32];
	for (size_t i = 0; i < steps.size(); i++)
	{
		const LoaderStep& s = steps[i];
		switch (s.kind)
		{
		case loader_basic:
			basic();
			if (target)
				keys += s.baud1200 ? "LOAD\"CAS:\"\r" : "LOAD\"CAS2:\"\r";
			else
			{
				keys += "CLOAD\"";			// N-BASIC は名前が要る (名前無しは Missing operand)
				keys += s.name;
				keys += "\"\r";
			}
			break;
		case loader_machine:
			monitor();
			keys += target ? (s.baud1200 ? "R\r" : "R2:\r") : "L\r";	// N88 のモニターは 600 ボーなら R2:
			break;
		case loader_run:
			basic();
			keys += "RUN\r";
			break;
		case loader_exec:
			monitor();
			sprintf_s(buf, sizeof(buf), "G%.4X\r", s.addr & 0xffff);
			keys += buf;
			break;
		}
	}
}

// 見せるための字 (^B、(Return))
std::string LoaderPreview(const std::string& keys)
{
	std::string s;
	for (size_t i = 0; i < keys.size(); i++)
	{
		if (keys[i] == '\x02')
			s += "^B";
		else if (keys[i] == '\r')
			s += "\x81\xa5 ";			// (Return) の代わりに ▼ (CP932)。改行の印
		else
			s += keys[i];
	}
	return s;
}

int LoaderMaxKeys(int target)
{
	if (target)
		return 0xf378 - 0xf340 - 1;		// N88: F340 から、テキスト VRAM の 1 行目の終わり (F377) まで
	const LoaderTarget& t = GetLoaderTarget(0);
	return int(t.limit - t.start - t.worksize) - 1;
}

static void AddMonitorFile(const char* name, const uint8* mem, uint start, uint end, std::vector<std::vector<uint8> >& files)
{
	// N88-BASIC のモニターの形式: $$$ + 名前 6 文字のヘッダーの後にレコード
	std::vector<uint8> f, body;
	f.push_back('$'), f.push_back('$'), f.push_back('$');
	size_t n = strlen(name);
	for (int i = 0; i < 6; i++)
		f.push_back(i < int(n) ? uint8(name[i]) : ' ');
	MakeMonitor(mem, start, end, body);
	f.insert(f.end(), body.begin(), body.end());
	files.push_back(f);
}

bool MakeLoader(int target, const std::string& keys, std::vector<std::vector<uint8> >& files, bool baud1200)
{
	files.clear();
	if (keys.empty() || int(keys.size()) > LoaderMaxKeys(target))
		return false;
	std::vector<uint8> mem(0x10000, 0);
	if (target)
	{
		// N88-BASIC (DumpListEditor の N88 のローダーと同じ形。2 段):
		// 1 段目 "cmtipl" (EFBD～EFD2): キー入力のバッファの管理の欄 (EFCD: 書いた位置・読んだ位置・0・大きさ - 1・バッファの番地) を
		//   EFBD からの 16 バイトの輪にして、r(Return) gF325(Return) を打たせる (モニターは命令の行を EFD9 で組み立てるので、そこは使わない)。
		//   r で 2 段目を読み、g で実行する
		// 2 段目 "auto" (F325～): キー入力のバッファを初めに戻し (ROM の 35D9)、ファンクションキーの文字を打つ番地 (F003) を
		//   F340 に、打っている途中の印 (E6CE) を FF にして RST 38H でモニターに戻る。F340 からの文字は BASIC・モニターとも読み、
		//   モニターでも Ctrl+B で BASIC に戻れる
		// 文字は輪の終わり (EFCC) に寄せて置く。ローダーが 600 ボーなら 2 段目も r2: で読む
		const char* ipl = baud1200 ? "r\rgF325\r" : "r2:\rgF325\r";
		int il = int(strlen(ipl));
		memcpy(&mem[0xefcd - il], ipl, il);
		uint8 desc[6] = { 0x0f, uint8(0x0f - il), 0x00, 0x0f, 0xbd, 0xef };
		memcpy(&mem[0xefcd], desc, 6);
		AddMonitorFile("cmtipl", &mem[0], 0xefbd, 0xefd2, files);

		static const uint8 code[27] =
		{
			0xf5, 0xe5, 0xd5, 0xc5,				// PUSH AF/HL/DE/BC
			0xcd, 0xd9, 0x35,					// CALL 35D9H (キー入力のバッファを初めに戻す)
			0x32, 0xcd, 0xe6,					// LD (0E6CDH),A
			0x21, 0x40, 0xf3,					// LD HL,0F340H
			0x22, 0x03, 0xf0,					// LD (0F003H),HL (ファンクションキーの文字を打つ番地)
			0x21, 0x00, 0xff,					// LD HL,0FF00H
			0x22, 0xcd, 0xe6,					// LD (0E6CDH),HL (E6CE = FF: 打っている途中)
			0xc1, 0xd1, 0xe1, 0xf1,				// POP BC/DE/HL/AF
			0xff,								// RST 38H
		};
		memcpy(&mem[0xf325], code, sizeof(code));
		memcpy(&mem[0xf340], keys.c_str(), keys.size());
		mem[0xf340 + keys.size()] = 0;
		AddMonitorFile("auto", &mem[0], 0xf325, 0xf340 + uint(keys.size()), files);
		return true;
	}
	const LoaderTarget& t = GetLoaderTarget(target);
	uint keyat = t.start + t.worksize;
	memcpy(&mem[t.start], t.work, t.worksize);
	mem[t.start] = 0x01;						// 打っている途中の印
	memcpy(&mem[keyat], keys.c_str(), keys.size());
	mem[keyat + keys.size()] = 0;
	std::vector<uint8> out;
	MakeMonitor(&mem[0], t.start, keyat + uint(keys.size()), out);
	files.push_back(out);
	return true;
}

}
