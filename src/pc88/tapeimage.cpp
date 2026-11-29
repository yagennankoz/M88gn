// ---------------------------------------------------------------------------
//	M88gn: テープの中身をファイル単位で持つ (テープの編集)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------

#include "headers.h"
#include "tapeimage.h"
#include "misc.h"
#include <algorithm>

const char TapeImage::t88id[24] = "PC-8801 Tape Image(T88)";

static uint32 Rd32(const uint8* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32(p[3]) << 24); }
static uint16 Rd16(const uint8* p) { return uint16(p[0] | (p[1] << 8)); }
static void Wr32(uint8* p, uint32 v) { p[0] = uint8(v), p[1] = uint8(v >> 8), p[2] = uint8(v >> 16), p[3] = uint8(v >> 24); }
static void Wr16(uint8* p, uint16 v) { p[0] = uint8(v), p[1] = uint8(v >> 8); }

int TapeImage::NormType(int type)
{
	int mode = type & 0xfc;
	if (!(type & 0xff) || !(type & 0xc0))
		mode = 0xcc;
	return (type & 0x100) | mode;
}

int TapeImage::ByteTicks(int type)
{
	type = NormType(type);
	int bit = type & 0x100 ? 4 : 8;
	int databits = 5 + ((type >> 2) & 3);
	int paritybit = (type >> 4) & 1;
	int stophalf = ((type >> 6) & 3) + 1;
	return (2 * (1 + databits + paritybit) + stophalf) * bit / 2;
}

TapeImage::RawTag TapeImage::Gap(uint16 id, uint32 ticks)
{
	RawTag t;
	t.id = id;
	t.data.resize(8);
	Wr32(&t.data[0], 0);
	Wr32(&t.data[4], ticks);
	return t;
}

// ---------------------------------------------------------------------------
//	区切り (TapeManager::IsCuePoint と同じ): BLANK の続きの始まり、
//	MARK と MARK にはさまれた SPACE の続きの始まり
//
bool TapeImage::IsCue(const std::vector<RawTag*>& list, size_t k)
{
	uint16 id = list[k]->id;
	if (id != T_BLANK && id != T_SPACE)
		return false;
	uint16 prev = k > 0 ? list[k - 1]->id : uint16(T_VERSION);
	if (prev == id)
		return false;
	if (id == T_BLANK)
		return true;
	if (prev != T_MARK)
		return false;
	size_t n = k + 1;
	while (n < list.size() && list[n]->id == T_SPACE)
		n++;
	return n < list.size() && list[n]->id == T_MARK;
}

// ---------------------------------------------------------------------------
//	読む
//
bool TapeImage::Parse(const uint8* p, size_t n, Format f)
{
	units.clear();
	format = f;
	if (f == cmt)
	{
		std::vector<int> ends;
		CmtEnds(p, 0, int(n), ends);
		std::sort(ends.begin(), ends.end());
		ends.erase(std::unique(ends.begin(), ends.end()), ends.end());
		int start = 0;
		for (size_t i = 0; i <= ends.size(); i++)
		{
			int e = i < ends.size() ? ends[i] : int(n);
			if (e <= start || (i < ends.size() && e >= int(n)))
				continue;
			Unit u;
			u.bytes.assign(p + start, p + e);
			units.push_back(u);
			start = e;
		}
		if (units.empty())
			units.push_back(Unit());
		return true;
	}

	if (n < 24 || memcmp(p, t88id, 24))
		return false;
	std::vector<RawTag> all;
	size_t o = 24;
	while (o + 4 <= n)
	{
		uint16 id = Rd16(p + o), len = Rd16(p + o + 2);
		o += 4;
		if (id == T_END)
			break;
		if (o + len > n)
			break;
		if (id != T_VERSION)
		{
			RawTag t;
			t.id = id;
			t.data.assign(p + o, p + o + len);
			all.push_back(t);
		}
		o += len;
	}

	// 頭出しの区切りで分ける。区切りより前 (先頭) は、TapeManager::CuePoints と同じく、
	// DATA があるか最初の区切りの位置が 0 でなければ 1 つのファイル、そうでなければ最初の区切りのファイルの頭に付ける
	std::vector<RawTag*> list;
	for (size_t i = 0; i < all.size(); i++)
		list.push_back(&all[i]);
	std::vector<size_t> cues;
	for (size_t k = 0; k < list.size(); k++)
		if (IsCue(list, k))
			cues.push_back(k);

	Unit head;
	size_t first = cues.empty() ? all.size() : cues[0];
	bool headdata = false;
	for (size_t k = 0; k < first; k++)
	{
		head.tags.push_back(all[k]);
		if (all[k].id == T_DATA)
			headdata = true;
	}
	bool headrow = cues.empty() || headdata || (all[first].data.size() >= 4 && Rd32(&all[first].data[0]) > 0);
	if (headrow)
		units.push_back(head);
	for (size_t c = 0; c < cues.size(); c++)
	{
		Unit u;
		if (c == 0 && !headrow)
			u.tags = head.tags;
		size_t end = c + 1 < cues.size() ? cues[c + 1] : all.size();
		for (size_t k = cues[c]; k < end; k++)
			u.tags.push_back(all[k]);
		units.push_back(u);
	}
	return true;
}

