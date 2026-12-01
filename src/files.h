// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 D-Modem Authors
//
// files.h - files and folders, and the built-in profiles and matrix.
#pragma once

#include <string>

namespace mtr {

// The contents of the file path.  Throws std::runtime_error.
std::string read_file(const std::string &path);
// Write text to the file path.  Throws std::runtime_error.
void write_file(const std::string &path, const std::string &text);
// Make the folder path and its parents.  Return false on an error.
bool make_dirs(const std::string &path);
// The path of name in the folder dir.
std::string path_join(const std::string &dir, const std::string &name);

// The built-in profiles (data/profiles.json).
const char *default_profiles();
// The built-in test matrix (data/matrix.json).
const char *default_matrix();

} // namespace mtr
