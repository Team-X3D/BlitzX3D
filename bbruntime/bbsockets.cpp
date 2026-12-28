#include "std.h"
#include "bbsockets.h"
#include <wininet.h>
#include <WinDNS.h>
#include <initializer_list>
#include <atomic>
#include <climits>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include "../MultiLang/MultiLang.h"
#include "../sdlruntime/sdlutf8.h"

#pragma comment (lib, "Urlmon.lib")
#pragma comment (lib, "Dnsapi.lib")
#pragma comment (lib, "wininet.lib")
static bool socks_ok;
static WSADATA wsadata;
static int recv_timeout;
static int read_timeout;
static int accept_timeout;

static bool socketUnusable(int error) {
	return error == WSAENOTSOCK || error == WSAESHUTDOWN;
}

static bool tcpErrorFatal(int error) {
	return error != WSAEWOULDBLOCK && error != WSAEINTR && error != WSAENOBUFS && error != WSAEINPROGRESS;
}

static void close(SOCKET sock, int e) {
	if (e < 0) {
		int opt = 1;
		setsockopt(sock, SOL_SOCKET, SO_DONTLINGER, (char*)&opt, sizeof(opt));
	}
	closesocket(sock);
}

class UDPStream;
class TCPStream;
class TCPServer;

static std::unordered_set<UDPStream*> udp_set;
static std::unordered_set<TCPStream*> tcp_set;
static std::unordered_set<TCPServer*> server_set;

class UDPStream : public bbStream {
public:
	UDPStream(SOCKET s);
	~UDPStream();

	int read(char* buff, int size);
	int write(const char* buff, int size);
	int avail();
	int eof();

	int recv();
	int send(int ip, int port);
	int getIP();
	int getPort();
	int getMsgIP();
	int getMsgPort();
	int getError();

private:
	SOCKET sock;
	std::vector<char> in_buf, out_buf;
	sockaddr_in addr, in_addr, out_addr;
	int in_get, e, last_error;
};

UDPStream::UDPStream(SOCKET s) :sock(s), in_get(0), e(0), last_error(0) {
	int len = sizeof(addr);
	getsockname(s, (sockaddr*)&addr, &len);
	in_addr = out_addr = addr;
}

UDPStream::~UDPStream() {
	::closesocket(sock);
}

int UDPStream::read(char* buff, int size) {
	int n = (int)in_buf.size() - in_get;
	if (n <= 0 || size <= 0) return 0;
	if (size > n) size = n;
	memcpy(buff, &in_buf[in_get], size);
	in_get += size;
	return size;
}

int UDPStream::write(const char* buff, int size) {
	if (e) return 0;
	out_buf.insert(out_buf.end(), buff, buff + size);
	return size;
}

int UDPStream::avail() {
	return in_buf.size() - in_get;
}

int UDPStream::eof() {
	return in_get < in_buf.size() ? 0 : e ? e : 1;
}

//fill buffer, return sender
int UDPStream::recv() {
	if (e) return 0;
	last_error = 0;
	int dt = recv_timeout > 0 ? recv_timeout : 0;
	fd_set fd = { 1,sock };
	timeval tv = { dt / 1000,(dt % 1000) * 1000 };
	int n = ::select(0, &fd, 0, 0, &tv);
	if (!n) return 0;
	if (n == SOCKET_ERROR) {
		last_error = WSAGetLastError();
		if (socketUnusable(last_error)) e = -1;
		return 0;
	}
	unsigned long sz = 0;
	if (ioctlsocket(sock, FIONREAD, &sz) == SOCKET_ERROR) {
		last_error = WSAGetLastError();
		if (socketUnusable(last_error)) e = -1;
		return 0;
	}
	if (sz > 65535) sz = 65535;
	std::vector<char> message(sz ? sz : 1);
	sockaddr_in sender = {};
	int len = sizeof(sender);
	n = ::recvfrom(sock, message.data(), (int)message.size(), 0, (sockaddr*)&sender, &len);
	if (n == SOCKET_ERROR) {
		last_error = WSAGetLastError();
		if (socketUnusable(last_error)) e = -1;
		return 0;
	}
	message.resize(n);
	in_buf.swap(message);
	in_get = 0;
	in_addr = sender;
	return getMsgIP();
}

