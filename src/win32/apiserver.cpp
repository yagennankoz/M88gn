// ---------------------------------------------------------------------------
//	M88gn: API の HTTP サーバー
//	Copyright (C) 2026 M88gn
// ---------------------------------------------------------------------------

#include "headers.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include "apiserver.h"
#include "apijson.h"
#include "messages.h"

#pragma comment(lib, "ws2_32.lib")

static const size_t maxheader = 64 * 1024;			// 頭の部分の大きさの上限
static const size_t maxbody = 20 * 1024 * 1024;		// 本文の上限 (イメージは 16MB まで。それより少し大きく)
static const int idletimeout = 60 * 1000;			// keep-alive で何も来なければ閉じる (ms)

// ---------------------------------------------------------------------------
//	要求・応答
//
const char* ApiRequest::Query(const char* name) const
{
	std::map<std::string, std::string>::const_iterator i = query.find(name);
	return i == query.end() ? 0 : i->second.c_str();
}

const char* ApiRequest::Header(const char* name) const
{
	std::map<std::string, std::string>::const_iterator i = headers.find(name);
	return i == headers.end() ? 0 : i->second.c_str();
}

void ApiResponse::Error(int st, const char* code, const char* message)
{
	status = st;
	wait = false;
	JsonWriter w;
	w.BeginObject().Key("error").BeginObject().Key("code").Str(code).Key("message").Str(message).EndObject().EndObject();
	Json(w.Get());
}

// ---------------------------------------------------------------------------
//	構築・消滅
//
ApiServer::ApiServer() : hwnd(0), port(0), listensock(INVALID_SOCKET), hthread(0), shouldstop(false)
{
	status.listening = false;
	status.port = 0;
	status.requests = 0;
	status.lasttime = 0;
	status.clients = 0;
}

ApiServer::~ApiServer()
{
	Stop();
}

ApiServer::Status ApiServer::GetStatus()
{
	CriticalSection::Lock lock(cs);
	return status;
}

// ---------------------------------------------------------------------------
//	始める・止める
//
bool ApiServer::Start(HWND hw, int p, const std::string& tk)
{
	Stop();
	hwnd = hw;
	port = p;
	token = tk;
	{
		CriticalSection::Lock lock(cs);
		status.listening = false;
		status.port = p;
		status.error.clear();
	}

	WSADATA wsa;
	if (WSAStartup(MAKEWORD(2, 2), &wsa))
	{
		CriticalSection::Lock lock(cs);
		status.error = "WSAStartup failed";
		return false;
	}
	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == INVALID_SOCKET)
	{
		CriticalSection::Lock lock(cs);
		status.error = "socket() failed";
		WSACleanup();
		return false;
	}
	// 同じポートを別のプログラムが使っていたら失敗させる (取り合わない)
	BOOL excl = TRUE;
	setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*) &excl, sizeof(excl));
	sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(u_short(p));
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);		// 127.0.0.1 だけ (仕様 §2.1)
	if (bind(s, (sockaddr*) &addr, sizeof(addr)) || listen(s, 8))
	{
		int e = WSAGetLastError();
		closesocket(s);
		WSACleanup();
		CriticalSection::Lock lock(cs);
		char buf[96];
		wsprintf(buf, e == WSAEADDRINUSE || e == WSAEACCES ? "port %d is in use" : "bind/listen failed (%d)", e == WSAEADDRINUSE || e == WSAEACCES ? p : e);
		status.error = buf;
		return false;
	}
	listensock = s;
	shouldstop = false;
	unsigned id;
	hthread = (HANDLE) _beginthreadex(0, 0, ListenEntry, this, 0, &id);
	if (!hthread)
	{
		closesocket(s);
		listensock = INVALID_SOCKET;
		WSACleanup();
		CriticalSection::Lock lock(cs);
		status.error = "thread creation failed";
		return false;
	}
	CriticalSection::Lock lock(cs);
	status.listening = true;
	return true;
}

