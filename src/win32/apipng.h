// ---------------------------------------------------------------------------
//	M88gn: API のスクリーンショットの PNG (Windows の WIC)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------

#pragma once

#include <string>

// 24 ビット (B, G, R の順、上の行から、詰めて並べたもの) を PNG にする
bool EncodePng(const unsigned char* bgr, int width, int height, std::string* out);
