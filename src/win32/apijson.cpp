// ---------------------------------------------------------------------------
//	M88gn: API ÇÃ JSON ÇÃì«Ç›èëÇ´
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------

#include "headers.h"
#include "apijson.h"

// ---------------------------------------------------------------------------
//	èëÇ≠
//
JsonWriter& JsonWriter::Key(const char* k)
{
	Str(k);
	out += ':';
	needcomma = false;
	return *this;
}

JsonWriter& JsonWriter::Str(const char* v)
{
	Sep();
	out += '"';
	for (const unsigned char* p = (const unsigned char*) v; *p; p++)
	{
		switch (*p)
		{
		case '"':	out += "\\\""; break;
		case '\\':	out += "\\\\"; break;
		case '\n':	out += "\\n"; break;
		case '\r':	out += "\\r"; break;
		case '\t':	out += "\\t"; break;
		default:
			if (*p < 0x20)
			{
				char buf[8];
				wsprintf(buf, "\\u%.4x", *p);
				out += buf;
			}
			else
				out += char(*p);
			break;
		}
	}
	out += '"';
	needcomma = true;
	return *this;
}

JsonWriter& JsonWriter::Int(__int64 v)
{
	Sep();
	char buf[32];
	_i64toa_s(v, buf, sizeof(buf), 10);
	out += buf;
	needcomma = true;
	return *this;
}

JsonWriter& JsonWriter::UInt(unsigned __int64 v)
{
	Sep();
	char buf[32];
	_ui64toa_s(v, buf, sizeof(buf), 10);
	out += buf;
	needcomma = true;
	return *this;
}

// ---------------------------------------------------------------------------
//	ì«Çﬁ
//
namespace
{

struct Parser
{
	const char* p;
	const char* end;
	const char* start;
	int depth;

	void Skip() { while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++; }

	bool Value(JsonValue* v)
	{
		if (++depth > 64)
			return false;
		Skip();
		if (p >= end)
			return false;
		bool ok;
		switch (*p)
		{
		case '{':	ok = Object(v); break;
		case '[':	ok = Array(v); break;
		case '"':	v->type = JsonValue::t_string; ok = String(&v->str); break;
		case 't':	ok = Word("true"); v->type = JsonValue::t_bool; v->b = true; break;
		case 'f':	ok = Word("false"); v->type = JsonValue::t_bool; v->b = false; break;
		case 'n':	ok = Word("null"); v->type = JsonValue::t_null; break;
		default:	ok = Number(v); break;
		}
		depth--;
		return ok;
	}

	bool Word(const char* w)
	{
		size_t n = strlen(w);
		if (size_t(end - p) < n || memcmp(p, w, n))
			return false;
		p += n;
		return true;
	}

	bool Number(JsonValue* v)
	{
		const char* s = p;
		if (p < end && *p == '-')
			p++;
		while (p < end && ((*p >= '0' && *p <= '9') || *p == '.' || *p == 'e' || *p == 'E' || *p == '+' || *p == '-'))
			p++;
		if (p == s)
			return false;
		std::string t(s, p);
		char* e;
		v->num = strtod(t.c_str(), &e);
		v->type = JsonValue::t_number;
		return *e == 0;
	}

	static void PutUtf8(std::string* out, unsigned c)
	{
		if (c < 0x80)
			*out += char(c);
		else if (c < 0x800)
			*out += char(0xc0 | (c >> 6)), *out += char(0x80 | (c & 0x3f));
		else if (c < 0x10000)
			*out += char(0xe0 | (c >> 12)), *out += char(0x80 | ((c >> 6) & 0x3f)), *out += char(0x80 | (c & 0x3f));
		else
			*out += char(0xf0 | (c >> 18)), *out += char(0x80 | ((c >> 12) & 0x3f)),
			*out += char(0x80 | ((c >> 6) & 0x3f)), *out += char(0x80 | (c & 0x3f));
	}

	bool Hex4(unsigned* c)
	{
		if (end - p < 4)
			return false;
		*c = 0;
		for (int i = 0; i < 4; i++, p++)
		{
			char h = *p;
			*c <<= 4;
			if (h >= '0' && h <= '9') *c |= h - '0';
			else if (h >= 'a' && h <= 'f') *c |= h - 'a' + 10;
			else if (h >= 'A' && h <= 'F') *c |= h - 'A' + 10;
			else return false;
		}
		return true;
	}

