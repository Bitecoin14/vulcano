// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Reading and writing whole files. Names are UTF-8 in texts, and std::filesystem::path everywhere else.
#pragma once
#include <filesystem>
#include <functional>
#include <string>

namespace cad {

// Writes a new file completely, then puts it in place of the old one. "check" gets the content of the finished file first; if it
// throws, the old file stays.
void write_safely(const std::filesystem::path &path, const std::string &content, bool keep_backup, const std::function<void(const std::string &)> &check = {});
std::string read_file(const std::filesystem::path &path);
std::string to_utf8(const std::filesystem::path &path);
std::filesystem::path from_utf8(const std::string &text);

} // namespace cad
