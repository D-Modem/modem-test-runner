// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// agent.h - the modem agent: it operates one modem for the runner.
//
// The runner and the agent use JSON, one object on each line, on a TCP
// connection.  docs/protocol.md tells the requests and the replies.  The
// runner also uses an Agent directly, with no network, for a modem on
// its own machine.
#pragma once

#include "json.h"
#include "modem.h"
#include "net.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>

namespace mtr {

// The version of the agent protocol.  It is the same protocol as the
// one of the Python version (python/).
const int protocol_version = 1;

class Agent {
public:
	// Keep the settings.  The port opens at the first request that
	// needs it.  token empty: no token.
	Agent(std::string port_spec, std::string token = std::string());
	// Close the port.
	virtual ~Agent();

	// Set the function that gets each transcript line.
	void set_log(Modem::LogFn log);
	// Set the name of the modem in the transcript.
	void set_name(const std::string &name) { name_ = name; }

	// Make sure that the end can operate now: open the port.  Throws
	// std::runtime_error.
	virtual void start();
	// The Modem.  Opens the port if it is not open.
	Modem &modem();
	// Close the port, if it is open.
	void close_modem();

	// Obey one request and return the reply, without "ok".  Throws on a
	// failure.
	virtual Json handle(const Json &req);
	// Check the token, obey req, and return the reply with "ok" (and
	// "error" if it failed).  authorized: hello came with the token.
	Json reply_to(const Json &req, bool authorized);

	// Read requests from one client and send the replies, until the
	// client closes the connection, or until *stop is true.
	void serve_client(sock_t s, const std::string &peer,
			  const std::atomic<bool> *stop = nullptr);
	// Take the clients of the listen socket srv, one at a time, until
	// stop is true.  Then close the port.
	void serve(sock_t srv, const std::atomic<bool> &stop);

protected:
	// Open the port of the modem.  Throws std::runtime_error.
	virtual std::unique_ptr<Port> open();

	std::string port_spec_;
	std::string token_;
	std::string name_ = "hw";
	Modem::LogFn log_;
	std::unique_ptr<Modem> modem_;

private:
	std::mutex lock_;
};

// The agent for spec: an AriAgent (ari.h) for "ari://host:port", or
// else an Agent on the port spec.
std::unique_ptr<Agent> make_agent(const std::string &spec,
				  const std::string &token = std::string());

// The "agent" command: the command line of the agent.  Return the exit
// code.
int agent_main(int argc, char **argv);

} // namespace mtr