//send, empty buffer
int UDPStream::send(int ip, int port) {
	if (e) return 0;
	last_error = 0;
	int sz = out_buf.size();
	out_addr.sin_addr.S_un.S_addr = htonl(ip);
	out_addr.sin_port = port ? htons(port) : addr.sin_port;
	int n = ::sendto(sock, (char*)out_buf.data(), sz, 0, (sockaddr*)&out_addr, sizeof(out_addr));
	if (n != sz) {
		if (n == SOCKET_ERROR) {
			last_error = WSAGetLastError();
			if (socketUnusable(last_error)) e = -1;
		}
		out_buf.clear();
		return -1;
	}
	out_buf.clear();
	return sz;
}

int UDPStream::getIP() {
	return ntohl(addr.sin_addr.S_un.S_addr);
}

int UDPStream::getPort() {
	return ntohs(addr.sin_port);
}

int UDPStream::getMsgIP() {
	return ntohl(in_addr.sin_addr.S_un.S_addr);
}

int UDPStream::getMsgPort() {
	return ntohs(in_addr.sin_port);
}

int UDPStream::getError() {
	return last_error;
}

class TCPStream : public bbStream {
public:
	TCPStream(SOCKET s, TCPServer* t);
	~TCPStream();

	int read(char* buff, int size);
	int write(const char* buff, int size);
	int avail();
	int eof();

	int getIP();
	int getPort();
	int getError();

private:
	SOCKET sock;
	TCPServer* server;
	int e, ip, port, last_error;
};

class TCPServer {
public:
	TCPServer(SOCKET S);
	~TCPServer();

	TCPStream* accept();
	int getError();

	void remove(TCPStream* s);

private:
	int e, last_error;
	SOCKET sock;
	std::set<TCPStream*> accepted_set;
};

TCPStream::TCPStream(SOCKET s, TCPServer* t) :sock(s), server(t), e(0), last_error(0) {
	sockaddr_in addr;
	int len = sizeof(addr);
	if (getpeername(s, (sockaddr*)&addr, &len)) {
		ip = port = 0;
		return;
	}
	ip = ntohl(addr.sin_addr.S_un.S_addr);
	port = ntohs(addr.sin_port);
}

TCPStream::~TCPStream() {
	if (server) server->remove(this);
	close(sock, e);
}

int TCPStream::read(char* buff, int size) {
	if (e) return 0;
	last_error = 0;
	char* b = buff, * l = buff + size;
	int tout;
	if (read_timeout) tout = sdl_runtime->getMilliSecs() + read_timeout;
	while (b < l) {
		int dt = 0;
		if (read_timeout) {
			dt = tout - sdl_runtime->getMilliSecs();
			if (dt < 0) dt = 0;
		}
		fd_set fd = { 1,sock };
		timeval tv = { dt / 1000,(dt % 1000) * 1000 };
		int n = ::select(0, &fd, 0, 0, &tv);
		if (n == 0) { if (read_timeout > 0) last_error = WSAETIMEDOUT; break; }
		if (n == SOCKET_ERROR) {
			last_error = WSAGetLastError();
			if (tcpErrorFatal(last_error)) e = -1;
			break;
		}
		n = ::recv(sock, b, l - b, 0);
		if (n == 0) { e = 1; break; }
		if (n == SOCKET_ERROR) {
			last_error = WSAGetLastError();
			if (tcpErrorFatal(last_error)) e = -1;
			break;
		}
		b += n;
	}
	return b - buff;
}

int TCPStream::write(const char* buff, int size) {
	if (e) return 0;
	last_error = 0;
	int n = ::send(sock, buff, size, 0);
	if (n == SOCKET_ERROR) {
		last_error = WSAGetLastError();
		if (tcpErrorFatal(last_error)) e = -1;
		return 0;
	}
	return n;
}

int TCPStream::avail() {
	if (e) return 0;
	last_error = 0;
	unsigned long t = 0;
	int n = ::ioctlsocket(sock, FIONREAD, &t);
	if (n == SOCKET_ERROR) {
		last_error = WSAGetLastError();
		if (tcpErrorFatal(last_error)) e = -1;
		return 0;
	}
	return (int)t;
}

