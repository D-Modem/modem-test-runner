// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// net.cpp - TCP sockets (net.h).
#include "net.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace mtr {

#ifdef _WIN32
const sock_t bad_sock = sock_t(INVALID_SOCKET);
#else
const sock_t bad_sock = -1;
#endif

namespace {

// The text of the last socket error.
std::string last_error()
{
#ifdef _WIN32
	char buf[32];
	snprintf(buf, sizeof buf, "Winsock error %d", WSAGetLastError());
	return buf;
#else
	return strerror(errno);
#endif
}

// Find the IPv4 address of host.  Throws std::runtime_error.
in_addr resolve(const std::string &host)
{
	in_addr a;
	memset(&a, 0, sizeof a);
	if (host.empty() || host == "0.0.0.0" || host == "*") {
		a.s_addr = htonl(INADDR_ANY);
		return a;
	}
	unsigned long v = inet_addr(host.c_str());
	if (v != INADDR_NONE || host == "255.255.255.255") {
		a.s_addr = v;
		return a;
	}
	// (gethostbyname: Windows 95 has no getaddrinfo)
	hostent *h = gethostbyname(host.c_str());
	if (!h || h->h_addrtype != AF_INET || !h->h_addr_list[0])
		throw std::runtime_error("cannot find the address of " + host);
	memcpy(&a, h->h_addr_list[0], sizeof a);
	return a;
}

// Set TCP_NODELAY on s.
void nodelay(sock_t s)
{
	int one = 1;
	setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&one,
		   sizeof one);
}

// Wait up to timeout seconds for s to be writable (a connect done).
bool wait_write(sock_t s, double timeout)
{
	fd_set w, e;
	FD_ZERO(&w);
	FD_ZERO(&e);
	FD_SET(s, &w);
	FD_SET(s, &e);
	timeval tv;
	tv.tv_sec = long(timeout);
	tv.tv_usec = long((timeout - double(tv.tv_sec)) * 1e6);
	int n = select(int(s + 1), nullptr, &w, &e, &tv);
	return n > 0 && FD_ISSET(s, &w);
}

} // namespace

// Start the socket library.
void net_init()
{
#ifdef _WIN32
	static bool done = false;
	if (done)
		return;
	WSADATA wd;
	if (WSAStartup(MAKEWORD(2, 0), &wd) != 0)
		throw std::runtime_error("WSAStartup failed: Winsock 2 is "
					 "necessary");
	done = true;
#endif
}

// Split "host:port" into host and port.
void split_host_port(const std::string &text, const std::string &def_host,
		     std::string &host, int &port)
{
	size_t c = text.rfind(':');
	std::string p;
	if (c == std::string::npos) {
		host = def_host;
		p = text;
	} else {
		host = text.substr(0, c);
		p = text.substr(c + 1);
		if (host.empty())
			host = def_host;
	}
	char *end = nullptr;
	long v = strtol(p.c_str(), &end, 10);
	if (p.empty() || *end || v < 0 || v > 65535)
		throw std::runtime_error("bad port in '" + text + "'");
	port = int(v);
}

// Connect to host:port over TCP.
sock_t tcp_connect(const std::string &host, int port, double timeout)
{
	net_init();
	sockaddr_in sa;
	memset(&sa, 0, sizeof sa);
	sa.sin_family = AF_INET;
	sa.sin_port = htons(uint16_t(port));
	sa.sin_addr = resolve(host);
	sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == bad_sock)
		throw std::runtime_error("socket: " + last_error());
	// (on Windows: non-blocking for the time limit, then blocking
	// again; on POSIX: SO_SNDTIMEO limits the connect)
#ifdef _WIN32
	u_long nb = 1;
	ioctlsocket(s, FIONBIO, &nb);
#else
	timeval tv;
	tv.tv_sec = long(timeout);
	tv.tv_usec = 0;
	setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#endif
	int r = connect(s, (sockaddr *)&sa, sizeof sa);
	bool ok = r == 0;
	if (!ok) {
#ifdef _WIN32
		bool pending = WSAGetLastError() == WSAEWOULDBLOCK;
#else
		bool pending = false;
#endif
		if (pending && wait_write(s, timeout)) {
			int err = 0;
			socklen_t len = sizeof err;
			getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&err, &len);
			ok = err == 0;
		}
	}
	if (!ok) {
		std::string e = last_error();
		sock_close(s);
		char buf[64];
		snprintf(buf, sizeof buf, ":%d: ", port);
		throw std::runtime_error("cannot connect to " + host + buf + e);
	}
#ifdef _WIN32
	nb = 0;
	ioctlsocket(s, FIONBIO, &nb);
#else
	tv.tv_sec = 0;
	setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#endif
	nodelay(s);
	return s;
}

// Make a TCP socket that listens on host:port.
sock_t tcp_listen(const std::string &host, int port)
{
	net_init();
	sockaddr_in sa;
	memset(&sa, 0, sizeof sa);
	sa.sin_family = AF_INET;
	sa.sin_port = htons(uint16_t(port));
	sa.sin_addr = resolve(host);
	sock_t s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == bad_sock)
		throw std::runtime_error("socket: " + last_error());
