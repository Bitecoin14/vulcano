// SPDX-License-Identifier: LGPL-2.1-or-later
// Imported files, and the stored results in a part file. Only used inside this folder.
#pragma once
#include "document.hpp"

namespace cad {

// Reads the asset of an import again if it or its values changed. Throws Error.
void update_import(Feature &feature, const Json &args);

} // namespace cad
