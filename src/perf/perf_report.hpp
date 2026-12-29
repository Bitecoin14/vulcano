// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Turns recorded events into something to read: a page with heatmaps for people, and a short list for AI programs.
#pragma once
#include "perf.hpp"

#include <map>

namespace cad::perf {
// A self-contained HTML page with an activity heatmap, a cost-per-feature heatmap and a table (feature PF-02).
// It loads nothing from the internet.
std::string to_html(const std::vector<Event> &events, std::string_view title, const std::map<std::uint32_t, std::string> &feature_names = {});

// Where the time went, most expensive first (feature PF-04). Work inside other work is only counted once.
struct Cost {
    std::string name;
    double ms = 0;
    int count = 0;
};
struct Summary {
    double total_ms = 0;
    std::vector<Cost> subsystems, features;
};
// How many milliseconds each subsystem was busy in each time slice, as in the page: [subsystem][slice]. The slices follow each other from "from_ns".
std::vector<std::vector<double>> activity(const std::vector<Event> &events, std::uint64_t from_ns, std::uint64_t slice_ns, std::size_t slices);
// The colour for a share from 0 to 1: 0 for nothing, then 1 (light) to 7 (dark).
int heat_level(double share);

Summary summarise(const std::vector<Event> &events, const std::map<std::uint32_t, std::string> &feature_names = {});
} // namespace cad::perf
