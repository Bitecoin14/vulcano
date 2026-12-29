// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Which standards a document follows. The data comes from the folder standards.
#pragma once
#include "definitions.hpp"

#include <map>

namespace cad {

// The standards a document follows, with their editions (feature ST-01). A document keeps the editions it was made with until
// someone chooses to change them. The editions come from standards/iso/pack.json, never from the code.
struct Standards {
    std::string profile, pack;                   // "ISO", and the version of the pack
    std::map<std::string, std::string> editions; // "ISO 128-1" -> "2020"
};
const Standards &current_standards();

// Such as "ISO 2768:2026 instead of 1989": editions in the program that differ from those of the document.
std::vector<std::string> other_editions(const Standards &document);

Json to_json(const Standards &standards);
Standards standards_from_json(const Json &json);

} // namespace cad
