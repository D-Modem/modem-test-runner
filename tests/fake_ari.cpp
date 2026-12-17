// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// fake_ari.cpp - the fake dmodem-ari of the tests (fake_ari.h).
#include "fake_ari.h"

#include "modem.h"

#include <cstring>

namespace mtr {

namespace {

// Send text on s.
void send_text(sock_t s, const std::string &text)
{
	sock_send_all(s, text.data(), text.size());
}

} // namespace

// Operate the fake modem at modem_address.
FakeAri::FakeAri(const std::string &modem_address, std::string call_address,
		 std::vector<std::string> header)
	: call_address_(std::move(call_address)), header_(std::move(header))
{
	std::string host;
	int port = 0;
	split_host_port(modem_address.substr(strlen("tcp://")), "127.0.0.1",
			host, port);
	modem_ = tcp_connect(host, port, 5);
	th_ = std::thread([this] { run(); });
}

// Stop.
FakeAri::~FakeAri()
{
	stop_ = true;
	th_.join();
	sock_close(modem_);
}

// Read lines from the modem until one starts with word.
bool FakeAri::wait_for(const std::string &word, double timeout)
{
	double deadline = now() + timeout;
	while (!stop_ && now() < deadline) {
		size_t lf;
		while ((lf = buf_.find('\n')) != std::string::npos) {
			std::string line = buf_.substr(0, lf);
			buf_.erase(0, lf + 1);
			if (line.compare(0, word.size(), word) == 0)
				return true;
		}
		if (!sock_wait(modem_, 0.05))
			continue;
		char tmp[512];
		size_t n = sock_recv(modem_, tmp, sizeof tmp);
		if (n == 0)
			return false;
		buf_.append(tmp, n);
	}
	return false;
}

// Copy the bytes of one call, then hang up the modem.
void FakeAri::bridge()
{
	sock_t call;
	if (!call_address_.empty() && call_address_[0] == '/') {
		call = unix_connect(call_address_);
	} else {
		std::string host;
		int port = 0;
		split_host_port(call_address_, "127.0.0.1", host, port);
		call = tcp_connect(host, port, 5);
	}
	std::string head;
	for (const auto &h : header_)
		head += h + "\n";
	send_text(call, head + "\n");
	buf_.clear();
	char tmp[4096];
	while (!stop_) {
		if (sock_wait(modem_, 0.02)) {
			size_t n = sock_recv(modem_, tmp, sizeof tmp);
			if (n == 0)
				break;
			std::string d(tmp, n);
			if (d.find("NO CARRIER") != std::string::npos)
				break;
			sock_send_all(call, tmp, n);
		}
		if (sock_wait(call, 0.02)) {
			size_t n;
			try {
				n = sock_recv(call, tmp, sizeof tmp);
			} catch (...) {
				n = 0;
			}
			if (n == 0)
				break;
			sock_send_all(modem_, tmp, n);
		}
	}
	sock_close(call);
	// (the escape of the fake modem: a quiet second, then +++)
	sleep_seconds(1.0);
	send_text(modem_, "+++");
	wait_for("OK", 4);
	send_text(modem_, "ATH\r");
	wait_for("OK", 4);
}

// Answer the calls, until stop_.
void FakeAri::run()
{
	try {
		while (!stop_) {
			if (!wait_for("RING", 0.5))
				continue;
			send_text(modem_, "ATA\r");
			if (wait_for("CONNECT", 10))
				bridge();
		}
	} catch (...) {
		// (the fake modem stopped)
	}
}

} // namespace mtr
