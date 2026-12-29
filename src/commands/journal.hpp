// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "definitions.hpp"

#include <cstdio>
#include <filesystem>
#include <memory>

namespace cad {

// A list of steps on disk (feature DC-05), one line of JSON each. A step is written before it runs and marked afterwards, so
// a step without a mark is one that never finished.
class Journal {
public:
    Journal(const std::filesystem::path &path, const Json &document);
    void begin(const Json &commands);
    void end(bool applied);
    void remove();
    const std::filesystem::path &path() const { return path_; }

    struct Content {
        Json document;           // the model at the start
        std::vector<Json> steps; // those that were applied
        Json unfinished;         // null, or the step that was running
    };
    static Content read(const std::filesystem::path &path); // a line that was only half written is ignored

private:
    void line(const Json &json);
    struct Close {
        void operator()(std::FILE *f) const { std::fclose(f); }
    };
    std::filesystem::path path_;
    std::unique_ptr<std::FILE, Close> file_;
};

} // namespace cad
