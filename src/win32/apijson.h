// ---------------------------------------------------------------------------
//	M88gn: API の JSON の読み書き (小さな手書きのもの)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------
//	書く: JsonWriter に順に値を足していく (カンマは自動)。
//	読む: JsonValue::Parse で木にする。数は double で持つ (アドレスなどは 0～65535 なので足りる)。
//	文字列は UTF-8 のまま扱う (M88gn の中の Shift_JIS とは Utf8ToSjis / SjisToUtf8 で変える)

#pragma once

#include <string>
#include <vector>
#include <map>

class JsonWriter
{
public:
	JsonWriter() : needcomma(false) {}

	JsonWriter& BeginObject() { Sep(); out += '{'; needcomma = false; return *this; }
	JsonWriter& EndObject() { out += '}'; needcomma = true; return *this; }
	JsonWriter& BeginArray() { Sep(); out += '['; needcomma = false; return *this; }
	JsonWriter& EndArray() { out += ']'; needcomma = true; return *this; }
	JsonWriter& Key(const char* k);
	JsonWriter& Str(const char* v);			// UTF-8
	JsonWriter& Str(const std::string& v) { return Str(v.c_str()); }
	JsonWriter& Int(__int64 v);
	JsonWriter& UInt(unsigned __int64 v);
	JsonWriter& Bool(bool v) { Sep(); out += v ? "true" : "false"; needcomma = true; return *this; }
	JsonWriter& Null() { Sep(); out += "null"; needcomma = true; return *this; }
	JsonWriter& Raw(const char* json) { Sep(); out += json; needcomma = true; return *this; }	// できあがった JSON をそのまま

	const std::string& Get() const { return out; }

private:
	void Sep() { if (needcomma) out += ','; needcomma = false; }
	std::string out;
	bool needcomma;
};

class JsonValue
{
public:
	enum Type { t_null, t_bool, t_number, t_string, t_array, t_object };

	JsonValue() : type(t_null), b(false), num(0) {}

	// 読む。失敗したら false (err に何文字目か)
	static bool Parse(const char* text, size_t len, JsonValue* out, std::string* err);

	Type type;
	bool b;
	double num;
	std::string str;
	std::vector<JsonValue> arr;
	std::vector<std::pair<std::string, JsonValue> > obj;

	const JsonValue* Find(const char* key) const;	// オブジェクトの欄 (無ければ 0)
	bool IsNull() const { return type == t_null; }
	bool IsObject() const { return type == t_object; }
	// 数を読む。数か、"0x1234"・"1234" の文字列なら true (仕様: アドレスは "0x..." の文字列も受け付ける)
	bool GetNumber(double* v) const;
};

// 文字コードの変換
std::string SjisToUtf8(const char* sjis);
std::string Utf8ToSjis(const char* utf8);

// SHA-256 の 16 進 (小文字。uiapi.cpp)
std::string ApiSha256(const std::string& data);
