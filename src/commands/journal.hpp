// SPDX-License-Identifier: LGPL-2.1-or-later
//
// What protects unsaved work from a crash.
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
    // unsaved: the document itself is not in any file yet, so it is worth recovering even without a step.
    Journal(const std::filesystem::path &path, const Json &document, bool unsaved = false);
    void begin(const Json &commands);
    void end(bool applied);
    void remove();
    const std::filesystem::path &path() const { return path_; }
    bool broken() const { return broken_; } // a line could not be written, so later ones would be useless

    struct Content {
        Json document;           // the model at the start
        bool unsaved = false;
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
    bool broken_ = false;
    std::unique_ptr<std::FILE, Close> file_;
};

} // namespace cad
