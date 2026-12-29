// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Reads the standards pack, which CMake has made a part of the program, and compares its editions with those of a document.
#include "standards.hpp"

#include "error.hpp"

namespace cad {

extern const char *const kIsoPack;

const Standards &current_standards() {
    static const Standards standards = [] {
        const Json pack = Json::parse(kIsoPack);
        Standards out{"ISO", pack.at("version").get<std::string>(), {}};
        for (const Json &s : pack.at("standards")) out.editions[s.at("standard").get<std::string>()] = s.at("edition").get<std::string>();
        return out;
    }();
    return standards;
}

std::vector<std::string> other_editions(const Standards &document) {
    std::vector<std::string> out;
    for (const auto &[name, edition] : current_standards().editions)
        if (const auto it = document.editions.find(name); it != document.editions.end() && it->second != edition) out.push_back(name + ":" + edition + " instead of " + it->second);
    return out;
}

Json to_json(const Standards &standards) { return {{"profile", standards.profile}, {"pack", standards.pack}, {"editions", standards.editions}}; }

Standards standards_from_json(const Json &json) {
    Standards out{json.at("profile").get<std::string>(), json.at("pack").get<std::string>(), json.at("editions").get<std::map<std::string, std::string>>()};
    if (out.profile != "ISO") throw Error("This document follows the standards profile \"" + out.profile + "\", which this program doesn't know.");
    return out;
}

} // namespace cad
