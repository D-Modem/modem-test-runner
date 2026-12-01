// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// files.cpp - files and folders (files.h).
#include "files.h"

#include <cerrno>
#include <cstdio>
#include <stdexcept>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#endif

namespace mtr {

// The contents of the file path.
std::string read_file(const std::string &path)
{
	FILE *f = fopen(path.c_str(), "rb");
	if (!f)
		throw std::runtime_error("cannot read " + path);
	std::string out;
	char buf[8192];
	size_t n;
	while ((n = fread(buf, 1, sizeof buf, f)) > 0)
		out.append(buf, n);
	fclose(f);
	return out;
}

// Write text to the file path.
void write_file(const std::string &path, const std::string &text)
{
	FILE *f = fopen(path.c_str(), "wb");
	if (!f)
		throw std::runtime_error("cannot write " + path);
	bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
	ok = fclose(f) == 0 && ok;
	if (!ok)
		throw std::runtime_error("cannot write " + path);
}

namespace {

// Make one folder.  Return true if it is there after the call.
bool make_dir(const std::string &path)
{
#ifdef _WIN32
	int r = _mkdir(path.c_str());
#else
	int r = mkdir(path.c_str(), 0777);
#endif
	if (r == 0 || errno == EEXIST)
		return true;
	struct stat st;
	return stat(path.c_str(), &st) == 0 && (st.st_mode & S_IFDIR);
}

} // namespace

// Make the folder path and its parents.
bool make_dirs(const std::string &path)
{
	for (size_t i = 1; i <= path.size(); i++) {
		if (i == path.size() || path[i] == '/' || path[i] == '\\') {
			std::string part = path.substr(0, i);
			if (part.size() == 2 && part[1] == ':')
				continue;
			if (!make_dir(part))
				return false;
		}
	}
	return true;
}

// The path of name in the folder dir.
std::string path_join(const std::string &dir, const std::string &name)
{
	if (dir.empty())
		return name;
	char last = dir.back();
	if (last == '/' || last == '\\')
		return dir + name;
#ifdef _WIN32
	return dir + "\\" + name;
#else
	return dir + "/" + name;
#endif
}

} // namespace mtr
