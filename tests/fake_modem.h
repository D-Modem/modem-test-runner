// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// fake_modem.h - a modem with a few AT commands on a TCP port, for the
// tests.  Two fake modems on one fake line call each other.
#pragma once

#include "net.h"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace mtr {

class FakeModem {
public:
	// Listen on a free port of 127.0.0.1.  drop_every > 0 changes one
	// byte at that interval, as a bad line does.  mod is the +MCR value.
	FakeModem(long rate = 14400, std::string mod = "V32B",
		  long drop_every = 0);
	// Stop the modem.
	~FakeModem();
	// Connect the two modems to one line.
	static void connect(FakeModem &a, FakeModem &b);
	// The port text of the modem (tcp://127.0.0.1:<port>).
	std::string address() const;

private:
	// Take one DTE connection and obey it.
	void serve();
	// Obey one AT command.
	void command(const std::string &cmd);
	// Send the data of the call to the peer, with the line errors.
	void forward(const std::string &data);
	// Send text to the DTE.
	void out(const std::string &text);
	// A call from the peer: send RING.
	void ring();
	// The result lines of a connection.
	std::string connect_text() const;

	long rate_;
	std::string mod_;
	long drop_every_;
	long sent_ = 0;
	FakeModem *peer_ = nullptr;
	sock_t srv_, conn_;
	std::mutex lock_, out_lock_;
	std::string state_ = "command";
	std::atomic<bool> stop_{false};
	std::thread th_;
};

} // namespace mtr
