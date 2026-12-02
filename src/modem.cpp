// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// modem.cpp - the AT dialogue, the test data and the CONNECT parser
// (modem.h).
#include "modem.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace mtr {

// The seconds since an arbitrary start (a monotonic clock).
double now()
{
	using namespace std::chrono;
	return duration<double>(steady_clock::now().time_since_epoch())
		.count();
}

// Wait for the given seconds.
void sleep_seconds(double s)
{
	if (s > 0)
		std::this_thread::sleep_for(std::chrono::microseconds(
			(long long)(s * 1e6)));
}

// The final results of an AT command.
const std::vector<std::string> &final_results()
{
	static const std::vector<std::string> v = {
		"OK", "ERROR", "NO CARRIER", "BUSY", "NO DIALTONE",
		"NO DIAL TONE", "NO ANSWER", "DELAYED", "BLACKLISTED"};
	return v;
}

// The results that end a dial or an answer.
const std::vector<std::string> &call_results()
{
	static std::vector<std::string> v;
	if (v.empty()) {
		v.push_back("CONNECT");
		for (const auto &f : final_results())
			v.push_back(f);
	}
	return v;
}

// The text s with the bytes that are not printable as \xNN.
std::string printable(const std::string &s)
{
	std::string out;
	for (unsigned char c : s) {
		if (c == '\r')
			out += "\\r";
		else if (c == '\n')
			out += "\\n";
		else if (c < 0x20 || c > 0x7E) {
			char buf[8];
			snprintf(buf, sizeof buf, "\\x%02x", c);
			out += buf;
		} else
			out += char(c);
	}
	return out;
}

// Start the stream for seed.
Pattern::Pattern(unsigned long seed)
{
	uint64_t s = (uint64_t(seed) * 2654435761ull + 0x9E3779B9ull) &
		     0xFFFFFFFFull;
	state_ = s ? uint32_t(s) : 1;
}

// Put the next n bytes of the stream in out.
void Pattern::take(uint8_t *out, size_t n)
{
	static const char alphabet[] =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
	uint32_t s = state_;
	for (size_t i = 0; i < n; i++) {
		s ^= s << 13;
		s ^= s >> 17;
		s ^= s << 5;
		out[i] = uint8_t(alphabet[s % 62]);
	}
	state_ = s;
}

// The next n bytes of the stream, as a string.
std::string Pattern::take(size_t n)
{
	std::string s(n, '\0');
	take((uint8_t *)&s[0], n);
	return s;
}

namespace {

// True if line starts with prefix.
bool starts(const std::string &line, const char *prefix)
{
	return line.compare(0, strlen(prefix), prefix) == 0;
}

// The text after prefix and the spaces after it.
std::string after(const std::string &line, size_t n)
{
	while (n < line.size() && line[n] == ' ')
		n++;
	std::string v = line.substr(n);
	while (!v.empty() && v.back() == ' ')
		v.pop_back();
	return v;
}

// The text in upper case.
std::string upper(std::string s)
{
	for (auto &c : s)
		if (c >= 'a' && c <= 'z')
			c = char(c - 'a' + 'A');
	return s;
}

// The leading digits of s as a number, or -1.  end gets the position
// after the digits.
long digits(const std::string &s, size_t pos, size_t &end)
{
	end = pos;
	while (end < s.size() && s[end] >= '0' && s[end] <= '9')
		end++;
	if (end == pos)
		return -1;
	return strtol(s.substr(pos, end - pos).c_str(), nullptr, 10);
}

// True if line is the result word, or the word and more text.
bool is_result(const std::string &line, const std::string &word)
{
	if (line.compare(0, word.size(), word) != 0)
		return false;
	if (line.size() == word.size() || word == "CONNECT")
		return true;
	char c = line[word.size()];
	return c == ' ' || c == '/';
}

} // namespace

