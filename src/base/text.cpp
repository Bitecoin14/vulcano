// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The closest name is the one that needs the fewest letters added, removed or changed (Levenshtein distance).
#include "text.hpp"

#include <algorithm>

namespace cad {

std::string did_you_mean(const std::string &text, const std::vector<std::string> &choices) {
    std::string best;
    std::size_t least = std::max<std::size_t>(2, text.size() / 3) + 1;
    for (const std::string &c : choices) {
        std::vector<std::size_t> row(c.size() + 1);
        for (std::size_t j = 0; j <= c.size(); ++j) row[j] = j;
        for (std::size_t i = 1; i <= text.size(); ++i) {
            std::size_t diagonal = row[0];
            row[0] = i;
            for (std::size_t j = 1; j <= c.size(); ++j) {
                const std::size_t above = row[j];
                row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + (text[i - 1] != c[j - 1])});
                diagonal = above;
            }
        }
        if (row.back() < least) least = row.back(), best = c;
    }
    return best.empty() ? "" : " Did you mean \"" + best + "\"?";
}

std::string listed(const std::vector<std::string> &items, std::size_t most) {
    const bool cut = items.size() > most;
    const std::size_t shown = cut ? most - 1 : items.size();
    std::string out;
    for (std::size_t i = 0; i < shown; ++i) out += (i == 0 ? "" : i + 1 == shown && !cut ? " and " : ", ") + items[i];
    return cut ? out + " and " + std::to_string(items.size() - shown) + " more" : out;
}

} // namespace cad
