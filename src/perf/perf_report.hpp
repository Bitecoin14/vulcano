// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "perf.hpp"

#include <map>

namespace cad::perf {
// A self-contained HTML page with an activity heatmap, a cost-per-feature heatmap and a table (feature PF-02).
// It loads nothing from the internet.
std::string to_html(const std::vector<Event> &events, std::string_view title, const std::map<std::uint32_t, std::string> &feature_names = {});
} // namespace cad::perf
