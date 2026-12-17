// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// port.cpp - the serial ports and the TCP port (port.h).
#include "port.h"

#include "net.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace mtr {

namespace {

// A raw TCP connection that operates as a serial port.
class TcpPort : public SocketPort {
public:
	// Connect to "host:port".
	explicit TcpPort(const std::string &address) : SocketPort(bad_sock)
	{
		std::string host;
		int port = 0;
		split_host_port(address, "127.0.0.1", host, port);
		s_ = tcp_connect(host, port, 10);
	}
};

#ifdef _WIN32

// A Windows COM port, through the Win32 API (Windows 95 and later).
class Win32Port : public Port {
public:
	// Open the COM port name at baud, 8N1, with RTS/CTS and DTR on.
	Win32Port(const std::string &name, unsigned long baud)
	{
		std::string path = name.compare(0, 4, "\\\\.\\") == 0
					   ? name
					   : "\\\\.\\" + name;
		h_ = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
				 nullptr, OPEN_EXISTING, 0, nullptr);
		if (h_ == INVALID_HANDLE_VALUE)
			fail("cannot open " + name);
		DCB dcb;
		memset(&dcb, 0, sizeof dcb);
		dcb.DCBlength = sizeof dcb;
		if (!GetCommState(h_, &dcb))
			fail("GetCommState " + name);
		dcb.BaudRate = baud;
		dcb.ByteSize = 8;
		dcb.Parity = NOPARITY;
		dcb.StopBits = ONESTOPBIT;
		dcb.fBinary = TRUE;
		dcb.fParity = FALSE;
		dcb.fOutxCtsFlow = TRUE;
		dcb.fOutxDsrFlow = FALSE;
		dcb.fDtrControl = DTR_CONTROL_ENABLE;
		dcb.fDsrSensitivity = FALSE;
		dcb.fOutX = FALSE;
		dcb.fInX = FALSE;
		dcb.fNull = FALSE;
		dcb.fRtsControl = RTS_CONTROL_HANDSHAKE;
		dcb.fAbortOnError = FALSE;
		if (!SetCommState(h_, &dcb))
			fail("SetCommState " + name);
		SetupComm(h_, 65536, 65536);
		PurgeComm(h_, PURGE_RXCLEAR | PURGE_TXCLEAR | PURGE_RXABORT |
				      PURGE_TXABORT);
	}

	// Close the COM port.
	~Win32Port() override { CloseHandle(h_); }

	// Read up to n bytes, with a wait of up to timeout seconds.
	size_t read(uint8_t *buf, size_t n, double timeout) override
	{
		// (return at the first byte, or after the constant)
		COMMTIMEOUTS t;
		memset(&t, 0, sizeof t);
		t.ReadIntervalTimeout = MAXDWORD;
		t.ReadTotalTimeoutMultiplier = MAXDWORD;
		DWORD ms = DWORD(timeout * 1000);
		t.ReadTotalTimeoutConstant = ms ? ms : 1;
		SetCommTimeouts(h_, &t);
		DWORD got = 0;
		if (!ReadFile(h_, buf, DWORD(n), &got, nullptr))
			fail("ReadFile");
		return got;
	}

	// Write all of the n bytes.
	void write(const uint8_t *buf, size_t n) override
	{
		while (n > 0) {
			DWORD done = 0;
			if (!WriteFile(h_, buf, DWORD(n), &done, nullptr))
				fail("WriteFile");
			buf += done;
			n -= done;
		}
	}

	// Set or clear DTR.
	void set_dtr(bool on) override
	{
		EscapeCommFunction(h_, on ? SETDTR : CLRDTR);
	}

private:
	// Throw an error with the Windows error code.
	[[noreturn]] static void fail(const std::string &what)
	{
		char buf[48];
		snprintf(buf, sizeof buf, " (Windows error %lu)",
			 (unsigned long)GetLastError());
		throw std::runtime_error(what + buf);
	}

	HANDLE h_;
};

#else