int TCPStream::eof() {
	if (e) return e;
	last_error = 0;
	fd_set fd = { 1,sock };
	timeval tv = { 0,0 };
	int n = ::select(0, &fd, 0, 0, &tv);
	if (n == SOCKET_ERROR) {
		last_error = WSAGetLastError();
		if (tcpErrorFatal(last_error)) e = -1;
	} else if (n == 1) {
		char byte;
		n = ::recv(sock, &byte, 1, MSG_PEEK);
		if (n == 0) e = 1;
		else if (n == SOCKET_ERROR) {
			last_error = WSAGetLastError();
			if (tcpErrorFatal(last_error)) e = -1;
		}
	}
	return e;
}

int TCPStream::getIP() {
	return ip;
}

int TCPStream::getPort() {
	return port;
}

int TCPStream::getError() {
	return last_error;
}

TCPServer::TCPServer(SOCKET s) :sock(s), e(0), last_error(0) {
}

TCPServer::~TCPServer() {
	while (accepted_set.size()) delete* accepted_set.begin();
	close(sock, e);
}

TCPStream* TCPServer::accept() {
	if (e) return 0;
	last_error = 0;
	fd_set fd = { 1,sock };
	timeval tv = { accept_timeout / 1000,(accept_timeout % 1000) * 1000 };
	int n = ::select(0, &fd, 0, 0, &tv);
	if (n == 0) { if (accept_timeout > 0) last_error = WSAETIMEDOUT; return 0; }
	if (n == SOCKET_ERROR) {
		last_error = WSAGetLastError();
		if (tcpErrorFatal(last_error)) e = -1;
		return 0;
	}
	SOCKET t = ::accept(sock, 0, 0);
	if (t == INVALID_SOCKET) {
		last_error = WSAGetLastError();
		if (tcpErrorFatal(last_error) && last_error != WSAECONNRESET) e = -1;
		return 0;
	}
	TCPStream* s = new TCPStream(t, this);
	accepted_set.insert(s);
	return s;
}

void TCPServer::remove(TCPStream* s) {
	accepted_set.erase(s);
}

int TCPServer::getError() {
	return last_error;
}

static inline void debugUDPStream(UDPStream* p, const char* function) {
	if (!udp_set.count(p)) {
		ErrorLog(function, MultiLang::udp_stream_not_exist);
	}
}

static inline void debugTCPStream(TCPStream* p, const char* function) {
	if (!tcp_set.count(p)) {
		ErrorLog(function, MultiLang::tcp_stream_not_exist);
	}
}

static inline void debugTCPServer(TCPServer* p, const char* function) {
	if (!server_set.count(p)) {
		ErrorLog(function, MultiLang::tcp_server_not_exist);
	}
}

static std::vector<int> host_ips;

int bbCountHostIPs(BBStr* host) {
	host_ips.clear();
	HOSTENT* h = gethostbyname(host->c_str());
	delete host; if (!h) return 0;
	char** p = h->h_addr_list;
	while (char* t = *p++) host_ips.push_back(ntohl(*(int*)t));
	return host_ips.size();
}

int bbHostIP(int index) {
	if (index<1 || index>(int)host_ips.size()) {
		ErrorLog("HostIP", MultiLang::host_out_of_range);
	}
	return host_ips[index - 1];
}

UDPStream* bbCreateUDPStream(BBStr* ip, int port) {
	if (!socks_ok) return 0;
	SOCKET s = ::socket(AF_INET, SOCK_DGRAM, 0);
	if (s != INVALID_SOCKET) {
		sockaddr_in addr = {AF_INET, htons(port)};
		addr.sin_addr.s_addr = ::inet_addr(ip->c_str()); delete ip;

		if (!::bind(s, (sockaddr*)&addr, sizeof(addr))) {
			UDPStream* p = new UDPStream(s);
			udp_set.insert(p);
			return p;
		}
		::closesocket(s);
	}
	return 0;
}

void bbCloseUDPStream(UDPStream* p) {
	debugUDPStream(p, "CloseUDPStream");
	udp_set.erase(p);
	delete p;
}

int bbRecvUDPMsg(UDPStream* p) {
	debugUDPStream(p, "RecvUDPMsg");
	return p->recv();
}

void bbSendUDPMsg(UDPStream* p, int ip, int port) {
	debugUDPStream(p, "SendUDPMsg");
	p->send(ip, port);
}