// ---------------------------------------------------------------------------
//	書き出す
//
void TapeImage::Serialize(std::vector<uint8>& out) const
{
	out.clear();
	if (format == cmt)
	{
		for (size_t i = 0; i < units.size(); i++)
			out.insert(out.end(), units[i].bytes.begin(), units[i].bytes.end());
		return;
	}
	out.insert(out.end(), t88id, t88id + 24);
	static const uint8 ver[6] = { 0x01, 0x00, 0x02, 0x00, 0x00, 0x01 };
	out.insert(out.end(), ver, ver + 6);
	uint32 tpos = 0;
	for (size_t i = 0; i < units.size(); i++)
	{
		for (size_t k = 0; k < units[i].tags.size(); k++)
		{
			RawTag t = units[i].tags[k];
			// 位置を先頭から数え直す (BLANK・SPACE・MARK・DATA は先頭 8 バイトが位置と長さ)
			if (t.id >= T_BLANK && t.id <= T_MARK && t.data.size() >= 8)
			{
				uint32 tick = Rd32(&t.data[4]);
				if (t.id == T_DATA && t.data.size() >= 12)
				{
					tick = Rd16(&t.data[8]) * ByteTicks(Rd16(&t.data[10]));
					Wr32(&t.data[4], tick);
				}
				Wr32(&t.data[0], tpos);
				tpos += tick;
			}
			uint8 h[4];
			Wr16(h, t.id);
			Wr16(h + 2, uint16(t.data.size()));
			out.insert(out.end(), h, h + 4);
			out.insert(out.end(), t.data.begin(), t.data.end());
		}
	}
	static const uint8 endtag[4] = { 0, 0, 0, 0 };
	out.insert(out.end(), endtag, endtag + 4);
}

void TapeImage::SerializeAs(Format f, std::vector<uint8>& out) const
{
	if (f == format)
	{
		Serialize(out);
		return;
	}
	TapeImage t;
	t.format = f;
	for (size_t i = 0; i < units.size(); i++)
	{
		Unit u;
		t.ConvertUnit(units[i], format, u);
		t.units.push_back(u);
	}
	t.Normalize();
	t.Serialize(out);
}

// ---------------------------------------------------------------------------
//	形式を直す
//	T88 → .cmt: DATA のバイトをつなぐ (間の信号・速さは捨てる)
//	.cmt → T88: 無音 1 秒・SPACE 1 秒・MARK 2.5 秒・データ (ヘッダーの後に MARK)・MARK 1.3 秒。
//	速さの情報が無いので 1200 ボー (8N2) にする
//
void TapeImage::ConvertUnit(const Unit& u, Format from, Unit& out, uint16 type) const
{
	out.tags.clear();
	out.bytes.clear();
	if (from == format)
	{
		out = u;
		return;
	}
	if (format == cmt)
	{
		for (size_t k = 0; k < u.tags.size(); k++)
		{
			const RawTag& t = u.tags[k];
			if (t.id == T_DATA && t.data.size() >= 12)
			{
				int len = Min(int(Rd16(&t.data[8])), int(t.data.size()) - 12);
				out.bytes.insert(out.bytes.end(), t.data.begin() + 12, t.data.begin() + 12 + len);
			}
		}
		return;
	}
	if (u.bytes.empty())
		return;
	out.tags.push_back(Gap(T_BLANK, 4800));
	out.tags.push_back(Gap(T_SPACE, 4800));
	out.tags.push_back(Gap(T_MARK, 12000));
	CmtToTags(&u.bytes[0], int(u.bytes.size()), type, out.tags);
	out.tags.push_back(Gap(T_MARK, 6240));
}

