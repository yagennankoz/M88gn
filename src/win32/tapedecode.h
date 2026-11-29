// ---------------------------------------------------------------------------
//	M88gn: テープのファイルの中身を読む・作る (BASIC のリスト、マシン語のレコード)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------
//	BASIC の命令の表は、M88 が読み込んでいる ROM (N88-BASIC・N-BASIC) から取り出す
//	(M88gn に命令の表は持たない)。
//
#pragma once

#include "types.h"
#include <string>
#include <vector>

namespace TapeDecode
{

// BASIC の命令の表
struct Table
{
	bool ok;
	std::string stmt[256];		// 0x80 以上の 1 バイトの命令・演算子
	std::string func[128];		// FF xx の命令 (xx & 0x7f)
	int rem, apos, data, els;	// REM・'・DATA・ELSE の値
	Table() : ok(false), rem(-1), apos(-1), data(-1), els(-1) {}
};
// rom (size バイト。ROM の 0000 から) から命令の表を探して読む
bool LoadTable(const uint8* rom, int size, Table& t);

// 表示する行
struct Line
{
	std::string text;
	int color;					// 0: ふつう 1: 誤り (赤) 2: 薄く 3: 見出し
};
enum Kind { kind_empty = 0, kind_basic, kind_machine, kind_data };
// テープの 1 ファイルのデータ (DATA のバイトをつないだもの) を、行にする
Kind Decode(const std::vector<uint8>& d, const Table* basic, std::vector<Line>& out);

// モニターの W と同じ形のマシン語のデータ (3A 番地 チェックサム、255 バイトまでのレコード、3A 00 00)
void MakeMonitor(const uint8* mem, uint start, uint end, std::vector<uint8>& out);
// RAM (64KB) の中の BASIC のプログラム (行のつながりが一番長いもの) を探す。
// start = 最初の行、end = 終わりの 00 00 の次。見つからなければ false
bool FindBasic(const uint8* ram, uint* start, uint* end, int* lines);
// BASIC のファイルのデータ (D3 x10 + 名前 6 バイト (後ろは 00)、プログラム、00 x9)
void MakeBasic(const uint8* ram, uint start, uint end, const char* name, std::vector<uint8>& out);

// ローダー (M88gn): BASIC の「ファンクションキーの文字を打っている途中」の仕組みで、続きのファイルを読ませる
enum { loader_basic = 0, loader_machine, loader_run, loader_exec };
struct LoaderStep
{
	int kind;
	uint addr;				// loader_exec の番地
	bool baud1200;			// loader_basic の速さ (N88: CAS: / CAS2:)
	char name[8];			// loader_basic のファイルの名前 (N-BASIC の CLOAD は名前が要る)
};
struct LoaderTarget
{
	uint start;				// 印の番地 (読み込むファイルの始まり)
	const uint8* work;		// 起動直後の作業域 (印から run(Return) のキーの文字の終わりまで)
	uint worksize;
	uint limit;				// 打たせる文字を置ける所の終わり
};
const LoaderTarget& GetLoaderTarget(int target);	// 0: N-BASIC 1: N88-BASIC
void LoaderKeys(int target, const std::vector<LoaderStep>& steps, std::string& keys);
std::string LoaderPreview(const std::string& keys);
int LoaderMaxKeys(int target);		// 打たせられる文字の数
// ローダーのファイル (N-BASIC は 1 つ、N88-BASIC は 2 つ) を作る
bool MakeLoader(int target, const std::string& keys, std::vector<std::vector<uint8> >& files, bool baud1200 = true);

}
