// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// modem.h - the AT dialogue with one modem, the test data stream, and
// the parser of the CONNECT reports.
#pragma once

#include "json.h"
#include "port.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace mtr {

// The seconds since an arbitrary start (a monotonic clock).
double now();

// Wait for the given seconds.
void sleep_seconds(double s);

// The test data: a stream of bytes that the two ends make from the same
// seed.  It has only letters and digits: no flow control character, no
// '+', no CR and no LF.  It is the same stream as the one of the Python
// harness (xorshift32).
class Pattern {
public:
	// Start the stream for seed.
	explicit Pattern(unsigned long seed);
	// Put the next n bytes of the stream in out.
	void take(uint8_t *out, size_t n);
	// The next n bytes of the stream, as a string.
	std::string take(size_t n);

private:
	uint32_t state_;
};

// Read the call data from the result lines of a dial or an answer: the
// V.250 reports (+MCR, +MRR, +ER, +DR), the Rockwell reports (CARRIER,
// PROTOCOL, COMPRESSION) and the CONNECT line.  Each key is present
// only when a line gave it.
Json parse_connect(const std::vector<std::string> &lines);

// The result of a command, a dial or an answer.
struct AtResult {
	std::string final;              // the final line, or "TIMEOUT"
	std::vector<std::string> lines; // the other lines, with no echo
};

class Modem {
public:
	typedef std::function<void(const std::string &)> LogFn;

	// Use port.  name labels the transcript.  log, if set, gets each
	// transcript line.
	Modem(std::unique_ptr<Port> port, std::string name, LogFn log = {});

	// The name of the modem in the transcript.
	const std::string &name() const { return name_; }
	// Change the name of the modem in the transcript.
	void set_name(const std::string &n) { name_ = n; }
	// Change the log function.
	void set_log(LogFn log) { log_ = std::move(log); }
	// The port.
	Port &port() { return *port_; }

	// Add a line to the transcript.  kind is '<' (to the modem), '>'
	// (from the modem) or '#' (a note).
	void note(char kind, const std::string &text);
	// Return the transcript, and start a new one.
	std::vector<std::string> take_transcript();

	// Discard the bytes that wait in the port.
	void flush();
	// Write text to the modem.
	void write_text(const std::string &text);
	// Get the next line that is not empty, without its CR and LF.  Return
	// false at the deadline (a now() value).
	bool read_line(double deadline, std::string &line);
	// Read lines until one starts with one of finals.  echo, if not
	// empty, is the echo of the command, which is ignored one time.
	AtResult wait_final(double timeout, const std::vector<std::string> &finals,
			    std::string echo = std::string());

	// Send the AT command cmd, and wait for its final result.
	AtResult command(const std::string &cmd, double timeout = 5);
	// Send the dial command cmd (ATDT100), and wait for the result.
	AtResult dial(const std::string &cmd, double timeout);
	// Wait for RING, send cmd, and wait for the result.  The final
	// result is "NO RING" if no RING came.
	AtResult answer(double timeout, const std::string &cmd = "ATA");
	// Go to command mode with "+++" and the guard times.  Return true if
	// the modem gave OK.
	bool escape(double guard = 1.2);
	// Stop the call: "+++" and ATH0, or a DTR drop.  Return the final
	// result of ATH0.
	std::string hangup(double guard = 1.2);

	// Send count bytes of the stream for seed.  Return the seconds.
	double send_pattern(unsigned long seed, size_t count);
	// Receive the stream for seed and compare it.  Stop when count
	// bytes came, after timeout seconds, or after idle seconds with no
	// byte.  Return received, errors, first_error, seconds and status.
	Json recv_pattern(unsigned long seed, size_t count, double timeout,
			  double idle);

private:
	std::unique_ptr<Port> port_;
	std::string name_;
	LogFn log_;
	std::string buf_;
	std::vector<std::string> transcript_;
	double t0_;
};

// The final results of an AT command.
const std::vector<std::string> &final_results();
// The results that end a dial or an answer.
const std::vector<std::string> &call_results();

// The text s with the bytes that are not printable as \xNN.
std::string printable(const std::string &s);

} // namespace mtr
