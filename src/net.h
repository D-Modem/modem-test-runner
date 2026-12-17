// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// net.h - TCP sockets on POSIX and on Windows (Winsock 2, Windows 95
// with the Winsock 2 update and later).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace mtr {

#ifdef _WIN32
typedef uintptr_t sock_t;
#else
typedef int sock_t;
#endif

// The value of a socket that is not open.
extern const sock_t bad_sock;

// Start the socket library (WSAStartup on Windows).  Call it before the
// first socket.  More calls do nothing.
void net_init();

// Split "host:port" into host and port.  A text with no colon is a port
// on def_host.  Throws std::runtime_error on a bad port.
void split_host_port(const std::string &text, const std::string &def_host,
		     std::string &host, int &port);

// Connect to host:port over TCP, with TCP_NODELAY.  Throws
// std::runtime_error if the connection fails.
sock_t tcp_connect(const std::string &host, int port, double timeout);

// Make a TCP socket that listens on host:port.  Port 0 takes a free
// port.  Throws std::runtime_error.
sock_t tcp_listen(const std::string &host, int port);

// Make a Unix stream socket that listens on path.  An old socket file
// at path is removed first.  On Windows, throws: the retro Windows
// targets have no AF_UNIX.  Throws std::runtime_error.
sock_t unix_listen(const std::string &path);

// Connect to the Unix stream socket at path.  Throws std::runtime_error.
sock_t unix_connect(const std::string &path);

// The port of a socket that listens.
int tcp_local_port(sock_t s);

// Wait for a connection on the listen socket s (TCP or Unix).  Return
// the new socket.  peer gets "address:port", or "unix" for a Unix socket.
sock_t tcp_accept(sock_t s, std::string &peer);

// Wait up to timeout seconds (< 0: no limit) for data on s.  Return true
// if data (or the end of the connection) is there.
bool sock_wait(sock_t s, double timeout);

// Read up to n bytes.  Return the number of bytes, 0 at the end of the
// connection.  Throws std::runtime_error on an error.
size_t sock_recv(sock_t s, void *buf, size_t n);

// Write all of the n bytes.  Throws std::runtime_error on an error.
void sock_send_all(sock_t s, const void *buf, size_t n);

// Close the socket.
void sock_close(sock_t s);

// Read bytes into buf until a LF.  Return the line without the LF.
// Return false at the end of the connection.
bool sock_read_line(sock_t s, std::string &buf, std::string &line);

} // namespace mtr
