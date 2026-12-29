// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Bytes as text (Base64), so that a file can stand inside JSON.
#pragma once
#include <string>

namespace cad {
// Any bytes as plain text, for files inside JSON (RFC 4648).
std::string to_base64(const std::string &bytes);
std::string from_base64(const std::string &text); // throws Error if it is damaged
} // namespace cad