void TapeImage::CmtToTags(const uint8* buf, int size, uint16 type, std::vector<RawTag>& out)
{
	auto data = [&](int from, int to)
	{
		while (from < to)
		{
			int n = Min(to - from, 0xfff0);
			RawTag t;
			t.id = T_DATA;
			t.data.resize(12 + n);
			Wr32(&t.data[0], 0);
			Wr32(&t.data[4], n * ByteTicks(type));
			Wr16(&t.data[8], uint16(n));
			Wr16(&t.data[10], type);
			memcpy(&t.data[12], buf + from, n);
			out.push_back(t);
			from += n;
		}
	};
	int start = 0, d3run = 0, dollarrun = 0, nameleft = -1;
	bool prevzero = true;
	for (int i = 0; i < size; i++)
	{
		uint8 c = buf[i];
		bool pz = prevzero;
		prevzero = (c == 0);
		if (nameleft > 0)
		{
			if (--nameleft == 0)
			{
				nameleft = -1;
				data(start, i + 1);
				out.push_back(Gap(T_MARK, 1000));
				start = i + 1;
			}
			continue;
		}
		d3run = (c == 0xd3) ? d3run + 1 : 0;
		dollarrun = (c == 0x24 && (dollarrun > 0 || pz)) ? dollarrun + 1 : 0;
		if (d3run == 10 || dollarrun == 3)
		{
			d3run = dollarrun = 0;
			nameleft = 6;
		}
	}
	data(start, size);
}

// ---------------------------------------------------------------------------
//	.cmt の段の終わり (TapeManager::LoadCmt から分けた)
//
void TapeImage::CmtEnds(const uint8* buf, int start, int size, std::vector<int>& ends)
{
	// マシン語 (モニターの形式: 3A 番地 2 バイト チェックサム、3A 長さ データ チェックサムのブロック、3A 00 00 で終わり)
	for (int i = start; i + 4 <= size; )
	{
		if (buf[i] == 0x3a && uint8(buf[i + 1] + buf[i + 2] + buf[i + 3]) == 0)
		{
			int j = i + 4, blocks = 0, end = 0;
			while (j + 1 < size && buf[j] == 0x3a)
			{
				int n = buf[j + 1];
				if (n == 0)
				{
					end = Min(j + 3, size);
					break;
				}
				if (j + n + 3 > size)
					break;
				uint8 s = 0;
				for (int k = j + 1; k < j + n + 3; k++)
					s += buf[k];
				if (s)
					break;
				blocks++;
				j += n + 3;
			}
			if (end && blocks)
			{
				ends.push_back(end);
				i = end;
				continue;
			}
		}
		i++;
	}

	// BASIC のプログラム (D3 x10 + 名前 6 バイトのヘッダーの後) は、行の先頭の「次の行の番地」をたどって終わりを探す
	for (int i = start, run = 0; i < size; i++)
	{
		run = (buf[i] == 0xd3) ? run + 1 : 0;
		if (run < 10 || i + 7 >= size)
			continue;
		run = 0;
		int s = i + 7;
		int link1 = buf[s] | (buf[s + 1] << 8);
		for (int p = s + 4; p < Min(size, s + 256); p++)
		{
			if (buf[p] != 0)
				continue;
			int addr = link1 - (p + 1 - s), off = s, end = 0;
			for (int n = 0; n < 20000; n++)
			{
				if (off + 2 > size)
					break;
				int link = buf[off] | (buf[off + 1] << 8);
				if (link == 0)
				{
					end = off + 2;
					while (end < size && buf[end] == 0)
						end++;
					break;
				}
				int len = link - addr;
				if (len < 5 || len > 300 || off + len > size || buf[off + len - 1] != 0)
					break;
				off += len, addr = link;
			}
			if (end)
			{
				if (end < size)
					ends.push_back(end);
				i = end - 1;
				break;
			}
		}
	}
}

// ---------------------------------------------------------------------------
//	T88: 2 番目からのファイルが区切りで始まっていなければ、頭に無音 0.5 秒を足す
//	(並べ替えや取り込みで、前のファイルとつながって 1 行になってしまわないように)
//
void TapeImage::Normalize()
{
	if (format != t88)
		return;
	for (size_t i = 1; i < units.size(); i++)
	{
		std::vector<RawTag*> list;
		const std::vector<RawTag>& pt = units[i - 1].tags;
		if (!pt.empty())
			list.push_back(const_cast<RawTag*>(&pt.back()));
		size_t k0 = list.size();
		for (size_t k = 0; k < units[i].tags.size(); k++)
			list.push_back(&units[i].tags[k]);
		if (list.size() > k0 && IsCue(list, k0))
			continue;
		units[i].tags.insert(units[i].tags.begin(), Gap(T_BLANK, 2400));
	}
}