int bbUDPStreamIP(UDPStream* p) {
	debugUDPStream(p, "UDPStreamIP");
	return p->getIP();
}

int bbUDPStreamPort(UDPStream* p) {
	debugUDPStream(p, "UDPStreamPort");
	return p->getPort();
}

int bbUDPMsgIP(UDPStream* p) {
	debugUDPStream(p, "UDPMsgIP");
	return p->getMsgIP();
}

int bbUDPMsgPort(UDPStream* p) {
	debugUDPStream(p, "UDPMsgPort");
	return p->getMsgPort();
}

int bbUDPStreamError(UDPStream* p) {
	debugUDPStream(p, "UDPStreamError");
	return p->getError();
}

void bbUDPTimeouts(int rt) {
	recv_timeout = rt;
}

BBStr* bbDottedIP(int ip) {
	unsigned u = (unsigned)ip;
	return new BBStr(std::to_string((u >> 24) & 255) + "." + std::to_string((u >> 16) & 255) + "." +
		std::to_string((u >> 8) & 255) + "." + std::to_string(u & 255));
}

static int findHostIP(const std::string& t) {
	int ip = inet_addr(t.c_str());
	if (ip != INADDR_NONE) return ip;
	HOSTENT* h = gethostbyname(t.c_str());
	if (!h) return -1;
	char* p;
	for (char** list = h->h_addr_list; p = *list; ++list) {
		return *(int*)p;
	}
	return 0;
}

TCPStream* bbOpenTCPStream(BBStr* server, int port, int local_port) {
	if (!socks_ok) {
		delete server;
		return 0;
	}
	int ip = findHostIP(*server); delete server;
	if (ip == -1) return 0;
	SOCKET s = ::socket(AF_INET, SOCK_STREAM, 0);
	if (s != INVALID_SOCKET) {
		if (local_port) {
			sockaddr_in addr = { AF_INET,htons(local_port) };
			if (::bind(s, (sockaddr*)&addr, sizeof(addr))) {
				::closesocket(s);
				return 0;
			}
		}
		sockaddr_in addr = { AF_INET,htons(port) };
		addr.sin_addr.S_un.S_addr = ip;
		if (!::connect(s, (sockaddr*)&addr, sizeof(addr))) {
			TCPStream* p = new TCPStream(s, 0);
			tcp_set.insert(p);
			return p;
		}
		::closesocket(s);
	}
	return 0;
}

void bbCloseTCPStream(TCPStream* p) {
	debugTCPStream(p, "CloseTCPStream");
	tcp_set.erase(p);
	delete p;
}

TCPServer* bbCreateTCPServer(int port) {
	if (!socks_ok) return 0;
	SOCKET s = ::socket(AF_INET, SOCK_STREAM, 0);
	if (s != INVALID_SOCKET) {
		sockaddr_in addr = { AF_INET,htons(port) };
		if (!::bind(s, (sockaddr*)&addr, sizeof(addr))) {
			if (!::listen(s, SOMAXCONN)) {
				TCPServer* p = new TCPServer(s);
				server_set.insert(p);
				return p;
			}
		}
		::closesocket(s);
	}
	return 0;
}

void  bbCloseTCPServer(TCPServer* p) {
	debugTCPServer(p, "CloseTCPServer");
	server_set.erase(p);
	delete p;
}

TCPStream* bbAcceptTCPStream(TCPServer* server) {
	debugTCPServer(server, "AcceptTCPStream");
	if (!sdl_runtime->idle()) RTEX(0);
	if (TCPStream* tcp = server->accept()) {
		tcp_set.insert(tcp);
		return tcp;
	}
	return 0;
}

int bbTCPServerError(TCPServer* server) {
	debugTCPServer(server, "TCPServerError");
	return server->getError();
}

int bbTCPStreamIP(TCPStream* p) {
	debugTCPStream(p, "TCPStreamIP");
	return p->getIP();
}

int bbTCPStreamPort(TCPStream* p) {
	debugTCPStream(p, "TCPStreamPort");
	return p->getPort();
}

int bbTCPStreamError(TCPStream* p) {
	debugTCPStream(p, "TCPStreamError");
	return p->getError();
}

