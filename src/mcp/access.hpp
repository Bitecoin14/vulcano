// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The permissions of an AI program.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace cad::mcp {

enum class Mode {
    ReadOnly, // look, measure and try things out, but change nothing
    Ask,      // the user approves every change and every file that is written
    Automatic
};

// What an AI client may do (feature AI-07). Only files inside these folders can be read or written.
class Access {
public:
    Access(Mode mode, const std::vector<std::filesystem::path> &folders); // throws Error if a folder doesn't exist
    Mode mode() const { return mode_; }
    const std::vector<std::filesystem::path> &folders() const { return folders_; }

    // The real place of a file, after following links and "..". Relative names start in the first folder. Throws Error if it lies
    // elsewhere or the name is not a plain file name.
    std::filesystem::path check(const std::string &file) const;

private:
    Mode mode_;
    std::vector<std::filesystem::path> folders_;
};

} // namespace cad::mcp