// ---------------------------------------------------------------------------
//	編集
//
bool TapeImage::Delete(int i)
{
	if (i < 0 || i >= Count())
		return false;
	units.erase(units.begin() + i);
	Normalize();
	return true;
}

bool TapeImage::Duplicate(int i)
{
	if (i < 0 || i >= Count())
		return false;
	Unit u = units[i];
	units.insert(units.begin() + i + 1, u);
	Normalize();
	return true;
}

bool TapeImage::Move(int i, int dir)
{
	int j = i + (dir < 0 ? -1 : 1);
	if (i < 0 || i >= Count() || j < 0 || j >= Count())
		return false;
	std::swap(units[i], units[j]);
	Normalize();
	return true;
}

void TapeImage::Extract(int i, TapeImage& out) const
{
	out.units.clear();
	out.format = format;
	if (i >= 0 && i < Count())
		out.units.push_back(units[i]);
	// 区切りの前に置かれていたもの (先頭の無音など) はそのまま
}

void TapeImage::Insert(int at, const TapeImage& src, uint16 type)
{
	at = Limit(at, Count(), 0);
	std::vector<Unit> add;
	for (size_t i = 0; i < src.units.size(); i++)
	{
		Unit u;
		ConvertUnit(src.units[i], src.format, u, type);
		if (!u.tags.empty() || !u.bytes.empty())
			add.push_back(u);
	}
	units.insert(units.begin() + at, add.begin(), add.end());
	Normalize();
}

// ---------------------------------------------------------------------------
//	名前 (BASIC の D3 x10 + 名前 6 バイト、モニターの $$$ + 名前 6 バイト)
//
void TapeImage::DataRefs(const Unit& u, std::vector<const uint8*>& refs) const
{
	refs.clear();
	if (format == cmt)
	{
		for (size_t i = 0; i < u.bytes.size(); i++)
			refs.push_back(&u.bytes[i]);
		return;
	}
	for (size_t k = 0; k < u.tags.size(); k++)
	{
		const RawTag& t = u.tags[k];
		if (t.id != T_DATA || t.data.size() < 12)
			continue;
		int len = Min(int(Rd16(&t.data[8])), int(t.data.size()) - 12);
		for (int b = 0; b < len; b++)
			refs.push_back(&t.data[12 + b]);
	}
}

static int FindName(const std::vector<const uint8*>& r, TapeImage::NameKind* kind)
{
	// 頭の 00 を飛ばした後の 256 バイトの中から探す
	size_t i = 0;
	while (i < r.size() && *r[i] == 0)
		i++;
	size_t lim = Min(int(r.size()), int(i) + 256);
	int d3run = 0, dollarrun = 0;
	bool prevzero = true;
	for (; i < lim; i++)
	{
		uint8 c = *r[i];
		bool pz = prevzero;
		prevzero = (c == 0);
		d3run = (c == 0xd3) ? d3run + 1 : 0;
		dollarrun = (c == 0x24 && (dollarrun > 0 || pz || (i > 0 && *r[i - 1] == ' '))) ? dollarrun + 1 : 0;	// 前に空白があることもある (CONSTRUCTION)
		if ((d3run == 10 || dollarrun == 3) && i + 6 < r.size())
		{
			*kind = d3run == 10 ? TapeImage::name_basic : TapeImage::name_monitor;
			return int(i + 1);
		}
	}
	*kind = TapeImage::name_none;
	return -1;
}

TapeImage::NameKind TapeImage::GetName(int i, char* name) const
{
	name[0] = 0;
	if (i < 0 || i >= Count())
		return name_none;
	std::vector<const uint8*> r;
	DataRefs(units[i], r);
	NameKind kind;
	int p = FindName(r, &kind);
	if (p < 0)
		return name_none;
	int m = 0;
	for (int k = 0; k < 6; k++)
		name[m++] = char(*r[p + k]);
	while (m > 0 && (name[m - 1] == ' ' || name[m - 1] == 0))
		m--;
	name[m] = 0;
	return kind;
}