// Read the call data from the result lines of a dial or an answer.
Json parse_connect(const std::vector<std::string> &lines)
{
	Json info = Json::object();
	for (const auto &line : lines) {
		size_t e;
		if (starts(line, "+MCR:")) {
			info["modulation"] = upper(after(line, 5));
		} else if (starts(line, "+MRR:")) {
			std::string v = after(line, 5);
			long r = digits(v, 0, e);
			if (r >= 0)
				info["rx_rate"] = r;
			size_t c = v.find(',', e);
			if (c != std::string::npos) {
				std::string t = after(v, c + 1);
				long r2 = digits(t, 0, e);
				if (r2 >= 0)
					info["tx_rate"] = r2;
			}
		} else if (starts(line, "+ER:")) {
			info["protocol"] = upper(after(line, 4));
		} else if (starts(line, "+DR:")) {
			info["compression"] = upper(after(line, 4));
		} else if (starts(line, "CARRIER ")) {
			long r = digits(after(line, 8), 0, e);
			if (r >= 0 && !info.has("carrier"))
				info["carrier"] = r;
		} else if (starts(line, "PROTOCOL:")) {
			if (!info.has("protocol"))
				info["protocol"] = upper(after(line, 9));
		} else if (starts(line, "COMPRESSION:")) {
			if (!info.has("compression"))
				info["compression"] = upper(after(line, 12));
		} else if (starts(line, "CONNECT")) {
			info["connect"] = line;
			std::string v = after(line, 7);
			long r = digits(v, 0, e);
			if (r >= 0) {
				info["connect_rate"] = r;
				size_t k = e;
				while (k < v.size() && v[k] == ' ')
					k++;
				if (k < v.size() && v[k] == '/') {
					size_t e2;
					std::string t = after(v, k + 1);
					long r2 = digits(t, 0, e2);
					if (r2 >= 0)
						info["connect_rate2"] = r2;
				}
			}
		}
	}
	return info;
}

// Use port.
Modem::Modem(std::unique_ptr<Port> port, std::string name, LogFn log)
	: port_(std::move(port)), name_(std::move(name)), log_(std::move(log)),
	  t0_(now())
{
}

// Add a line to the transcript.
void Modem::note(char kind, const std::string &text)
{
	char stamp[32];
	snprintf(stamp, sizeof stamp, "%9.3f ", now() - t0_);
	std::string entry = stamp + name_ + " " + kind + " " + text;
	transcript_.push_back(entry);
	if (log_)
		log_(entry);
}

// Return the transcript, and start a new one.
std::vector<std::string> Modem::take_transcript()
{
	std::vector<std::string> out;
	out.swap(transcript_);
	return out;
}

// Discard the bytes that wait in the port.
void Modem::flush()
{
	buf_.clear();
	uint8_t tmp[4096];
	while (size_t n = port_->read(tmp, sizeof tmp, 0.05))
		note('>', "'" + printable(std::string((char *)tmp, n)) + "'");
}

// Write text to the modem.
void Modem::write_text(const std::string &text)
{
	note('<', "'" + printable(text) + "'");
	port_->write((const uint8_t *)text.data(), text.size());
}

// Get the next line that is not empty.
bool Modem::read_line(double deadline, std::string &line)
{
	while (true) {
		size_t k = buf_.find_first_of("\r\n");
		if (k != std::string::npos) {
			std::string raw = buf_.substr(0, k);
			buf_.erase(0, k + 1);
			size_t a = raw.find_first_not_of(" \t");
			if (a == std::string::npos)
				continue;
			size_t b = raw.find_last_not_of(" \t");
			line = raw.substr(a, b - a + 1);
			note('>', printable(line));
			return true;
		}
		double left = deadline - now();
		if (left <= 0)
			return false;
		uint8_t tmp[4096];
		size_t n = port_->read(tmp, sizeof tmp, left < 0.5 ? left : 0.5);
		buf_.append((const char *)tmp, n);
	}
}

// Read lines until one starts with one of finals.
AtResult Modem::wait_final(double timeout,
			   const std::vector<std::string> &finals,
			   std::string echo)
{
	double deadline = now() + timeout;
	AtResult r;
	std::string line;
	while (true) {
		if (!read_line(deadline, line)) {
			r.final = "TIMEOUT";
			return r;
		}
		if (!echo.empty() && line == echo) {
			echo.clear();
			continue;
		}
		for (const auto &w : finals)
			if (is_result(line, w)) {
				r.final = line;
				return r;
			}
		if (line.compare(0, 10, "+CME ERROR") == 0) {
			r.final = line;
			return r;
		}
		r.lines.push_back(line);
	}
}

// Send the AT command cmd, and wait for its final result.
AtResult Modem::command(const std::string &cmd, double timeout)
{
	flush();
	write_text(cmd + "\r");
	return wait_final(timeout, final_results(), cmd);
}

// Send the dial command cmd, and wait for the result.
AtResult Modem::dial(const std::string &cmd, double timeout)
{
	flush();
	write_text(cmd + "\r");
	return wait_final(timeout, call_results(), cmd);
}

