// SPDX-License-Identifier: LGPL-2.1-or-later
//
// STEP files (feature IO-02), the format in which CAD programs exchange solids.
#pragma once
#include "geometry.hpp"

#include <filesystem>
#include <string>

namespace cad::io {

struct StepInfo { // UTF-8; empty values stay empty in the file
    std::string number, title, revision, author;
};

struct StepReport {
    geometry::Measures read_back; // measured on the file, not on the model
    StepInfo info;                // number, title and revision as they were read back
    std::uintmax_t bytes = 0;
};

// Writes the shape as STEP AP242 in mm, reads the file back and compares it with the model. The file only gets its name if
// it is the same; otherwise this throws Error and leaves nothing behind.
StepReport export_step(const geometry::Shape &shape, const std::filesystem::path &path, const StepInfo &info);


// A damaged file can crash the kernel, so this only runs in apps/worker.
// Reads the solids from the content of a STEP file, in mm. Closed surfaces become solids. "notes" says what was repaired or left
// out. Faces are named after their number in the file, such as "import1/face120", so that references survive a kernel update.
geometry::Shape read_step(const std::string &content, const std::string &name, std::vector<std::string> &notes);
bool looks_like_step(const std::string &content);

} // namespace cad::io