bool TapeImage::Rename(int i, const char* name)
{
	if (i < 0 || i >= Count())
		return false;
	std::vector<const uint8*> r;
	DataRefs(units[i], r);
	NameKind kind;
	int p = FindName(r, &kind);
	if (p < 0)
		return false;
	size_t n = strlen(name);
	for (int k = 0; k < 6; k++)
		*const_cast<uint8*>(r[p + k]) = k < int(n) ? uint8(name[k]) : 0;		// 後ろは 00 (実機の ROM の SAVE と同じ)
	return true;
}

bool TapeImage::MoveTo(int i, int slot)
{
	if (i < 0 || i >= Count() || slot < 0 || slot > Count())
		return false;
	if (slot == i || slot == i + 1)
		return false;					// 動かない
	Unit u = units[i];
	units.erase(units.begin() + i);
	if (slot > i)
		slot--;
	units.insert(units.begin() + slot, u);
	Normalize();
	return true;
}

void TapeImage::Describe(int i, std::string& label, std::string& detail) const
{
	label.clear();
	detail.clear();
	if (i < 0 || i >= Count())
		return;
	const Unit& u = units[i];
	std::vector<const uint8*> r;
	DataRefs(u, r);
	if (r.empty())
		return;
	char buf[64];
	int baud = 0;
	if (format == t88)
	{
		for (size_t k = 0; k < u.tags.size(); k++)
			if (u.tags[k].id == T_DATA && u.tags[k].data.size() >= 12)
			{
				baud = (Rd16(&u.tags[k].data[10]) & 0x100) ? 1200 : 600;
				break;
			}
	}
	if (baud)
		wsprintf(buf, "%d baud, %d bytes", baud, int(r.size()));
	else
		wsprintf(buf, "%d bytes", int(r.size()));
	detail = buf;

	char name[8];
	NameKind kind = GetName(i, name);
	if (kind == name_basic)
	{
		for (int k = 0; name[k]; k++)
		{
			uint8 c = uint8(name[k]);
			if (!((c >= 0x20 && c < 0x7f) || (c >= 0xa1 && c <= 0xdf)))
				name[k] = '.';
		}
		wsprintf(buf, "BASIC \"%s\"", name);
		label = buf;
		return;
	}
	uint start;
	int baud2;
	if (EntryInfo(i, &start, &baud2) == entry_machine)
	{
		if (kind == name_monitor && name[0])
			wsprintf(buf, "MC \"%s\" %.4X", name, start);
		else
			wsprintf(buf, "MC %.4X", start);
		label = buf;
		return;
	}
	if (kind == name_monitor)
	{
		wsprintf(buf, "Monitor file \"%s\"", name);
		label = buf;
		return;
	}
	label = "Data";
}

void TapeImage::GetData(int i, std::vector<uint8>& out) const
{
	out.clear();
	if (i < 0 || i >= Count())
		return;
	std::vector<const uint8*> r;
	DataRefs(units[i], r);
	for (size_t k = 0; k < r.size(); k++)
		out.push_back(*r[k]);
}

int TapeImage::EntryInfo(int i, uint* start, int* baud) const
{
	*start = 0;
	*baud = 0;
	if (i < 0 || i >= Count())
		return entry_none;
	const Unit& u = units[i];
	if (format == t88)
		for (size_t k = 0; k < u.tags.size(); k++)
			if (u.tags[k].id == T_DATA && u.tags[k].data.size() >= 12)
			{
				*baud = (Rd16(&u.tags[k].data[10]) & 0x100) ? 1200 : 600;
				break;
			}
	char name[8];
	NameKind nk = GetName(i, name);
	if (nk == name_basic)
		return entry_basic;
	std::vector<const uint8*> r;
	DataRefs(u, r);
	size_t k = 0;
	while (k < r.size() && *r[k] == 0)
		k++;
	if (nk == name_monitor)
	{
		// N88-BASIC のモニターの形式: $$$ + 名前 6 文字の後にレコード
		while (k < r.size() && *r[k] != '$')
			k++;
		k += 9;
		while (k < r.size() && *r[k] == 0)
			k++;
	}
	if (k >= r.size())
		return entry_none;
	if (k + 4 <= r.size() && *r[k] == 0x3a && uint8(*r[k + 1] + *r[k + 2] + *r[k + 3]) == 0)
	{
		*start = (*r[k + 1] << 8) | *r[k + 2];
		return entry_machine;
	}
	return entry_data;
}
