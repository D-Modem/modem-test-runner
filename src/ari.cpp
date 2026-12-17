// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// ari.cpp - the server end for dmodem-ari (ari.h).
#include "ari.h"

#include "modem.h"
#include "port.h"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace mtr {

// The port of the calls of dmodem-ari.  It has one call at a time.  When
// the remote end closes the call, a read gives no data (as a modem line
// with no carrier), and ended() is true.
class CallPort : public Port {
public:
	// Use the connection s for the next call.  The port closes it.
	void attach(sock_t s)
	{
		call_.reset(new SocketPort(s));
		ended_ = false;
	}
	// Close the call, if there is one.  Return true if there was one.
	bool detach()
	{
		bool had = call_ != nullptr;
		call_.reset();
		ended_ = false;
		return had;
	}
	// True if a call is attached.
	bool in_call() const { return call_ != nullptr; }
	// True if the remote end closed the call.
	bool ended() const { return ended_; }

	// Read up to n bytes of the call.  Return 0 when the call ended.
	// Throws std::runtime_error if there is no call.
	size_t read(uint8_t *buf, size_t n, double timeout) override
	{
		if (!call_)
			throw std::runtime_error("no call from dmodem-ari");
		if (ended_) {
			sleep_seconds(timeout < 0.05 ? timeout : 0.05);
			return 0;
		}
		try {
			return call_->read(buf, n, timeout);
		} catch (const std::runtime_error &) {
			ended_ = true;
			return 0;
		}
	}
	// Write all of the n bytes to the call.  Throws std::runtime_error
	// if there is no call, or it ended.
	void write(const uint8_t *buf, size_t n) override
	{
		if (!call_ || ended_)
			throw std::runtime_error("no call from dmodem-ari");
		call_->write(buf, n);
	}

private:
	std::unique_ptr<SocketPort> call_;
	bool ended_ = false;
};

namespace {

// The text in upper case.
std::string upper(std::string s)
{
	for (auto &c : s)
		if (c >= 'a' && c <= 'z')
			c = char(c - 'a' + 'A');
	return s;
}

// A modulation of the header as +MCR gives it: V32bis is V32B,
// V22bis is V22B, K56Flex is K56.
std::string mcr_name(const std::string &header_value)
{
	std::string m = upper(header_value);
	if (m == "K56FLEX")
		return "K56";
	if (m.size() > 3 && m.compare(m.size() - 3, 3, "BIS") == 0)
		return m.substr(0, m.size() - 3) + "B";
	return m;
}

// Read the header of a call on s: "NAME=value" lines, then an empty
// line.  Stop at the deadline (a now() value).  complete gets true if
// the empty line came.
std::vector<std::string> read_header(sock_t s, double deadline,
				     bool &complete)
{
	std::vector<std::string> lines;
	std::string line;
	complete = false;
	// (one byte at a time: the bytes of the caller come after the
	// header, and they stay in the socket for the data test)
	while (line.size() < 4096) {
		double left = deadline - now();
		if (left <= 0 || !sock_wait(s, left))
			break;
		char c;
		if (sock_recv(s, &c, 1) == 0)
			break;
		if (c == '\r')
			continue;
		if (c != '\n') {
			line += c;
			continue;
		}
		if (line.empty()) {
			complete = true;
			break;
		}
		lines.push_back(line);
		line.clear();
	}
	return lines;
}

} // namespace

// The call data from the header lines of a call of dmodem-ari.
Json parse_ari_header(const std::vector<std::string> &lines)
{
	Json info = Json::object();
	Json header = Json::object();
	for (const auto &line : lines) {
		size_t eq = line.find('=');
		if (eq == std::string::npos || eq == 0)
			continue;
		header[line.substr(0, eq)] = line.substr(eq + 1);
	}
	std::string mod = header.get("DMODEM_MODULATION").as_string();
	if (!mod.empty())
		info["modulation"] = mcr_name(mod);
	// DMODEM_RATE: "transmit/receive", or one rate for the two
	std::string rate = header.get("DMODEM_RATE").as_string();
	if (!rate.empty()) {
		char *end;
		long tx = strtol(rate.c_str(), &end, 10);
		long rx = *end == '/' ? strtol(end + 1, nullptr, 10) : tx;
		if (tx > 0)
			info["tx_rate"] = tx;
		if (rx > 0) {
			info["rx_rate"] = rx;
			info["connect_rate"] = rx;
			info["connect"] = "CONNECT " + std::to_string(rx);
		}
	}
	std::string prot = header.get("DMODEM_PROTOCOL").as_string();
	if (!prot.empty())
		info["protocol"] = upper(prot);
	std::string comp = header.get("DMODEM_COMPRESSION").as_string();
	if (!comp.empty())
		info["compression"] = upper(comp);
	info["header"] = header;
	return info;
}

