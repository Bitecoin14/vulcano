// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Small helpers for the texts that the user reads.
#pragma once
#include <string>
#include <vector>

namespace cad {

inline std::string quoted(const std::string &s) { return "\"" + s + "\""; }

// " Did you mean "x"?", or nothing if no choice is close.
std::string did_you_mean(const std::string &text, const std::vector<std::string> &choices);

// "a, b and c". Long lists are cut short: "a, b and 7 more".
std::string listed(const std::vector<std::string> &items, std::size_t most = 8);

} // namespace cad