void ApiServer::Stop()
{
	if (!hthread)
		return;
	shouldstop = true;
	closesocket(SOCKET(listensock));		// accept を抜けさせる
	listensock = INVALID_SOCKET;
	{
		CriticalSection::Lock lock(cs);
		for (size_t i = 0; i < clients.size(); i++)
			shutdown(SOCKET(clients[i]), SD_BOTH);	// recv を抜けさせる (閉じるのは接続のスレッド)
	}
	// 接続のスレッドは本体の窓へ SendMessage していることがある。UI のスレッドから呼ばれるので、
	// 待つ間もメッセージを処理する
	DWORD limit = GetTickCount() + 3000;
	for (;;)
	{
		std::vector<HANDLE> hs;
		{
			CriticalSection::Lock lock(cs);
			hs = clientthreads;
		}
		hs.push_back(hthread);
		DWORD r = MsgWaitForMultipleObjects(DWORD(hs.size()), &hs[0], TRUE, 100, QS_SENDMESSAGE);
		if (r < WAIT_OBJECT_0 + hs.size())
			break;
		MSG msg;
		PeekMessage(&msg, 0, 0, 0, PM_NOREMOVE);		// 送られてきたメッセージを処理する
		if (GetTickCount() > limit)
			break;
	}
	CloseHandle(hthread);
	hthread = 0;
	{
		CriticalSection::Lock lock(cs);
		for (size_t i = 0; i < clientthreads.size(); i++)
			CloseHandle(clientthreads[i]);
		clientthreads.clear();
		clients.clear();
		status.listening = false;
		status.clients = 0;
	}
	WSACleanup();
}

// ---------------------------------------------------------------------------
//	待ち受け
//
unsigned __stdcall ApiServer::ListenEntry(void* arg)
{
	static_cast<ApiServer*>(arg)->ListenMain();
	return 0;
}

struct ClientArg
{
	ApiServer* server;
	unsigned __int64 sock;
};

void ApiServer::ListenMain()
{
	while (!shouldstop)
	{
		SOCKET c = accept(SOCKET(listensock), 0, 0);
		if (c == INVALID_SOCKET)
		{
			if (shouldstop)
				break;
			Sleep(10);
			continue;
		}
		DWORD to = idletimeout;
		setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char*) &to, sizeof(to));
		BOOL nodelay = TRUE;
		setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char*) &nodelay, sizeof(nodelay));

		CriticalSection::Lock lock(cs);
		// 終わった接続のスレッドを片付ける
		for (size_t i = 0; i < clientthreads.size(); )
		{
			if (WaitForSingleObject(clientthreads[i], 0) == WAIT_OBJECT_0)
			{
				CloseHandle(clientthreads[i]);
				clientthreads.erase(clientthreads.begin() + i);
			}
			else
				i++;
		}
		if (clientthreads.size() >= 16)
		{
			closesocket(c);
			continue;
		}
		ClientArg* a = new ClientArg;
		a->server = this;
		a->sock = c;
		unsigned id;
		HANDLE h = (HANDLE) _beginthreadex(0, 0, ClientEntry, a, 0, &id);
		if (!h)
		{
			delete a;
			closesocket(c);
			continue;
		}
		clientthreads.push_back(h);
		clients.push_back(c);
		status.clients = int(clients.size());
	}
}

unsigned __stdcall ApiServer::ClientEntry(void* arg)
{
	ClientArg* a = static_cast<ClientArg*>(arg);
	ApiServer* s = a->server;
	unsigned __int64 sock = a->sock;
	delete a;
	s->ClientMain(sock);
	{
		CriticalSection::Lock lock(s->cs);
		for (size_t i = 0; i < s->clients.size(); i++)
			if (s->clients[i] == sock)
			{
				s->clients.erase(s->clients.begin() + i);
				break;
			}
		s->status.clients = int(s->clients.size());
	}
	closesocket(SOCKET(sock));			// 閉じるのはここだけ (Stop は shutdown で抜けさせる)
	return 0;
}

// ---------------------------------------------------------------------------
//	1 つの接続: 要求を読んで応答を返す。keep-alive なら繰り返す
//
static std::string UrlDecode(const std::string& s)
{
	std::string o;
	for (size_t i = 0; i < s.size(); i++)
	{
		if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char) s[i + 1]) && isxdigit((unsigned char) s[i + 2]))
		{
			char h[3] = { s[i + 1], s[i + 2], 0 };
			o += char(strtoul(h, 0, 16));
			i += 2;
		}
		else if (s[i] == '+')
			o += ' ';
		else
			o += s[i];
	}
	return o;
}

static bool SendAll(SOCKET s, const char* p, size_t n)
{
	while (n > 0)
	{
		int r = send(s, p, int(n > 0x100000 ? 0x100000 : n), 0);
		if (r <= 0)
			return false;
		p += r, n -= r;
	}
	return true;
}

