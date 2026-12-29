// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Compares real places and not texts, because one file can have many names: links, "..", capital letters, short names on Windows.
// The system itself is asked whether two folders are the same.
#include "access.hpp"

#include "error.hpp"
#include "files.hpp"
#include "text.hpp"

#include <algorithm>
#include <set>

namespace cad::mcp {
namespace fs = std::filesystem;

Access::Access(Mode mode, const std::vector<fs::path> &folders) : mode_(mode) {
    for (const fs::path &f : folders) {
        std::error_code error;
        const fs::path real = fs::canonical(f, error);
        if (error || !fs::is_directory(real, error)) throw Error("The folder \"" + to_utf8(f) + "\" does not exist.");
        folders_.push_back(real);
    }
}

fs::path Access::check(const std::string &file) const {
    if (folders_.empty()) throw Error("No folder is allowed, so files can't be opened or saved. The user can allow one by starting the server with --allow <folder>.");
    if (file.empty() || file.size() > 4000 || std::any_of(file.begin(), file.end(), [](char c) { return static_cast<unsigned char>(c) < 32; })) throw Error("This is not a file name.");
    fs::path path = from_utf8(file);
    if (path.is_relative()) {
        if (path.has_root_name() || path.has_root_directory()) throw Error("\"" + file + "\" is neither a complete path nor one that starts in an allowed folder.");
        path = folders_[0] / path;
    }
    // Names with a special meaning on Windows are refused everywhere, so that a part made on Linux can be used on both.
    const std::string name = to_utf8(path.filename());
    std::string stem = name.substr(0, name.find('.'));
    for (char &c : stem) c = static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    static const std::set<std::string> devices{"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    if (name.empty() || name == "." || name == ".." || name.find_first_of("<>:\"|?*\\/") != std::string::npos || name.ends_with('.') || name.ends_with(' ') || devices.count(stem)) throw Error("\"" + name + "\" is not a file name that works on every system.");

    std::error_code error;
    fs::path real = fs::canonical(path, error); // the file, if it exists; it may be a link to somewhere else
    if (error) {
        if (fs::symlink_status(path, error).type() == fs::file_type::symlink) throw Error("\"" + file + "\" is a link that leads nowhere.");
        const fs::path folder = fs::canonical(path.parent_path(), error);
        if (error) throw Error("The folder of \"" + file + "\" does not exist.");
        real = folder / path.filename();
    }
    // Asks the system whether two folders are the same, instead of comparing names: capitals, short names and links make no difference.
    for (fs::path up = real.parent_path();; up = up.parent_path()) {
        for (const fs::path &allowed : folders_)
            if (fs::equivalent(up, allowed, error)) return real;
        if (up == up.parent_path()) break;
    }
    std::vector<std::string> names;
    for (const fs::path &f : folders_) names.push_back("\"" + to_utf8(f) + "\"");
    throw Error("\"" + file + "\" is outside the allowed folders: " + listed(names) + ". Only the user can allow others, with --allow when starting the server.");
}

} // namespace cad::mcp
