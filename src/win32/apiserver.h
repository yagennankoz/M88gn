// ---------------------------------------------------------------------------
//	M88gn: API の HTTP サーバー (127.0.0.1 だけで待ち受ける)
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------
//	待ち受けと接続ごとに別のスレッドで HTTP/1.1 (keep-alive) を読み書きする。要求の処理そのものは
//	本体の窓に WM_M88_API を SendMessage して UI のスレッドで行う (WinUI::ApiDispatch、uiapi.cpp)。
//	すぐに終わらない要求 (指定のフレームまで進めるなど) は、処理が wait を立てて返し、サーバーが
//	少し待ってから同じ要求を phase を進めて送り直す

#pragma once

#include <string>
#include <vector>
#include <map>
#include "critsect.h"

struct ApiRequest
{
	std::string method;							// GET / POST / PATCH / DELETE
	std::string path;							// /v1 を除いたパス (例: /state)
	std::map<std::string, std::string> query;	// ?a=1&b=2 (% は戻してある)
	std::map<std::string, std::string> headers;	// 名前は小文字
	std::string body;

	const char* Query(const char* name) const;	// 無ければ 0
	const char* Header(const char* name) const;	// 名前は小文字で
};

struct ApiResponse
{
	ApiResponse() : status(200), type("application/json"), wait(false), waitms(5), deadline(0), ctx(0) {}

	int status;
	std::string type;							// Content-Type
	std::string body;
	std::vector<std::pair<std::string, std::string> > headers;

	// 処理が終わっていない: waitms 後にもう一度 (phase を進めて) 呼ぶ。deadline (GetTickCount) を過ぎたら
	// サーバーが 500 を返す (0 なら 60 秒)
	bool wait;
	int waitms;
	DWORD deadline;
	void* ctx;									// 処理が次の phase に渡すもの

	void Json(const std::string& json) { type = "application/json"; body = json; }
	void Error(int status, const char* code, const char* message);
	void Header(const char* name, const char* value) { headers.push_back(std::make_pair(name, value)); }
};

// 本体の窓に送るもの (WM_M88_API の lparam)
struct ApiCall
{
	const ApiRequest* req;
	ApiResponse* res;
	int phase;									// 0 から。wait で送り直すたびに 1 増える
};

class ApiServer
{
public:
	struct Status
	{
		bool listening;
		int port;
		std::string error;						// 待ち受けられなかった理由
		unsigned requests;						// 受けた要求の数
		std::string last;						// 最後の要求 (例: "GET /v1/state 200")
		DWORD lasttime;							// その時刻 (GetTickCount)
		int clients;							// 今つながっている数
	};

	ApiServer();
	~ApiServer();

	// 待ち受けを始める (止めてから)。hwnd は要求を送る窓
	bool Start(HWND hwnd, int port, const std::string& token);
	void Stop();
	bool IsRunning() const { return hthread != 0; }
	Status GetStatus();

private:
	static unsigned __stdcall ListenEntry(void* arg);
	static unsigned __stdcall ClientEntry(void* arg);
	void ListenMain();
	void ClientMain(unsigned __int64 sock);
	void Dispatch(const ApiRequest& req, ApiResponse& res);
	bool Send(unsigned __int64 sock, const ApiResponse& res, bool keepalive);
	void Record(const ApiRequest& req, int status);
	void Stream(unsigned __int64 sock, const ApiRequest& req);	// GET /v1/events/stream (SSE)

	HWND hwnd;
	int port;
	std::string token;
	unsigned __int64 listensock;
	HANDLE hthread;
	volatile bool shouldstop;

	CriticalSection cs;
	Status status;
	std::vector<unsigned __int64> clients;		// 止めるときに閉じる
	std::vector<HANDLE> clientthreads;
};
