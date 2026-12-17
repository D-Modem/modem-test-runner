// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// port.h - the serial link to one modem.
//
// A port is given as a text:
//
//   /dev/ttyUSB0, /dev/ttyDM0   a POSIX serial device or pty
//   COM3                        a Windows COM port
//   tcp://host:port             a raw TCP socket (a serial server, or a
//                               fake modem of the tests)
//
// A suffix ",<baud>" sets the speed (COM3,57600).  The default is 115200.
// Serial ports use 8N1 and RTS/CTS flow control.
#pragma once

#include "net.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace mtr {

class Port {
public:
	// Close the port.
	virtual ~Port() = default;
	// Read up to n bytes.  Wait up to timeout seconds for the first
	// byte.  Return 0 if no byte came.  Throws std::runtime_error if the
	// port has an error or closed.
	virtual size_t read(uint8_t *buf, size_t n, double timeout) = 0;
	// Write all of the n bytes.  Throws std::runtime_error.
	virtual void write(const uint8_t *buf, size_t n) = 0;
	// Set or clear DTR.  A port with no DTR ignores it.
	virtual void set_dtr(bool on) { (void)on; }
};

// A port on a TCP connection that is open: a raw TCP port, or a call
// from dmodem-ari.
class SocketPort : public Port {
public:
	// Use the connection s.  The port closes it.
	explicit SocketPort(sock_t s) : s_(s) {}
	// Close the connection.
	~SocketPort() override;
	// Read up to n bytes, with a wait of up to timeout seconds.  Throws
	// std::runtime_error at the end of the connection.
	size_t read(uint8_t *buf, size_t n, double timeout) override;
	// Write all of the n bytes.
	void write(const uint8_t *buf, size_t n) override;

protected:
	sock_t s_;
};

// Open the port that spec names.  Throws std::runtime_error.
std::unique_ptr<Port> open_port(const std::string &spec);

} // namespace mtr
