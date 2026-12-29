// SPDX-License-Identifier: LGPL-2.1-or-later
// Reads files from other programs in a process of its own. A damaged file can crash the kernel; then only this program stops.
// Usage: vulcano-worker read-step <file> <result> <name> <memory in bytes>
#include "error.hpp"
#include "geometry.hpp"
#include "definitions.hpp"
#include "files.hpp"
#include "process.hpp"
#include "step.hpp"
#include "zip.hpp"

#include <cstdio>
#include <exception>

#ifdef _WIN32
#include <windows.h>

#include <shellapi.h>
#endif

using namespace cad;

int main(int argc, char **argv) {
    std::vector<std::string> args(argv, argv + argc);
#ifdef _WIN32
    args.clear();
    int count = 0;
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &count);
    for (int i = 0; i < count; ++i) args.push_back(to_utf8(wide[i]));
    LocalFree(wide);
#endif
    if (args.size() != 6 || args[1] != "read-step") {
        std::fputs("This program is started by vulcano when it reads a file from another program.\n", stderr);
        return 2;
    }
    try {
        be_a_worker(std::stoull(args[5]));
        Json state;
        std::string body;
        try {
            std::vector<std::string> notes;
            const geometry::Shape shape = io::read_step(read_file(from_utf8(args[2])), args[4], notes);
            geometry::check(shape); // whatever could crash should do it here
            geometry::Stored stored = geometry::store(shape);
            state = {{"notes", notes}, {"faces", stored.names}};
            body = std::move(stored.bytes);
        } catch (const Error &error) {
            state = {{"error", error.what()}};
        }
        write_safely(from_utf8(args[3]), zip({{"state.json", state.dump()}, {"body.bin", body}}), false);
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
