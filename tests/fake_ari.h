// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// fake_ari.h - a fake dmodem-ari for the tests.  It operates a fake
// modem as the answer end.  When the modem connects, it sends the call
// to the server end of mtr (ari://), with a header, as dmodem-ari does
// for a profile with mode = tcp and header = yes.
#pragma once

#include "net.h"

#include <atomic>
#include <string>
#include <thread>
#include <vector>

namespace mtr {

class FakeAri {
public:
	// Operate the fake modem at modem_address (tcp://host:port).  Send
	// each call to call_address (host:port, or the path of a Unix socket),
	// with the header lines
	// ("NAME=value").
	FakeAri(const std::string &modem_address, std::string call_address,
		std::vector<std::string> header);
	// Stop.
	~FakeAri();

private:
	// Answer the calls, until stop_.
	void run();
	// Copy the bytes of one call between the modem and the server end,
	// until one of the two closes.  Then hang up the modem.
	void bridge();
	// Read lines from the modem until one starts with word, or until
	// timeout seconds.  Return true if it came.
	bool wait_for(const std::string &word, double timeout);

	sock_t modem_;
	std::string call_address_;
	std::vector<std::string> header_;
	std::string buf_;
	std::atomic<bool> stop_{false};
	std::thread th_;
};

} // namespace mtr
