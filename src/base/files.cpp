// SPDX-License-Identifier: LGPL-2.1-or-later
//
// write_safely protects what the user already has: the new content goes into "name.new" and is forced onto the disk, the old file
// is copied to "name.bak" if wanted, and only then the new file takes the name. A power cut leaves either the old file or the new
// one.
#include "files.hpp"

#include "error.hpp"

#include <cstdio>
#include <memory>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace cad {
namespace {

struct Close {
    void operator()(std::FILE *f) const { std::fclose(f); }
};
using File = std::unique_ptr<std::FILE, Close>;

File open(const std::filesystem::path &path, bool write) {
#ifdef _WIN32
    return File(_wfopen(path.c_str(), write ? L"wb" : L"rb"));
#else
    return File(std::fopen(path.c_str(), write ? "wb" : "rb"));
#endif
}

} // namespace

std::string to_utf8(const std::filesystem::path &path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

std::filesystem::path from_utf8(const std::string &text) { return {std::u8string(text.begin(), text.end())}; }

void write_safely(const std::filesystem::path &path, const std::string &content, bool keep_backup, const std::function<void(const std::string &)> &check) {
    namespace fs = std::filesystem;
    fs::path next = path, backup = path;
    next += ".new";
    backup += ".bak";
    const auto fail = [&](std::string why, const std::string &help = {}) {
        std::error_code ignored;
        fs::remove(next, ignored);
        while (why.ends_with('.') || why.ends_with(' ')) why.pop_back(); // Windows ends its messages with a full stop
        throw Error("Could not write \"" + to_utf8(path) + "\"" + why + "." + help + (fs::exists(path, ignored) ? " The previous file is unchanged." : ""));
    };
    const auto system_says = [&](const std::error_code &e) {
        fail(": " + e.message(), e == std::errc::permission_denied ? " Another program may have it open, or a virus scanner may protect this folder. Close the other program, allow Vulcano in the scanner, or choose another folder." : "");
    };
    {
        const File file = open(next, true);
        if (!file) fail("");
        bool ok = std::fwrite(content.data(), 1, content.size(), file.get()) == content.size() && std::fflush(file.get()) == 0;
#ifdef _WIN32
        ok = ok && _commit(_fileno(file.get())) == 0;
#else
        ok = ok && fsync(fileno(file.get())) == 0;
#endif
        if (!ok) fail(". The disk may be full");
    }
    std::error_code error;
    if (check) try {
            check(read_file(next));
        } catch (...) {
            fs::remove(next, error);
            throw;
        }
    if (keep_backup && fs::exists(path, error)) fs::copy_file(path, backup, fs::copy_options::overwrite_existing, error);
    if (error) system_says(error);
    fs::rename(next, path, error); // replaces the old file in one step
    if (error) system_says(error);
}

std::string read_file(const std::filesystem::path &path) {
    constexpr std::size_t largest = 512u << 20;
    const File file = open(path, false);
    if (!file) throw Error("Could not open \"" + to_utf8(path) + "\".");
    std::string out;
    char block[65536];
    while (const std::size_t n = std::fread(block, 1, sizeof block, file.get())) {
        out.append(block, n);
        if (out.size() > largest) throw Error("\"" + to_utf8(path) + "\" is larger than 512 MB.");
    }
    if (std::ferror(file.get())) throw Error("Could not read \"" + to_utf8(path) + "\".");
    return out;
}

} // namespace cad