void bbTCPTimeouts(int rt, int at) {
	read_timeout = rt;
	accept_timeout = at;
}

BBStr* bbParseDomainTXT(BBStr* txt, BBStr* name) {
	std::string s1 = txt->c_str();
	std::string s2 = name->c_str();
	std::string result = "";
	int n, a;
	if ((n = s1.find(s2 + "=")) != std::string::npos)
		result = s1.substr(n);
	if ((a = result.find(';')) != std::string::npos)
		result = result.substr(s2.length() + 1, a - s2.length() - 1);
	delete txt; delete name;
	return new BBStr(result);
}

BBStr* bbGetDomainTXT(BBStr* domain) {
	PDNS_RECORD pResult = NULL;
	DNS_STATUS status = DnsQuery_A(domain->c_str(), DNS_TYPE_TEXT, DNS_QUERY_BYPASS_CACHE, NULL, &pResult, NULL);
	delete domain;
	if (status || !pResult || !pResult->Data.TXT.pStringArray || !pResult->Data.TXT.pStringArray[0]) {
		if (pResult) DnsRecordListFree(pResult, DnsFreeRecordListDeep);
		return new BBStr("");
	}
	std::string record = pResult->Data.TXT.pStringArray[0];
	DnsRecordListFree(pResult, DnsFreeRecordListDeep);
	return new BBStr(record);
}

bool sockets_create() {
	socks_ok = WSAStartup(0x0101, &wsadata) == 0;
	recv_timeout = 0;
	read_timeout = 10000;
	accept_timeout = 0;
	return true;
}

static void downloads_shutdown();

bool sockets_destroy() {
	downloads_shutdown();
	while (udp_set.size()) bbCloseUDPStream(*udp_set.begin());
	while (tcp_set.size()) bbCloseTCPStream(*tcp_set.begin());
	while (server_set.size()) bbCloseTCPServer(*server_set.begin());
	if (socks_ok) WSACleanup();
	return true;
}

struct Download {
	std::atomic<int> status{ 1 }, progress{ -1 };
	std::atomic<DWORD> error{ 0 };
	std::atomic<uint64_t> received{ 0 }, total{ 0 };
	std::atomic<bool> cancel{ false };
	std::thread worker;

	~Download() {
		if (worker.joinable()) worker.join();
	}
};

static std::mutex downloadMutex;
static std::unordered_map<uint32_t, std::shared_ptr<Download>> downloads;
static std::atomic<uint32_t> nextHandle{ 1 };

static std::shared_ptr<Download> GetDownload(int handle) {
	std::lock_guard<std::mutex> lock(downloadMutex);
	auto it = downloads.find((uint32_t)(handle));
	return it == downloads.end() ? nullptr : it->second;
}

