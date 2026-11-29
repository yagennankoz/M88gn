// ---------------------------------------------------------------------------
//	M88gn - 画面の設定の窓 (Screen → Screen settings...)
// ---------------------------------------------------------------------------
//	左にサンプルの画面 (テキストとグラフィック)、右に設定の項目。
//	項目を変えると、サンプルの画面にすぐ反映する (Direct3D 11 の描画の部品をもう 1 つ作って描く)。
//	OK を押すまで本体の設定は変えない。

#pragma once

#include "types.h"
#include "pc88/config.h"

// 設定から、描画の部品の SetCrtFilter に渡す値を作る (本体の画面とサンプルの画面で共通)
void MakeCrtFilterArgs(const PC8801::Config& cfg, int args[7]);

// 画面の設定の窓。OK なら cfg を書き換えて true
bool ShowScreenSettings(HINSTANCE hinst, HWND owner, PC8801::Config& cfg);
