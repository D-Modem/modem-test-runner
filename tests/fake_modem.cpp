// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// fake_modem.cpp - the fake modem of the tests (fake_modem.h).
#include "fake_modem.h"

#include "modem.h"

#include <cstdio>

namespace mtr {

// Listen on a free port of 127.0.0.1.
FakeModem::FakeModem(long rate, std::string mod, long drop_every)
	: rate_(rate), mod_(std::move(mod)), drop_every_(drop_every),
	  conn_(bad_sock)
{
	srv_ = tcp_listen("127.0.0.1", 0);
	th_ = std::thread([this] { serve(); });
}

// Stop the modem.
FakeModem::~FakeModem()
{
	stop_ = true;
	th_.join();
	sock_close(srv_);
	sock_close(conn_);
}

// Connect the two modems to one line.
void FakeModem::connect(FakeModem &a, FakeModem &b)
{
	a.peer_ = &b;
	b.peer_ = &a;
}

// The port text of the modem.
std::string FakeModem::address() const
{
	char buf[48];
	snprintf(buf, sizeof buf, "tcp://127.0.0.1:%d", tcp_local_port(srv_));
	return buf;
}

// Send text to the DTE.
void FakeModem::out(const std::string &text)
{
	std::lock_guard<std::mutex> g(out_lock_);
	if (conn_ != bad_sock)
		sock_send_all(conn_, text.data(), text.size());
}

// A call from the peer: send RING.
void FakeModem::ring()
{
	{
		std::lock_guard<std::mutex> g(lock_);
		state_ = "ringing";
	}
	out("\r\nRING\r\n");
}

// The result lines of a connection.
std::string FakeModem::connect_text() const
{
	char buf[160];
	snprintf(buf, sizeof buf,
		 "\r\n+MCR: %s\r\n\r\n+MRR: %ld\r\n\r\n+ER: LAPM\r\n"
		 "\r\nCONNECT %ld\r\n",
		 mod_.c_str(), rate_, rate_);
	return buf;
}

// Send the data of the call to the peer, with the line errors.
void FakeModem::forward(const std::string &data)
{
	std::string d = data;
	if (drop_every_ > 0)
		for (auto &c : d)
			if (++sent_ % drop_every_ == 0)
				c = char(c ^ 1);
	peer_->out(d);
}

// Obey one AT command.
void FakeModem::command(const std::string &cmd)
{
	if (cmd.empty())
		return;
	if (cmd.compare(0, 3, "ATD") == 0) {
		{
			std::lock_guard<std::mutex> g(lock_);
			state_ = "dialing";
		}
		peer_->ring();
		return;
	}
	if (cmd == "ATA") {
		bool ringing;
		{
			std::lock_guard<std::mutex> g(lock_);
			ringing = state_ == "ringing";
		}
		if (!ringing) {
			out("\r\nNO CARRIER\r\n");
			return;
		}
		sleep_seconds(0.3);
		for (FakeModem *m : {this, peer_}) {
			{
				std::lock_guard<std::mutex> g(m->lock_);
				m->state_ = "data";
			}
			m->out(m->connect_text());
		}
		return;
	}
	if (cmd.compare(0, 3, "ATH") == 0 ||
	    cmd.find("ATH") != std::string::npos) {
		std::string was, peer_was;
		{
			std::lock_guard<std::mutex> g(lock_);
			was = state_;
			state_ = "command";
		}
		bool in_call = was == "data" || was == "online";
		{
			std::lock_guard<std::mutex> g(peer_->lock_);
			peer_was = peer_->state_;
			if (in_call)
				peer_->state_ = "command";
		}
		if (in_call && (peer_was == "data" || peer_was == "online"))
			peer_->out("\r\nNO CARRIER\r\n");
		out("\r\nOK\r\n");
		return;
	}
	if (cmd == "AT&V1") {
		out("\r\nTERMINATION REASON.... LOCAL REQUEST\r\n\r\nOK\r\n");
		return;
	}
	if (cmd == "AT+MS=K56") {
		out("\r\nERROR\r\n");
		return;
	}
	out("\r\nOK\r\n");
}

// Take one DTE connection and obey it.
void FakeModem::serve()
{
	while (!stop_ && !sock_wait(srv_, 0.1))
		;
	if (stop_)
		return;
	std::string peer;
	sock_t c = tcp_accept(srv_, peer);
	{
		std::lock_guard<std::mutex> g(out_lock_);
		conn_ = c;
	}
	std::string line;
	double last = now();
	while (!stop_) {
		if (!sock_wait(c, 0.1))
			continue;
		char buf[4096];
		size_t n;
		try {
			n = sock_recv(c, buf, sizeof buf);
		} catch (...) {
			return;
		}
		if (n == 0)
			return;
		std::string data(buf, n);
		double t = now(), quiet = t - last;
		last = t;
		std::string state;
		{
			std::lock_guard<std::mutex> g(lock_);
			state = state_;
		}
		if (state == "data") {
			if (data == "+++" && quiet > 0.8) {
				sleep_seconds(1.0);
				{
					std::lock_guard<std::mutex> g(lock_);
					state_ = "online";
				}
				out("\r\nOK\r\n");
				continue;
			}
			forward(data);
			continue;
		}
		line += data;
		size_t cr;
		while ((cr = line.find('\r')) != std::string::npos) {
			std::string cmd = line.substr(0, cr);
			line.erase(0, cr + 1);
			size_t a = cmd.find_first_not_of(" \n");
			cmd = a == std::string::npos ? "" : cmd.substr(a);
			for (auto &ch : cmd)
				if (ch >= 'a' && ch <= 'z')
					ch = char(ch - 'a' + 'A');
			command(cmd);
		}
	}
}

} // namespace mtr
