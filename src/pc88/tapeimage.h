// ---------------------------------------------------------------------------
//	M88gn: テープの中身をファイル単位で持つ (テープの編集)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------
//	T88 と .cmt を、テープの窓の一覧の 1 行 (= 頭出しできる所から次の頭出しできる所まで) ごとの
//	「ファイル」(Unit) に分けて持ち、消す・複製・並べ替え・名前の変更・取り込みをして、また書き出す。
//	分け方は TapeManager の頭出しの区切り (T88) と、.cmt を読むときの段の区切り (CmtEnds) と同じ。
//	TapeManager は書き出したバイト列を読み直すので、一覧の行とファイルの番号はいつも合う
//
#pragma once

#include "types.h"
#include <vector>
#include <string>

class TapeImage
{
public:
	enum Format { t88 = 0, cmt = 1 };
	enum
	{
		T_END = 0, T_VERSION = 1,
		T_BLANK = 0x100, T_DATA = 0x101, T_SPACE = 0x102, T_MARK = 0x103,
	};
	// ファイルの名前の種類
	enum NameKind { name_none = 0, name_basic, name_monitor };

	struct RawTag
	{
		uint16 id;
		std::vector<uint8> data;		// タグの中身 (T88 のタグの長さの分)
	};
	struct Unit
	{
		std::vector<RawTag> tags;		// T88: 区切りから次の区切りの前まで
		std::vector<uint8> bytes;		// .cmt: バイトの並び
	};

	TapeImage() : format(t88) {}

	// p の n バイトを f の形式として読む
	bool Parse(const uint8* p, size_t n, Format f);
	// 今の形式で書き出す (T88 はタグの位置を先頭から数え直す)
	void Serialize(std::vector<uint8>& out) const;
	// f の形式に直して書き出す (T88 → .cmt は DATA のバイトだけ、.cmt → T88 は間の信号を足す)
	void SerializeAs(Format f, std::vector<uint8>& out) const;

	Format GetFormat() const { return format; }
	int Count() const { return int(units.size()); }

	// 編集。番号は 0 から (一覧の行)
	bool Delete(int i);
	bool Duplicate(int i);
	bool Move(int i, int dir);				// dir: -1 = 上へ、1 = 下へ
	bool MoveTo(int i, int slot);			// i 番目を slot (0～Count、その行の前) へ移す
	// 一覧に出す中身の見当 (TapeManager::CueLabel と同じ書き方。テープの窓の「元のテープ」の一覧で使う)
	void Describe(int i, std::string& label, std::string& detail) const;
	NameKind GetName(int i, char* name) const;	// name は 7 バイト以上。名前の後ろの空白は除く
	bool Rename(int i, const char* name);		// 6 文字まで (足りなければ空白で埋める)
	void Extract(int i, TapeImage& out) const;	// i 番目だけのテープ (同じ形式)
	void Insert(int at, const TapeImage& src, uint16 type = 0x01cc);	// src の全部を at 番目の前に入れる (この形式に直す。.cmt → T88 の速さは type)
	void GetData(int i, std::vector<uint8>& out) const;
	// i 番目の種類 (entry_*)。マシン語なら start に始まりの番地、baud に速さ (T88 の最初の DATA。.cmt は 0)
	enum { entry_none = 0, entry_basic, entry_machine, entry_data };
	int EntryInfo(int i, uint* start, int* baud) const;	// i 番目のデータのバイト (DATA をつないだもの)

	// .cmt の段の終わり (マシン語の 3A 00 00 の後・BASIC のプログラムの後) を探す。
	// buf の start から size の前までを見て、ends に終わりの位置を足す (並びは揃えない)
	static void CmtEnds(const uint8* buf, int start, int size, std::vector<int>& ends);
	// .cmt のバイトを T88 の DATA にする。ヘッダー (BASIC の D3 x10 + 名前・モニターの $$$ + 名前) の後に MARK を入れる
	static void CmtToTags(const uint8* buf, int size, uint16 type, std::vector<RawTag>& out);

	static int NormType(int type);
	static int ByteTicks(int type);		// 1 バイトの長さ (1/4800 秒)
	static const char t88id[24];

private:
	static bool IsCue(const std::vector<RawTag*>& list, size_t k);
	static RawTag Gap(uint16 id, uint32 ticks);
	void ConvertUnit(const Unit& u, Format from, Unit& out, uint16 type = 0x01cc) const;	// from の形式の u を、この形式に
	void Normalize();				// T88: 2 番目からのファイルが区切りで始まるように、無音を足す
	void DataRefs(const Unit& u, std::vector<const uint8*>& refs) const;	// ファイルのデータのバイトを順に

	Format format;
	std::vector<Unit> units;
};