// Listen on the address of spec.
AriAgent::AriAgent(const std::string &spec, const std::string &token)
	: Agent(spec, token)
{
	if (spec.compare(0, 6, "ari://") != 0)
		throw std::runtime_error("not an ari:// address: " + spec);
	name_ = "dmodem";
	std::string addr = spec.substr(6);
	if (!addr.empty() && addr[0] == '/') {
		// ari:///path: a Unix socket (mode = unix)
		path_ = addr;
		srv_ = unix_listen(path_);
		return;
	}
	int port = 0;
	split_host_port(addr, "127.0.0.1", host_, port);
	srv_ = tcp_listen(host_, port);
}

// Stop the listen socket, and remove the file of a Unix socket.
AriAgent::~AriAgent()
{
	sock_close(srv_);
	if (!path_.empty())
		remove(path_.c_str());
}

// The address of the listen socket.
std::string AriAgent::call_address() const
{
	if (!path_.empty())
		return path_;
	return host_ + ":" + std::to_string(tcp_local_port(srv_));
}

// The port of the calls.
std::unique_ptr<Port> AriAgent::open()
{
	return std::unique_ptr<Port>(new CallPort());
}

// The CallPort of the Modem.
CallPort &AriAgent::calls()
{
	// (open() made the port of the Modem)
	return static_cast<CallPort &>(modem().port());
}

// Wait up to timeout seconds for a call, and read its header.
Json AriAgent::answer(double timeout)
{
	Modem &m = modem();
	if (calls().detach())
		m.note('#', "the last call closed");
	m.note('#', "wait for a call from dmodem-ari on " + call_address());
	Json r = Json::object();
	r["lines"] = Json::array();
	r["info"] = Json::object();
	if (!sock_wait(srv_, timeout)) {
		r["final"] = "NO RING";
		m.note('#', "no call");
		return r;
	}
	std::string peer;
	sock_t s = tcp_accept(srv_, peer);
	m.note('#', "call from " + peer);
	bool complete = false;
	std::vector<std::string> lines;
	try {
		// (dmodem-ari sends the header immediately)
		lines = read_header(s, now() + 5, complete);
	} catch (const std::exception &) {
		sock_close(s);
		throw;
	}
	for (const auto &l : lines)
		m.note('>', l);
	if (!complete)
		m.note('#', "no complete header: set header = yes in the "
			    "profile of dmodem-ari");
	calls().attach(s);
	Json info = parse_ari_header(lines);
	r["final"] = info.get("connect").as_string("CONNECT");
	r["lines"] = Json(lines);
	r["info"] = info;
	return r;
}

// End the call, and discard the calls that wait.
Json AriAgent::hangup()
{
	Modem &m = modem();
	Json r = Json::object();
	bool ended = calls().ended();
	if (calls().detach()) {
		m.note('#', ended ? "the call ended (dmodem-ari closed it)"
				  : "hang up: close the call");
		r["final"] = ended ? "NO CARRIER" : "OK";
	} else {
		r["final"] = "OK";
	}
	// (a call of an earlier case that came too late)
	while (sock_wait(srv_, 0)) {
		std::string peer;
		sock_close(tcp_accept(srv_, peer));
		m.note('#', "discard a late call from " + peer);
	}
	return r;
}

// Obey one request.
Json AriAgent::handle(const Json &req)
{
	std::string op = req.get("op").as_string();
	if (op == "hello") {
		Json r = Agent::handle(req);
		r["end"] = "dmodem-ari";
		r["call_address"] = call_address();
		return r;
	}
	if (op == "at" || op == "dial")
		throw std::invalid_argument(
			op + ": the dmodem-ari end has no AT command port");
	if (op == "answer") {
		const Json &t = req.get("timeout");
		if (!t.is_number())
			throw std::invalid_argument("no argument timeout");
		return answer(t.as_number());
	}
	if (op == "hangup")
		return hangup();
	if (op == "flush") {
		if (calls().in_call())
			modem().flush();
		return Json::object();
	}
	if (op == "recv") {
		Json r = Agent::handle(req);
		if (calls().ended() && r.get("status").as_string() != "ok")
			r["status"] = "no carrier";
		return r;
	}
	return Agent::handle(req);
}

// The agent for spec.
std::unique_ptr<Agent> make_agent(const std::string &spec,
				  const std::string &token)
{
	if (spec.compare(0, 6, "ari://") == 0)
		return std::unique_ptr<Agent>(new AriAgent(spec, token));
	return std::unique_ptr<Agent>(new Agent(spec, token));
}

} // namespace mtr