void ApiServer::ClientMain(unsigned __int64 sock64)
{
	SOCKET sock = SOCKET(sock64);
	std::string buf;		// 読んだがまだ使っていないもの
	while (!shouldstop)
	{
		// 頭の部分 (空の行まで)
		size_t hend;
		while ((hend = buf.find("\r\n\r\n")) == std::string::npos)
		{
			if (buf.size() > maxheader)
				return;
			char tmp[4096];
			int r = recv(sock, tmp, sizeof(tmp), 0);
			if (r <= 0)
				return;
			buf.append(tmp, r);
		}
		std::string head = buf.substr(0, hend);
		buf.erase(0, hend + 4);

		ApiRequest req;
		ApiResponse res;
		bool keepalive = true;

		// 1 行目: メソッド パス HTTP/1.x
		size_t eol = head.find("\r\n");
		std::string line = head.substr(0, eol);
		size_t sp1 = line.find(' '), sp2 = line.rfind(' ');
		if (sp1 == std::string::npos || sp2 == sp1)
		{
			res.Error(400, "bad_request", "malformed request line");
			Send(sock, res, false);
			return;
		}
		req.method = line.substr(0, sp1);
		std::string target = line.substr(sp1 + 1, sp2 - sp1 - 1);
		std::string version = line.substr(sp2 + 1);
		if (version == "HTTP/1.0")
			keepalive = false;

		// 欄 (名前は小文字に)
		size_t pos = eol == std::string::npos ? head.size() : eol + 2;
		while (pos < head.size())
		{
			size_t e = head.find("\r\n", pos);
			if (e == std::string::npos)
				e = head.size();
			std::string h = head.substr(pos, e - pos);
			size_t c = h.find(':');
			if (c != std::string::npos)
			{
				std::string name = h.substr(0, c);
				for (size_t i = 0; i < name.size(); i++)
					name[i] = char(tolower((unsigned char) name[i]));
				size_t v = c + 1;
				while (v < h.size() && (h[v] == ' ' || h[v] == '\t'))
					v++;
				req.headers[name] = h.substr(v);
			}
			pos = e + 2;
		}
		const char* conn = req.Header("connection");
		if (conn && !_stricmp(conn, "close"))
			keepalive = false;
		if (conn && !_stricmp(conn, "keep-alive"))
			keepalive = true;

		// 本文
		const char* te = req.Header("transfer-encoding");
		if (te && _stricmp(te, "identity"))
		{
			res.Error(400, "bad_request", "chunked request body is not supported (send Content-Length)");
			Send(sock, res, false);
			return;
		}
		size_t clen = 0;
		if (const char* cl = req.Header("content-length"))
			clen = size_t(_strtoui64(cl, 0, 10));
		if (clen > maxbody)
		{
			res.Error(413, "image_too_large", "request body is too large");
			Send(sock, res, false);
			return;
		}
		const char* expect = req.Header("expect");
		if (expect && !_stricmp(expect, "100-continue") && buf.size() < clen)
		{
			static const char cont[] = "HTTP/1.1 100 Continue\r\n\r\n";
			SendAll(sock, cont, sizeof(cont) - 1);
		}
		while (buf.size() < clen)
		{
			std::vector<char> tmp(65536);
			int r = recv(sock, &tmp[0], int(tmp.size()), 0);
			if (r <= 0)
				return;
			buf.append(&tmp[0], r);
		}
		req.body = buf.substr(0, clen);
		buf.erase(0, clen);

		// パスとクエリ
		size_t q = target.find('?');
		std::string path = UrlDecode(target.substr(0, q));
		if (q != std::string::npos)
		{
			std::string qs = target.substr(q + 1);
			size_t p = 0;
			while (p <= qs.size())
			{
				size_t amp = qs.find('&', p);
				if (amp == std::string::npos)
					amp = qs.size();
				std::string kv = qs.substr(p, amp - p);
				if (!kv.empty())
				{
					size_t eq = kv.find('=');
					if (eq == std::string::npos)
						req.query[UrlDecode(kv)] = "";
					else
						req.query[UrlDecode(kv.substr(0, eq))] = UrlDecode(kv.substr(eq + 1));
				}
				p = amp + 1;
			}
		}

		if (path.compare(0, 4, "/v1/") && path != "/v1")
			res.Error(404, "not_found", "unknown endpoint (all endpoints are under /v1/)");
		else
		{
			req.path = path.substr(3);
			if (req.path.empty())
				req.path = "/";
			const char* tk = req.Header("x-api-token");
			if (!token.empty() && (!tk || token != tk))
				res.Error(401, "unauthorized", "X-Api-Token is missing or wrong");
			else if (req.path == "/events/stream" && req.method == "GET")
			{
				// SSE: つないだまま流す。終わったら接続を閉じる
				ApiRequest show = req;
				show.path = path;
				Record(show, 200);
				Stream(sock, req);
				return;
			}
			else
				Dispatch(req, res);
		}
		{
			ApiRequest show = req;
			show.path = path;
			Record(show, res.status);
		}
		if (!Send(sock, res, keepalive) || !keepalive)
			return;
	}
}

