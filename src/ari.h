// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// ari.h - the server end for dmodem-ari (the Asterisk ARI front end of
// D-Modem) as the answer end of a test.
//
// A dmodem-ari profile with "mode = tcp" (or "mode = unix") and
// "header = yes" sends each call to this end.  The end reads the header
// of the call (DMODEM_RATE, DMODEM_MODULATION, DMODEM_PROTOCOL, DMODEM_COMPRESSION
// and the other variables), and then operates as the other agents do:
// it sends and receives the test data on the call.  It has no AT command
// port.  It cannot dial.
#pragma once

#include "agent.h"
#include "json.h"
#include "net.h"

#include <string>
#include <vector>

namespace mtr {

// The call data from the header lines of a call of dmodem-ari
// ("NAME=value").  The keys are the same as the keys of
// parse_connect(): modulation (as +MCR gives it: V32bis is V32B,
// K56Flex is K56), connect_rate (the receive rate of D-Modem),
// tx_rate, rx_rate, protocol and compression.  "header" has all the
// variables.
Json parse_ari_header(const std::vector<std::string> &lines);

class CallPort;

// The agent of a dmodem-ari server end.  The port spec is
// "ari://host:port" (a TCP address) or "ari:///path" (a Unix socket):
// the address where dmodem-ari sends its calls.
class AriAgent : public Agent {
public:
	// Listen on the address of spec (ari://host:port or ari:///path).
	// With no host (ari://7400), the end listens on 127.0.0.1 only.
	// Throws std::runtime_error.
	explicit AriAgent(const std::string &spec,
			  const std::string &token = std::string());
	// Stop the listen socket.
	~AriAgent() override;

	// Nothing to do: the constructor started the listen socket.
	void start() override {}
	// Obey one request.  "answer" waits for a call, "hangup" ends it,
	// "at" and "dial" are refused.  The other requests are the same as
	// the ones of the Agent.
	Json handle(const Json &req) override;

	// The address of the listen socket ("host:port", or the path of a
	// Unix socket).
	std::string call_address() const;

protected:
	// The port of the calls: a CallPort with no call.
	std::unique_ptr<Port> open() override;

private:
	// Wait up to timeout seconds for a call, and read its header.
	Json answer(double timeout);
	// End the call, and discard the calls that wait.
	Json hangup();
	// The CallPort of the Modem.
	CallPort &calls();

	std::string host_, path_; // path_: a Unix socket
	sock_t srv_ = bad_sock;
};

} // namespace mtr
