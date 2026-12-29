// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Values with units, such as "2 * height + 5 mm" (feature DC-03). Lengths are kept in mm and angles in radians.
#pragma once
#include <functional>
#include <set>
#include <string>
#include <string_view>

namespace cad {

struct Quantity {
    double value = 0;
    int length = 0; // power of the length: 1 for mm, 2 for mm2
    int angle = 0;
};

using ParameterLookup = std::function<Quantity(const std::string &name)>; // throws Error if there is none

// Throws Error with the position of the problem.
Quantity evaluate(std::string_view text, const ParameterLookup &lookup);
std::set<std::string> names_used(std::string_view text);

// Checks the unit. A plain number counts as mm for a length and as degrees for an angle.
double to_length(const Quantity &q, std::string_view what);
double to_angle(const Quantity &q, std::string_view what);
double to_number(const Quantity &q, std::string_view what);

// Letters, digits and "_", not starting with a digit, and not a unit or function.
bool is_valid_name(std::string_view name);

std::string format(double value); // the shortest text that gives the same number again

} // namespace cad
