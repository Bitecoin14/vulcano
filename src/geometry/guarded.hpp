// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Calls into the kernel that can fail go through this, so that everybody else only has to know cad::Error.
#pragma once
#include "error.hpp"

#include <string>

#include <Standard_Failure.hxx>

namespace cad::geometry {
// Runs kernel code and turns its exceptions into a text for the user.
template <class F> auto guarded(const char *what, F &&run) {
    try {
        return run();
    } catch (const Standard_Failure &failure) {
        throw Error(std::string(what) + " failed in the geometry kernel: " + failure.what());
    }
}
} // namespace cad::geometry
