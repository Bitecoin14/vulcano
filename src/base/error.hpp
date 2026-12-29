// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The exception for everything that the user should be told. Used in the whole program.
#pragma once
#include <stdexcept>

namespace cad {
// Something the user can understand and act on. The text is shown as it is, so it says what is wrong and what would help.
struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};
} // namespace cad