// A serial device or a pty on Linux, macOS, the BSDs or Haiku.
class PosixPort : public Port {
public:
	// Open path in raw mode at baud, with RTS/CTS where the device has
	// it.
	PosixPort(const std::string &path, unsigned long baud)
	{
		fd_ = open(path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
		if (fd_ < 0)
			throw std::runtime_error("cannot open " + path + ": " +
						 strerror(errno));
		termios t;
		if (tcgetattr(fd_, &t) == 0) {
			termios raw = t;
			cfmakeraw(&raw);
			raw.c_cflag |= CREAD | CLOCAL;
#ifdef CRTSCTS
			raw.c_cflag |= CRTSCTS;
#endif
			raw.c_cc[VMIN] = 0;
			raw.c_cc[VTIME] = 0;
			speed_t sp = speed(baud);
			if (sp) {
				cfsetispeed(&raw, sp);
				cfsetospeed(&raw, sp);
			}
			if (tcsetattr(fd_, TCSANOW, &raw) != 0) {
				// (some ptys refuse the flow control: the
				// raw mode is the necessary part)
#ifdef CRTSCTS
				raw.c_cflag &= ~tcflag_t(CRTSCTS);
#endif
				tcsetattr(fd_, TCSANOW, &raw);
			}
		}
	}

	// Close the device.
	~PosixPort() override { close(fd_); }

	// Read up to n bytes, with a wait of up to timeout seconds.
	size_t read(uint8_t *buf, size_t n, double timeout) override
	{
		fd_set r;
		FD_ZERO(&r);
		FD_SET(fd_, &r);
		timeval tv;
		if (timeout < 0)
			timeout = 0;
		tv.tv_sec = long(timeout);
		tv.tv_usec = long((timeout - double(tv.tv_sec)) * 1e6);
		int k = select(fd_ + 1, &r, nullptr, nullptr, &tv);
		if (k <= 0)
			return 0;
		ssize_t got = ::read(fd_, buf, n);
		if (got < 0) {
			if (errno == EAGAIN || errno == EINTR)
				return 0;
			throw std::runtime_error(std::string("read: ") +
						 strerror(errno));
		}
		if (got == 0)
			throw std::runtime_error("the device closed");
		return size_t(got);
	}

	// Write all of the n bytes.  Wait while the device is full.
	void write(const uint8_t *buf, size_t n) override
	{
		while (n > 0) {
			ssize_t k = ::write(fd_, buf, n);
			if (k < 0) {
				if (errno == EAGAIN || errno == EINTR) {
					fd_set w;
					FD_ZERO(&w);
					FD_SET(fd_, &w);
					timeval tv{1, 0};
					select(fd_ + 1, nullptr, &w, nullptr,
					       &tv);
					continue;
				}
				throw std::runtime_error(std::string("write: ") +
							 strerror(errno));
			}
			buf += k;
			n -= size_t(k);
		}
	}

	// Set or clear DTR.  A pty has no DTR: ignore the error.
	void set_dtr(bool on) override
	{
		int bit = TIOCM_DTR;
		ioctl(fd_, on ? TIOCMBIS : TIOCMBIC, &bit);
	}

private:
	// The termios speed of baud, or 0 if termios has none.
	static speed_t speed(unsigned long baud)
	{
		switch (baud) {
		case 1200: return B1200;
		case 2400: return B2400;
		case 4800: return B4800;
		case 9600: return B9600;
		case 19200: return B19200;
		case 38400: return B38400;
		case 57600: return B57600;
		case 115200: return B115200;
#ifdef B230400
		case 230400: return B230400;
#endif
#ifdef B460800
		case 460800: return B460800;
#endif
		default: return 0;
		}
	}

	int fd_;
};

#endif

} // namespace

// Close the connection.
SocketPort::~SocketPort()
{
	sock_close(s_);
}

// Read up to n bytes, with a wait of up to timeout seconds.
size_t SocketPort::read(uint8_t *buf, size_t n, double timeout)
{
	if (!sock_wait(s_, timeout < 0 ? 0 : timeout))
		return 0;
	size_t got = sock_recv(s_, buf, n);
	if (got == 0)
		throw std::runtime_error("the TCP port closed");
	return got;
}

// Write all of the n bytes.
void SocketPort::write(const uint8_t *buf, size_t n)
{
	sock_send_all(s_, buf, n);
}

// Open the port that spec names.
std::unique_ptr<Port> open_port(const std::string &spec)
{
	std::string name = spec;
	unsigned long baud = 115200;
	size_t comma = spec.rfind(',');
	if (comma != std::string::npos) {
		name = spec.substr(0, comma);
		baud = strtoul(spec.c_str() + comma + 1, nullptr, 10);
		if (!baud)
			throw std::runtime_error("bad baud rate in " + spec);
	}
	if (name.compare(0, 6, "tcp://") == 0)
		return std::unique_ptr<Port>(new TcpPort(name.substr(6)));
#ifdef _WIN32
	return std::unique_ptr<Port>(new Win32Port(name, baud));
#else
	return std::unique_ptr<Port>(new PosixPort(name, baud));
#endif
}

} // namespace mtr
