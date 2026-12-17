// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// runner.h - the test runner: D-Modem calls the physical modem, and the
// physical modem calls D-Modem, for each case of the test matrix.
#pragma once

#include "agent.h"
#include "json.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace mtr {

// One end of the test: a modem that obeys the requests of the agent
// protocol.
class End {
public:
	// Close the end.
	virtual ~End() = default;
	// Obey the request op with the arguments args.  Return the reply.
	// Throws std::runtime_error if the request failed.
	virtual Json call(const std::string &op, Json args = Json::object()) = 0;
};

// A modem on a port of this machine, or a dmodem-ari server end on this
// machine (ari://host:port).
class LocalEnd : public End {
public:
	// Use the port port_spec (make_agent()).  name labels the
	// transcript.
	LocalEnd(const std::string &port_spec, const std::string &name,
		 Modem::LogFn log = {});
	// Obey the request op with the arguments args.
	Json call(const std::string &op, Json args = Json::object()) override;

private:
	std::unique_ptr<Agent> agent_;
	std::string name_;
};

// A modem behind an agent on a different machine.
class RemoteEnd : public End {
public:
	// Connect to the agent at address ("host:port") and send hello.
	RemoteEnd(const std::string &address, const std::string &name,
		  const std::string &token);
	// Close the connection.  The agent keeps the port open.
	~RemoteEnd() override;
	// Send the request op with the arguments args, and wait for the
	// reply.
	Json call(const std::string &op, Json args = Json::object()) override;
	// The reply to hello.
	const Json &hello() const { return hello_; }

private:
	sock_t s_;
	std::string name_, buf_;
	long next_id_ = 1;
	Json hello_;
};

// The settings of a run (the options of "mtr run").
struct RunSettings {
	std::string dial_dmodem; // the number that the physical modem dials
	std::string dial_hw;     // what D-Modem dials to get to the modem
	long bytes = 20000;      // test data in each direction
	double dial_timeout = 90;
	double idle = 20;
	double pause = 5;
};

class Runner {
public:
	// Keep the two ends, their profiles and the settings.
	Runner(End &dm, End &hw, Json dm_profile, Json hw_profile,
	       RunSettings settings);

	// Send the probe commands of each profile.  Return the answers.
	Json probe();
	// Run one case.  Return its result.
	Json run_case(const Json &c, int run);

private:
	// Make sure that the modem is in command mode.
	// An end with no AT command port: end a call that stayed open.
	void make_ready(End &end, const Json &profile);
	// Send the init commands, the commands of mode and the extra
	// commands.  Return the commands that did not give OK.
	Json setup(End &end, const Json &profile, const std::string &mode,
		   const Json &extra);
	// Send count bytes from sender to receiver.
	Json transfer(End &sender, End &receiver, unsigned long seed,
		      long count, long rate);
	// Send the test data in the two directions.
	void data_phase(Json &res, const Json &c);
	// Stop the call on the two ends.
	void stop_call(Json &res);
	// Read the call statistics of the two ends.
	void diagnostics(Json &res);
	// Return "pass" or "fail", and put the reasons in res.
	std::string verdict(Json &res, const Json &c, bool connected);
	// The number of bytes of the case.
	long case_bytes(const Json &c) const;

	End &dm_, &hw_;
	Json dm_profile_, hw_profile_;
	RunSettings s_;
};

// The summary table of the results, as Markdown.
std::string summary_markdown(const Json &results, const Json &meta);

// The cases of the matrix that the names (with * and ?) and the modes
// select.  An empty list selects all.
Json select_cases(const Json &matrix, const std::vector<std::string> &names,
		  const std::vector<std::string> &modes);

// True if text matches the pattern (* and ?).
bool wildcard_match(const char *pattern, const char *text);

// All the settings of a run (the options of "mtr run", or the GUI).
struct RunConfig {
	std::string dmodem;  // the port of D-Modem, or ari://host:port
	std::string dmodem_agent; // host:port of the agent of D-Modem, or ""
	std::string agent;   // host:port of the agent, or ""
	std::string hw_port; // the port of a local physical modem, or ""
	std::string token;
	std::string hw_profile = "conexant-hcf";
	std::string dmodem_profile = "dmodem";
	std::string profiles_path; // "" for the built-in profiles
	std::string matrix_path;   // "" for the built-in matrix
	std::vector<std::string> cases; // name patterns; empty: all
	std::vector<std::string> modes; // modes; empty: all
	long repeat = 1;
	std::string out; // the output folder; "" for mtr-<date>-<time>
	bool probe = false;
	RunSettings settings;
};

// The functions that see a run.  Each one can be empty.  They are
// called in the thread of run_matrix().
struct RunEvents {
	// A line of progress, or "error: <text>".
	std::function<void(const std::string &)> log;
	// A line of the transcript of a local modem.
	Modem::LogFn transcript;
	// A case starts.
	std::function<void(const Json &c, int run)> case_start;
	// A case ended, with its result.
	std::function<void(const Json &result)> case_done;
	// The summary table, and the output folder.
	std::function<void(const std::string &text, const std::string &out)>
		summary;
	// True if the run must stop before the next case.
	std::function<bool()> stop;
};

// The profiles and the matrix of cfg (the files, or the built-in ones).
// Throws std::runtime_error.
void load_files(const RunConfig &cfg, Json &profiles, Json &matrix);

// True if the profile has an AT command port.  A profile with
// "at": false (dmodem-ari) can only answer, and gets no AT commands.
bool profile_has_at(const Json &profile);

// The name of the D-Modem profile of cfg.  An ari:// end with the
// default profile "dmodem" uses "dmodem-ari".
std::string dmodem_profile_name(const RunConfig &cfg);

// An error text if cfg cannot run the cases, or "".
std::string check_config(const RunConfig &cfg, const Json &profiles,
			 const Json &cases);

// Run the selected cases of cfg (or the probe), and write the files.
// Return the exit code: 0 if all the runs passed.
int run_matrix(const RunConfig &cfg, const RunEvents &ev);

// The "run" command.  Return the exit code.
int run_main(int argc, char **argv);

} // namespace mtr
