// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// options.h - a small parser of long command line options
// (--name value, --name=value, and flags).
#pragma once

#include <string>
#include <vector>

namespace mtr {

class Options {
public:
	// Start the options of the command prog.  about is one line for
	// the usage.
	Options(std::string prog, std::string about);

	// An option with a value, and its default.
	void add(const std::string &name, const std::string &def,
		 const std::string &help);
	// An option that can be given more than one time.
	void add_list(const std::string &name, const std::string &help);
	// An option with no value.  short_name 0: no short form.
	void flag(const std::string &name, char short_name,
		  const std::string &help);

	// Parse the arguments after the command.  Return false if the
	// program must stop (--help, or an error): then exit_code() is the
	// code.
	bool parse(int argc, char **argv);
	// The exit code after parse() returned false.
	int exit_code() const { return code_; }

	// The value of an option.
	std::string get(const std::string &name) const;
	// The value of an option as a number.
	double get_number(const std::string &name) const;
	// The values of a list option.
	std::vector<std::string> get_list(const std::string &name) const;
	// True if a flag was given, or an option was given a value.
	bool is_set(const std::string &name) const;

	// Print the usage on stdout.
	void usage() const;
	// Print an error and the usage line on stderr.  Return 2.
	int usage_error(const std::string &msg) const;

private:
	struct Opt {
		std::string name, def, help;
		char short_name = 0;
		bool is_flag = false, is_list = false, set = false;
		std::vector<std::string> values;
	};
	// The option name, or null.
	Opt *find(const std::string &name);
	// The option name, or null.
	const Opt *find(const std::string &name) const;

	std::string prog_, about_;
	std::vector<Opt> opts_;
	int code_ = 0;
};

} // namespace mtr