static void DownloadWorker(std::shared_ptr<Download> d, std::string url, std::string file) {
	HINTERNET session = nullptr, request = nullptr;
	FILE* stream = nullptr;
	DWORD error = 0;
	bool success = false;
	std::string temp = file + ".part." + std::to_string((uint32_t)(d.get()));

	do {
		if (d->cancel) break;

		session = InternetOpenA("RookIE/1.0", INTERNET_OPEN_TYPE_PRECONFIG, nullptr, nullptr, 0);
		if (!session) { error = GetLastError(); break; }

		DWORD timeout = 10000;
		for (DWORD option : { DWORD(INTERNET_OPTION_CONNECT_TIMEOUT), DWORD(INTERNET_OPTION_RECEIVE_TIMEOUT), DWORD(INTERNET_OPTION_SEND_TIMEOUT) }) {
			InternetSetOptionA(session, option, &timeout, sizeof(timeout));
		}
		if (d->cancel) break;

		request = InternetOpenUrlA(session, url.c_str(), nullptr, 0, INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_UI, 0);
		if (!request) { error = GetLastError(); break; }

		DWORD code = 0, size = sizeof(code);
		if (HttpQueryInfoA(request, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &code, &size, nullptr)) {
			if (code < 200 || code >= 300) { error = 100000 + code; break; }
		}

		char length[64] = {};
		size = sizeof(length) - 1;

		if (HttpQueryInfoA(request, HTTP_QUERY_CONTENT_LENGTH, length, &size, nullptr)) {
			length[size] = 0;
			char* end;
			uint64_t value = std::strtoull(length, &end, 10);
			if (end != length && !*end && value) d->total = value;
		}

		if (d->cancel) break;

		stream = fopen(temp.c_str(), "wb");
		if (!stream) { error = ERROR_ACCESS_DENIED; break; }

		BYTE buffer[8192];
		DWORD bytes = 0;
		uint64_t received = 0, total = d->total;
		bool valid = true;

		while (!d->cancel) {
			if (!InternetReadFile(request, buffer, sizeof(buffer), &bytes)) { error = GetLastError(); valid = false; break; }
			if (!bytes) break;
			if (fwrite(buffer, 1, bytes, stream) != bytes) { error = ERROR_WRITE_FAULT; valid = false; break; }

			d->received = received += bytes;
			if (total) d->progress = received >= total ? 100 : static_cast<int>((static_cast<long double>(received) * 100) / total);
		}

		if (fclose(stream)) { error = ERROR_WRITE_FAULT; valid = false; }
		stream = nullptr;

		if (!valid || d->cancel) break;
		if (total && received != total) { error = ERROR_HANDLE_EOF; break; }
		if (!MoveFileExA(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) { error = GetLastError(); break; }

		success = true;
	} while (false);

	if (stream) fclose(stream);
	if (request) InternetCloseHandle(request);
	if (session) InternetCloseHandle(session);
	if (!success) DeleteFileA(temp.c_str());
	if (success) d->progress = 100;

	d->error = error;
	d->status = success ? 2 : (d->cancel.load() ? -2 : -1);
}

int bbDownloadFileAsync(BBStr* url, BBStr* file) {
	if (!url || !file) { delete url; delete file; return 0; }
	if (url->rfind("http://", 0) != 0 && url->rfind("https://", 0) != 0) { delete url; delete file; return 0; }

	uint32_t handle = 0;
	bool inserted = false;

	try {
		std::string u = *url, f = *file;
		delete url; delete file;
		url = file = nullptr;

		if (u.empty() || f.empty()) return 0;

		auto d = std::make_shared<Download>();
		handle = nextHandle.fetch_add(1);
		if (!handle || handle > INT_MAX) return 0;

		{
			std::lock_guard<std::mutex> lock(downloadMutex);
			if (!downloads.emplace(handle, d).second) return 0;
			inserted = true;
		}

		d->worker = std::thread(DownloadWorker, d, u, f);
		return (int)(handle);
	}
	catch (...) {
		delete url; delete file;

		if (inserted) {
			std::lock_guard<std::mutex> lock(downloadMutex);
			if (handle) downloads.erase(handle);
		}
		
		return 0;
	}
}

static void downloads_shutdown() {
	std::unordered_map<uint32_t, std::shared_ptr<Download>> local;
	{
		std::lock_guard<std::mutex> lock(downloadMutex);
		local.swap(downloads);
	}
	for (auto& kv : local) kv.second->cancel = true;
	for (auto& kv : local) if (kv.second->worker.joinable()) kv.second->worker.join();
}

int bbDownloadFile(BBStr* url, BBStr* file) {
	if (!url || !file) { delete url; delete file; return 0; }
	std::string u = *url, f = *file;
	delete url; delete file;

	if (u.rfind("http://", 0) != 0 && u.rfind("https://", 0) != 0) return 0;
	if (f.empty()) return 0;

	DeleteUrlCacheEntryA(u.c_str());
	return URLDownloadToFileA(NULL, u.c_str(), f.c_str(), 0, NULL) == S_OK ? 1 : 0;
}

int bbDownloadStatus(int handle) {
	auto d = GetDownload(handle);
	return d ? d->status.load() : -1;
}

int bbDownloadProgress(int handle) {
	auto d = GetDownload(handle);
	return d ? d->progress.load() : -1;
}

int bbDownloadError(int handle) {
	auto d = GetDownload(handle);
	return d ? (int)(d->error.load()) : 0;
}

int bbDownloadReceived(int handle) {
	auto d = GetDownload(handle);
	return d ? (int)((d->received.load() / 1024) > INT_MAX ? INT_MAX : d->received.load() / 1024) : 0;
}

int bbDownloadTotal(int handle) {
	auto d = GetDownload(handle);
	return d ? (int)((d->total.load() / 1024) > INT_MAX ? INT_MAX : d->total.load() / 1024) : 0;
}

int bbDownloadCancel(int handle) {
	auto d = GetDownload(handle);
	if (!d || d->status != 1) return false;
	d->cancel = true;
	return true;
}

int bbDownloadFree(int handle) {
	std::shared_ptr<Download> d;

	{
		std::lock_guard<std::mutex> lock(downloadMutex);
		auto it = downloads.find((uint32_t)(handle));
		if (it == downloads.end() || it->second->status == 1) return false;
		d = it->second;
		downloads.erase(it);
	}

	if (d->worker.joinable()) d->worker.join();
	return true;
}


int bbHttpStatus(BBStr* url) {
	HINTERNET hInternet = InternetOpenA("Blitz3D", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
	if (!hInternet) { delete url; return 0; }

	HINTERNET hUrl = InternetOpenUrlA(hInternet, url->c_str(), NULL, 0, INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE, 0);
	delete url;
	if (!hUrl) { InternetCloseHandle(hInternet); return 0; }

	DWORD status = 0, len = sizeof(status);
	if (!HttpQueryInfoA(hUrl, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &len, NULL))
		status = 0;

	InternetCloseHandle(hUrl);
	InternetCloseHandle(hInternet);
	return (int)status;
}

void sockets_link(void(*rtSym)(const char*, void*)) {
	rtSym("$DottedIP%IP", bbDottedIP);
	rtSym("%CountHostIPs$host_name", bbCountHostIPs);
	rtSym("%HostIP%host_index", bbHostIP);

	rtSym("%CreateUDPStream$ip%port=0", bbCreateUDPStream);
	rtSym("CloseUDPStream%udp_stream", bbCloseUDPStream);
	rtSym("SendUDPMsg%udp_stream%dest_ip%dest_port=0", bbSendUDPMsg);
	rtSym("%RecvUDPMsg%udp_stream", bbRecvUDPMsg);
	rtSym("%UDPStreamIP%udp_stream", bbUDPStreamIP);
	rtSym("%UDPStreamPort%udp_stream", bbUDPStreamPort);
	rtSym("%UDPMsgIP%udp_stream", bbUDPMsgIP);
	rtSym("%UDPMsgPort%udp_stream", bbUDPMsgPort);
	rtSym("%UDPStreamError%udp_stream", bbUDPStreamError);
	rtSym("UDPTimeouts%recv_timeout", bbUDPTimeouts);

	rtSym("%OpenTCPStream$server%server_port%local_port=0", bbOpenTCPStream);
	rtSym("CloseTCPStream%tcp_stream", bbCloseTCPStream);
	rtSym("%CreateTCPServer%port", bbCreateTCPServer);
	rtSym("CloseTCPServer%tcp_server", bbCloseTCPServer);
	rtSym("%AcceptTCPStream%tcp_server", bbAcceptTCPStream);
	rtSym("%TCPServerError%tcp_server", bbTCPServerError);
	rtSym("%TCPStreamIP%tcp_stream", bbTCPStreamIP);
	rtSym("%TCPStreamPort%tcp_stream", bbTCPStreamPort);
	rtSym("%TCPStreamError%tcp_stream", bbTCPStreamError);
	rtSym("TCPTimeouts%read_millis%accept_millis", bbTCPTimeouts);

	rtSym("$GetDomainTXT$domain", bbGetDomainTXT);
	rtSym("$ParseDomainTXT$txt$name", bbParseDomainTXT);

	rtSym("%DownloadFile$url$file", bbDownloadFile);
	rtSym("%DownloadFileAsync$url$file", bbDownloadFileAsync);
	rtSym("%DownloadStatus%download", bbDownloadStatus);
	rtSym("%DownloadTotal%download", bbDownloadTotal);
	rtSym("%DownloadCancel%download", bbDownloadCancel);
	rtSym("%DownloadReceived%download", bbDownloadReceived);
	rtSym("%DownloadError%download", bbDownloadError);
	rtSym("%DownloadFree%download", bbDownloadFree);
	rtSym("%DownloadProgress%download", bbDownloadProgress);
	rtSym("%HttpStatus$url", bbHttpStatus);
}
