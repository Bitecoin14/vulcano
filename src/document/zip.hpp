// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Zip archives in memory. Our files are zip archives, so that everybody can look inside with ordinary programs.
#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace cad {

// The same entries always give the same bytes: no times, no computer names.
std::string zip(const std::vector<std::pair<std::string, std::string>> &entries); // name, content

// Throws Error if the archive is damaged, too large when unpacked, or contains names that point outside of it.
std::map<std::string, std::string> unzip(const std::string &archive);

} // namespace cad