// 本体の窓に送って処理させる。wait なら少し待って送り直す
void ApiServer::Dispatch(const ApiRequest& req, ApiResponse& res)
{
	ApiCall call;
	call.req = &req;
	call.res = &res;
	DWORD start = GetTickCount();
	for (call.phase = 0; ; call.phase++)
	{
		res.wait = false;
		DWORD_PTR result = 0;
		if (!SendMessageTimeout(hwnd, WM_M88_API, 0, (LPARAM) &call, SMTO_NORMAL, 30000, &result))
		{
			res.Error(503, "busy", "M88gn did not respond (a modal dialog may be open)");
			return;
		}
		if (!res.wait)
			return;
		DWORD limit = res.deadline ? res.deadline : start + 60000;
		if (shouldstop || int(GetTickCount() - limit) > 0)
		{
			res.Error(500, "internal", "operation timed out");
			return;
		}
		Sleep(res.waitms > 0 ? res.waitms : 1);
	}
}

static const char* StatusText(int st)
{
	switch (st)
	{
	case 200: return "OK";
	case 201: return "Created";
	case 202: return "Accepted";
	case 204: return "No Content";
	case 400: return "Bad Request";
	case 401: return "Unauthorized";
	case 404: return "Not Found";
	case 405: return "Method Not Allowed";
	case 409: return "Conflict";
	case 413: return "Payload Too Large";
	case 415: return "Unsupported Media Type";
	case 500: return "Internal Server Error";
	case 503: return "Service Unavailable";
	default:  return "Unknown";
	}
}

bool ApiServer::Send(unsigned __int64 sock, const ApiResponse& res, bool keepalive)
{
	char line[256];
	wsprintf(line, "HTTP/1.1 %d %s\r\n", res.status, StatusText(res.status));
	std::string h = line;
	h += "Content-Type: " + res.type + "\r\n";
	wsprintf(line, "Content-Length: %u\r\n", unsigned(res.body.size()));
	h += line;
	h += keepalive ? "Connection: keep-alive\r\n" : "Connection: close\r\n";
	h += "Cache-Control: no-store\r\n";
	for (size_t i = 0; i < res.headers.size(); i++)
		h += res.headers[i].first + ": " + res.headers[i].second + "\r\n";
	h += "\r\n";
	return SendAll(SOCKET(sock), h.data(), h.size()) && SendAll(SOCKET(sock), res.body.data(), res.body.size());
}

void ApiServer::Record(const ApiRequest& req, int st)
{
	CriticalSection::Lock lock(cs);
	status.requests++;
	char buf[32];
	wsprintf(buf, " %d", st);
	status.last = req.method + " " + req.path + buf;
	status.lasttime = GetTickCount();
}

// ---------------------------------------------------------------------------
//	イベントの push (SSE)。100ms ごとに本体の窓に新しいイベントを聞き、あれば流す。
//	何も送らない間が 15 秒続いたら、空の行 (コメント) を送って切れていないかを確かめる。
//	送れなくなった (クライアントが切った)・止める、で終わる
//
void ApiServer::Stream(unsigned __int64 sock64, const ApiRequest& req)
{
	SOCKET sock = SOCKET(sock64);
	static const char head[] = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n"
							   "Connection: keep-alive\r\nX-Accel-Buffering: no\r\n\r\n";
	if (!SendAll(sock, head, sizeof(head) - 1))
		return;
	// 続きの位置: Last-Event-ID (切れてつなぎ直したとき)、無ければ since、どちらも無ければ今から
	std::string cursor;
	if (const char* le = req.Header("last-event-id"))
		cursor = le;
	else if (const char* sq = req.Query("since"))
		cursor = sq;
	DWORD lastsend = GetTickCount();
	if (!SendAll(sock, "retry: 1000\n\n", 13))
		return;
	while (!shouldstop)
	{
		ApiRequest r;
		r.method = "GET";
		r.path = "/events/stream";
		if (!cursor.empty())
			r.query["since"] = cursor;
		ApiResponse res;
		Dispatch(r, res);
		if (res.status != 200)
			break;
		for (size_t i = 0; i < res.headers.size(); i++)
			if (res.headers[i].first == "X-Cursor")
				cursor = res.headers[i].second;
		if (!res.body.empty())
		{
			if (!SendAll(sock, res.body.data(), res.body.size()))
				break;
			lastsend = GetTickCount();
		}
		else if (GetTickCount() - lastsend > 15000)
		{
			if (!SendAll(sock, ": keepalive\n\n", 13))
				break;
			lastsend = GetTickCount();
		}
		Sleep(100);
	}
}