#ifndef _WIN32
	int one = 1;
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#endif
	if (bind(s, (sockaddr *)&sa, sizeof sa) != 0 || listen(s, 4) != 0) {
		std::string e = last_error();
		sock_close(s);
		throw std::runtime_error("cannot listen on " + host + ": " + e);
	}
	return s;
}

#ifndef _WIN32
namespace {

// The address of the Unix socket path.  Throws if path is too long.
sockaddr_un unix_address(const std::string &path)
{
	sockaddr_un sa;
	memset(&sa, 0, sizeof sa);
	sa.sun_family = AF_UNIX;
	if (path.empty() || path.size() >= sizeof sa.sun_path)
		throw std::runtime_error("bad Unix socket path: " + path);
	memcpy(sa.sun_path, path.data(), path.size());
	return sa;
}

} // namespace
#endif

// Make a Unix stream socket that listens on path.
sock_t unix_listen(const std::string &path)
{
#ifdef _WIN32
	throw std::runtime_error("no Unix sockets on Windows: " + path);
#else
	sockaddr_un sa = unix_address(path);
	sock_t s = socket(AF_UNIX, SOCK_STREAM, 0);
	if (s == bad_sock)
		throw std::runtime_error("socket: " + last_error());
	unlink(path.c_str());
	if (bind(s, (sockaddr *)&sa, sizeof sa) != 0 || listen(s, 4) != 0) {
		std::string e = last_error();
		sock_close(s);
		throw std::runtime_error("cannot listen on " + path + ": " + e);
	}
	return s;
#endif
}

// Connect to the Unix stream socket at path.
sock_t unix_connect(const std::string &path)
{
#ifdef _WIN32
	throw std::runtime_error("no Unix sockets on Windows: " + path);
#else
	sockaddr_un sa = unix_address(path);
	sock_t s = socket(AF_UNIX, SOCK_STREAM, 0);
	if (s == bad_sock)
		throw std::runtime_error("socket: " + last_error());
	if (connect(s, (sockaddr *)&sa, sizeof sa) != 0) {
		std::string e = last_error();
		sock_close(s);
		throw std::runtime_error("cannot connect to " + path + ": " + e);
	}
	return s;
#endif
}

// The port of a socket that listens.
int tcp_local_port(sock_t s)
{
	sockaddr_in sa;
	socklen_t len = sizeof sa;
	if (getsockname(s, (sockaddr *)&sa, &len) != 0)
		return -1;
	return ntohs(sa.sin_port);
}

// Wait for a connection on the listen socket s.
sock_t tcp_accept(sock_t s, std::string &peer)
{
	sockaddr_storage ss;
	socklen_t len = sizeof ss;
	sock_t c = accept(s, (sockaddr *)&ss, &len);
	if (c == bad_sock)
		throw std::runtime_error("accept: " + last_error());
	if (ss.ss_family != AF_INET) {
		peer = "unix";
		return c;
	}
	const sockaddr_in &sa = (const sockaddr_in &)ss;
	char buf[64];
	snprintf(buf, sizeof buf, "%s:%d", inet_ntoa(sa.sin_addr),
		 ntohs(sa.sin_port));
	peer = buf;
	nodelay(c);
	return c;
}

// Wait up to timeout seconds for data on s.
bool sock_wait(sock_t s, double timeout)
{
	fd_set r;
	FD_ZERO(&r);
	FD_SET(s, &r);
	timeval tv, *tp = nullptr;
	if (timeout >= 0) {
		tv.tv_sec = long(timeout);
		tv.tv_usec = long((timeout - double(tv.tv_sec)) * 1e6);
		tp = &tv;
	}
	int n = select(int(s + 1), &r, nullptr, nullptr, tp);
	return n > 0;
}

// Read up to n bytes.
size_t sock_recv(sock_t s, void *buf, size_t n)
{
	int r = recv(s, (char *)buf, int(n), 0);
	if (r < 0)
		throw std::runtime_error("recv: " + last_error());
	return size_t(r);
}

// Write all of the n bytes.
void sock_send_all(sock_t s, const void *buf, size_t n)
{
	const char *p = (const char *)buf;
	while (n > 0) {
		int r = send(s, p, int(n), 0);
		if (r <= 0)
			throw std::runtime_error("send: " + last_error());
		p += r;
		n -= size_t(r);
	}
}

// Close the socket.
void sock_close(sock_t s)
{
	if (s == bad_sock)
		return;
#ifdef _WIN32
	closesocket(s);
#else
	close(s);
#endif
}

// Read bytes into buf until a LF.
bool sock_read_line(sock_t s, std::string &buf, std::string &line)
{
	while (true) {
		size_t lf = buf.find('\n');
		if (lf != std::string::npos) {
			line = buf.substr(0, lf);
			buf.erase(0, lf + 1);
			if (!line.empty() && line.back() == '\r')
				line.pop_back();
			return true;
		}
		char tmp[4096];
		size_t n = sock_recv(s, tmp, sizeof tmp);
		if (n == 0)
			return false;
		buf.append(tmp, n);
	}
}

} // namespace mtr
