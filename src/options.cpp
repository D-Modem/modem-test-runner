// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// options.cpp - the command line parser (options.h).
#include "options.h"

#include <cstdio>
#include <cstdlib>

namespace mtr {

// Start the options of the command prog.
Options::Options(std::string prog, std::string about)
	: prog_(std::move(prog)), about_(std::move(about))
{
	flag("help", 'h', "print this text, and stop");
}

// An option with a value, and its default.
void Options::add(const std::string &name, const std::string &def,
		  const std::string &help)
{
	Opt o;
	o.name = name;
	o.def = def;
	o.help = help;
	opts_.push_back(o);
}

// An option that can be given more than one time.
void Options::add_list(const std::string &name, const std::string &help)
{
	Opt o;
	o.name = name;
	o.help = help;
	o.is_list = true;
	opts_.push_back(o);
}

// An option with no value.
void Options::flag(const std::string &name, char short_name,
		   const std::string &help)
{
	Opt o;
	o.name = name;
	o.help = help;
	o.short_name = short_name;
	o.is_flag = true;
	opts_.push_back(o);
}

// The option name, or null.
Options::Opt *Options::find(const std::string &name)
{
	for (auto &o : opts_)
		if (o.name == name)
			return &o;
	return nullptr;
}

// The option name, or null.
const Options::Opt *Options::find(const std::string &name) const
{
	for (const auto &o : opts_)
		if (o.name == name)
			return &o;
	return nullptr;
}

// Parse the arguments after the command.
bool Options::parse(int argc, char **argv)
{
	for (int i = 0; i < argc; i++) {
		std::string a = argv[i];
		Opt *o = nullptr;
		std::string value;
		bool has_value = false;
		if (a.size() == 2 && a[0] == '-' && a[1] != '-') {
			for (auto &x : opts_)
				if (x.short_name == a[1])
					o = &x;
		} else if (a.compare(0, 2, "--") == 0) {
			std::string name = a.substr(2);
			size_t eq = name.find('=');
			if (eq != std::string::npos) {
				value = name.substr(eq + 1);
				name = name.substr(0, eq);
				has_value = true;
			}
			o = find(name);
		}
		if (!o) {
			code_ = usage_error("unknown argument '" + a + "'");
			return false;
		}
		if (o->is_flag) {
			o->set = true;
			if (o->name == "help") {
				usage();
				code_ = 0;
				return false;
			}
			continue;
		}
		if (!has_value) {
			if (i + 1 >= argc) {
				code_ = usage_error("--" + o->name +
						    " needs a value");
				return false;
			}
			value = argv[++i];
		}
		o->set = true;
		o->values.push_back(value);
	}
	return true;
}

// The value of an option.
std::string Options::get(const std::string &name) const
{
	const Opt *o = find(name);
	if (!o)
		return std::string();
	return o->values.empty() ? o->def : o->values.back();
}

// The value of an option as a number.
double Options::get_number(const std::string &name) const
{
	return strtod(get(name).c_str(), nullptr);
}

// The values of a list option.
std::vector<std::string> Options::get_list(const std::string &name) const
{
	const Opt *o = find(name);
	return o ? o->values : std::vector<std::string>();
}

// True if a flag was given, or an option was given a value.
bool Options::is_set(const std::string &name) const
{
	const Opt *o = find(name);
	return o && o->set;
}

// Print the usage on stdout.
void Options::usage() const
{
	printf("usage: %s [options]\n\n%s\n\noptions:\n", prog_.c_str(),
	       about_.c_str());
	for (const auto &o : opts_) {
		std::string head = "  --" + o.name;
		if (o.short_name)
			head = std::string("  -") + o.short_name + ", --" + o.name;
		if (!o.is_flag)
			head += " <value>";
		printf("%s\n      %s", head.c_str(), o.help.c_str());
		if (!o.def.empty())
			printf(" (default %s)", o.def.c_str());
		if (o.is_list)
			printf(" (you can give it more than one time)");
		printf("\n");
	}
}

// Print an error and the usage line on stderr.
int Options::usage_error(const std::string &msg) const
{
	fprintf(stderr, "%s: %s\n(%s --help gives the options)\n",
		prog_.c_str(), msg.c_str(), prog_.c_str());
	return 2;
}

} // namespace mtr