	bool String(std::string* out)
	{
		p++;		// "
		while (p < end && *p != '"')
		{
			if ((unsigned char) *p < 0x20)
				return false;
			if (*p != '\\')
			{
				*out += *p++;
				continue;
			}
			p++;
			if (p >= end)
				return false;
			char c = *p++;
			switch (c)
			{
			case '"': case '\\': case '/':	*out += c; break;
			case 'b':	*out += '\b'; break;
			case 'f':	*out += '\f'; break;
			case 'n':	*out += '\n'; break;
			case 'r':	*out += '\r'; break;
			case 't':	*out += '\t'; break;
			case 'u':
				{
					unsigned u;
					if (!Hex4(&u))
						return false;
					if (u >= 0xd800 && u < 0xdc00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u')
					{
						p += 2;
						unsigned lo;
						if (!Hex4(&lo))
							return false;
						u = 0x10000 + ((u - 0xd800) << 10) + (lo - 0xdc00);
					}
					PutUtf8(out, u);
				}
				break;
			default:
				return false;
			}
		}
		if (p >= end)
			return false;
		p++;		// "
		return true;
	}

	bool Array(JsonValue* v)
	{
		v->type = JsonValue::t_array;
		p++;
		Skip();
		if (p < end && *p == ']')
		{
			p++;
			return true;
		}
		for (;;)
		{
			v->arr.push_back(JsonValue());
			if (!Value(&v->arr.back()))
				return false;
			Skip();
			if (p < end && *p == ',')
			{
				p++;
				continue;
			}
			if (p < end && *p == ']')
			{
				p++;
				return true;
			}
			return false;
		}
	}

	bool Object(JsonValue* v)
	{
		v->type = JsonValue::t_object;
		p++;
		Skip();
		if (p < end && *p == '}')
		{
			p++;
			return true;
		}
		for (;;)
		{
			Skip();
			if (p >= end || *p != '"')
				return false;
			std::string key;
			if (!String(&key))
				return false;
			Skip();
			if (p >= end || *p != ':')
				return false;
			p++;
			v->obj.push_back(std::make_pair(key, JsonValue()));
			if (!Value(&v->obj.back().second))
				return false;
			Skip();
			if (p < end && *p == ',')
			{
				p++;
				continue;
			}
			if (p < end && *p == '}')
			{
				p++;
				return true;
			}
			return false;
		}
	}
};

}	// namespace

bool JsonValue::Parse(const char* text, size_t len, JsonValue* out, std::string* err)
{
	Parser ps;
	ps.p = ps.start = text;
	ps.end = text + len;
	ps.depth = 0;
	*out = JsonValue();
	bool ok = ps.Value(out);
	if (ok)
	{
		ps.Skip();
		ok = ps.p == ps.end;
	}
	if (!ok && err)
	{
		char buf[64];
		wsprintf(buf, "JSON syntax error at offset %d", int(ps.p - ps.start));
		*err = buf;
	}
	return ok;
}

const JsonValue* JsonValue::Find(const char* key) const
{
	if (type != t_object)
		return 0;
	for (size_t i = 0; i < obj.size(); i++)
		if (obj[i].first == key)
			return &obj[i].second;
	return 0;
}

bool JsonValue::GetNumber(double* v) const
{
	if (type == t_number)
	{
		*v = num;
		return true;
	}
	if (type == t_string && !str.empty())
	{
		const char* s = str.c_str();
		char* e;
		if ((s[0] == '0') && (s[1] == 'x' || s[1] == 'X'))
			*v = double(strtoul(s + 2, &e, 16));
		else
			*v = strtod(s, &e);
		return *e == 0 && e != s;
	}
	return false;
}

// ---------------------------------------------------------------------------
//	ï∂éöÉRÅ[Éh
//
static std::string Convert(const char* src, UINT from, UINT to)
{
	int wn = MultiByteToWideChar(from, 0, src, -1, 0, 0);
	if (wn <= 0)
		return std::string();
	std::vector<wchar_t> w(wn);
	MultiByteToWideChar(from, 0, src, -1, &w[0], wn);
	int n = WideCharToMultiByte(to, 0, &w[0], -1, 0, 0, 0, 0);
	if (n <= 0)
		return std::string();
	std::vector<char> m(n);
	WideCharToMultiByte(to, 0, &w[0], -1, &m[0], n, 0, 0);
	return std::string(&m[0]);
}

std::string SjisToUtf8(const char* sjis) { return Convert(sjis, 932, CP_UTF8); }
std::string Utf8ToSjis(const char* utf8) { return Convert(utf8, CP_UTF8, 932); }
