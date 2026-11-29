// ---------------------------------------------------------------------------
//	M88gn: API のスクリーンショットの PNG (Windows の WIC)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------
//	このファイルはプリコンパイル済みヘッダーを使わない (WIC のヘッダーは新しい Windows の定義が要るため)

#define STRICT
#define WIN32_LEAN_AND_MEAN
#define WINVER			0x0601
#define _WIN32_WINNT	0x0601

#include <windows.h>
#include <wincodec.h>
#include <string>
#include "apipng.h"

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

bool EncodePng(const unsigned char* bgr, int width, int height, std::string* out)
{
	HRESULT hi = CoInitializeEx(0, COINIT_APARTMENTTHREADED);
	bool uninit = hi == S_OK || hi == S_FALSE;
	bool ok = false;
	IWICImagingFactory* factory = 0;
	IWICBitmapEncoder* enc = 0;
	IWICBitmapFrameEncode* frame = 0;
	IStream* stream = 0;
	do
	{
		if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, 0, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
			break;
		if (FAILED(CreateStreamOnHGlobal(0, TRUE, &stream)))
			break;
		if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, 0, &enc)) || FAILED(enc->Initialize(stream, WICBitmapEncoderNoCache)))
			break;
		if (FAILED(enc->CreateNewFrame(&frame, 0)) || FAILED(frame->Initialize(0)))
			break;
		if (FAILED(frame->SetSize(width, height)))
			break;
		WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
		if (FAILED(frame->SetPixelFormat(&fmt)) || fmt != GUID_WICPixelFormat24bppBGR)
			break;
		if (FAILED(frame->WritePixels(height, width * 3, width * 3 * height, (BYTE*) bgr)))
			break;
		if (FAILED(frame->Commit()) || FAILED(enc->Commit()))
			break;
		HGLOBAL hg;
		if (FAILED(GetHGlobalFromStream(stream, &hg)))
			break;
		STATSTG st;
		if (FAILED(stream->Stat(&st, STATFLAG_NONAME)))
			break;
		const char* p = (const char*) GlobalLock(hg);
		if (!p)
			break;
		out->assign(p, size_t(st.cbSize.QuadPart));
		GlobalUnlock(hg);
		ok = true;
	} while (0);
	if (frame) frame->Release();
	if (enc) enc->Release();
	if (stream) stream->Release();
	if (factory) factory->Release();
	if (uninit)
		CoUninitialize();
	return ok;
}