// Wait for RING, send cmd, and wait for the result.
AtResult Modem::answer(double timeout, const std::string &cmd)
{
	double deadline = now() + timeout;
	std::string line;
	while (true) {
		if (!read_line(deadline, line)) {
			AtResult r;
			r.final = "NO RING";
			return r;
		}
		if (line == "RING" || line.compare(0, 5, "RING ") == 0)
			break;
	}
	write_text(cmd + "\r");
	double left = deadline - now();
	return wait_final(left > 5 ? left : 5, call_results(), cmd);
}

// Go to command mode with "+++" and the guard times.
bool Modem::escape(double guard)
{
	sleep_seconds(guard);
	buf_.clear();
	note('<', "'+++'");
	port_->write((const uint8_t *)"+++", 3);
	AtResult r = wait_final(guard + 3.0, final_results());
	return r.final == "OK" || r.final.compare(0, 10, "NO CARRIER") == 0;
}

// Stop the call.
std::string Modem::hangup(double guard)
{
	if (!escape(guard)) {
		note('#', "no OK after +++, DTR drop");
		port_->set_dtr(false);
		sleep_seconds(1.0);
		port_->set_dtr(true);
		sleep_seconds(0.5);
	}
	AtResult r = command("ATH0", 10);
	if (r.final != "OK")
		r = command("ATH0", 10);
	return r.final;
}

// Send count bytes of the stream for seed.
double Modem::send_pattern(unsigned long seed, size_t count)
{
	Pattern pat(seed);
	char msg[64];
	snprintf(msg, sizeof msg, "send %lu bytes, seed %lu",
		 (unsigned long)count, seed);
	note('#', msg);
	double start = now();
	uint8_t chunk[256];
	while (count > 0) {
		size_t n = count < sizeof chunk ? count : sizeof chunk;
		pat.take(chunk, n);
		port_->write(chunk, n);
		count -= n;
	}
	return now() - start;
}

// Receive the stream for seed and compare it.
Json Modem::recv_pattern(unsigned long seed, size_t count, double timeout,
			 double idle)
{
	Pattern pat(seed);
	size_t got = 0, errors = 0;
	long long first_error = -1;
	double first_t = -1, last_t = -1;
	double start = now(), deadline = start + timeout;
	std::string status = "ok";
	std::string tail;
	std::string data = buf_;
	buf_.clear();
	while (got < count) {
		if (data.empty()) {
			double t = now();
			if (t >= deadline) {
				status = "timeout";
				break;
			}
			if (t - (last_t >= 0 ? last_t : start) > idle) {
				status = "idle";
				break;
			}
			uint8_t tmp[4096];
			double w = deadline - t;
			size_t n = port_->read(tmp, sizeof tmp, w < 0.5 ? w : 0.5);
			data.assign((const char *)tmp, n);
			if (data.empty())
				continue;
		}
		if (got == 0) {
			// (the LF after the CONNECT line can wait in the
			// buffer: the stream has no CR or LF)
			size_t k = data.find_first_not_of("\r\n");
			data.erase(0, k == std::string::npos ? data.size() : k);
			if (data.empty())
				continue;
		}
		double t = now();
		if (first_t < 0)
			first_t = t;
		last_t = t;
		if (data.size() > count - got)
			data.resize(count - got);
		std::string want = pat.take(data.size());
		for (size_t k = 0; k < data.size(); k++, got++)
			if (data[k] != want[k]) {
				if (first_error < 0)
					first_error = (long long)got;
				errors++;
			}
		tail += data;
		if (tail.size() > 64)
			tail.erase(0, tail.size() - 64);
		data.clear();
	}
	if (tail.find("NO CARRIER") != std::string::npos)
		status = "no carrier";
	Json r = Json::object();
	r["received"] = (unsigned long long)got;
	r["errors"] = (unsigned long long)errors;
	r["first_error"] = first_error < 0 ? Json() : Json(first_error);
	r["seconds"] = first_t >= 0 ? last_t - first_t : 0.0;
	r["status"] = status;
	char msg[96];
	snprintf(msg, sizeof msg, "received %lu of %lu bytes, %lu errors, %s",
		 (unsigned long)got, (unsigned long)count,
		 (unsigned long)errors, status.c_str());
	note('#', msg);
	return r;
}

} // namespace mtr
