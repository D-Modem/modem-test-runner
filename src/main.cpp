// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// main.cpp - the commands of mtr (modem-test-runner).
#include "agent.h"
#include "files.h"
#include "runner.h"
#include "version.h"

#include <cstdio>
#include <cstring>
#include <exception>
#include <stdexcept>

namespace {

// Print the commands.
void usage()
{
	printf("mtr %s: test D-Modem against a physical modem\n\n"
	       "usage:\n"
	       "  mtr agent --port COM3 [--listen 0.0.0.0:7356] [--token T]\n"
	       "        on the machine of the physical modem\n"
	       "  mtr run --dmodem /dev/ttyDM0 --agent HOST:7356 ...\n"
	       "        on the machine of dmodemd: run the test matrix\n"
	       "  mtr defaults DIR\n"
	       "        write the built-in profiles.json and matrix.json "
	       "to DIR\n"
	       "  mtr version\n\n"
	       "'mtr <command> --help' gives the options of a command.\n",
	       MTR_VERSION);
}

// The "defaults" command: write the built-in files to a folder.
int defaults_main(int argc, char **argv)
{
	if (argc != 1 || argv[0][0] == '-') {
		fprintf(stderr, "usage: mtr defaults DIR\n");
		return 2;
	}
	try {
		if (!mtr::make_dirs(argv[0]))
			throw std::runtime_error(std::string("cannot make ") +
						 argv[0]);
		mtr::write_file(mtr::path_join(argv[0], "profiles.json"),
				mtr::default_profiles());
		mtr::write_file(mtr::path_join(argv[0], "matrix.json"),
				mtr::default_matrix());
	} catch (const std::exception &e) {
		fprintf(stderr, "mtr defaults: %s\n", e.what());
		return 1;
	}
	return 0;
}

} // namespace

// Select the command, and run it.
int main(int argc, char **argv)
{
	setvbuf(stdout, nullptr, _IOLBF, 4096);
	if (argc < 2) {
		usage();
		return 2;
	}
	const char *cmd = argv[1];
	if (!strcmp(cmd, "agent"))
		return mtr::agent_main(argc - 2, argv + 2);
	if (!strcmp(cmd, "run"))
		return mtr::run_main(argc - 2, argv + 2);
	if (!strcmp(cmd, "defaults"))
		return defaults_main(argc - 2, argv + 2);
	if (!strcmp(cmd, "version") || !strcmp(cmd, "--version")) {
		printf("mtr %s\n", MTR_VERSION);
		return 0;
	}
	if (!strcmp(cmd, "help") || !strcmp(cmd, "--help") ||
	    !strcmp(cmd, "-h")) {
		usage();
		return 0;
	}
	fprintf(stderr, "mtr: unknown command '%s'\n", cmd);
	usage();
	return 2;
}
