// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Each line is written to the disk at once. Lines: first the model, then {"begin": commands} and {"end": true or false} for every
// step.
#include "journal.hpp"

#include "document.hpp"
#include "error.hpp"

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace cad {

Journal::Journal(const std::filesystem::path &path, const Json &document, bool unsaved) : path_(path) {
    write_safely(path, Json{{"journal", 1}, {"unsaved", unsaved}, {"document", document}}.dump() + "\n", false);
#ifdef _WIN32
    file_.reset(_wfopen(path.c_str(), L"ab"));
#else
    file_.reset(std::fopen(path.c_str(), "ab"));
#endif
    if (!file_) throw Error("Could not open the recovery file \"" + to_utf8(path) + "\".");
}

void Journal::line(const Json &json) {
    const std::string text = json.dump() + "\n";
    bool ok = std::fwrite(text.data(), 1, text.size(), file_.get()) == text.size() && std::fflush(file_.get()) == 0;
#ifdef _WIN32
    ok = ok && _commit(_fileno(file_.get())) == 0;
#else
    ok = ok && fdatasync(fileno(file_.get())) == 0;
#endif
    broken_ = !ok;
    if (!ok) throw Error("Could not write to the recovery file \"" + to_utf8(path_) + "\". The disk may be full.");
}

void Journal::begin(const Json &commands) { line({{"begin", commands}}); }
void Journal::end(bool applied) { line({{"end", applied}}); }

void Journal::remove() {
    file_.reset();
    std::error_code ignored;
    std::filesystem::remove(path_, ignored);
}

Journal::Content Journal::read(const std::filesystem::path &path) {
    const std::string text = read_file(path);
    Content content;
    bool first = true;
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = text.find('\n', at);
        if (end == std::string::npos) break; // the computer stopped while this line was being written
        const Json json = Json::parse(text.begin() + static_cast<std::ptrdiff_t>(at), text.begin() + static_cast<std::ptrdiff_t>(end), nullptr, false);
        at = end + 1;
        if (first) {
            if (!json.is_object() || json.value("journal", Json()) != 1 || !json.contains("document")) throw Error("\"" + to_utf8(path) + "\" is not a recovery file.");
            content.document = json["document"], content.unsaved = json.value("unsaved", Json()) == true;
            first = false;
        } else if (json.is_object() && json.contains("begin")) content.unfinished = json["begin"];
        else if (json.is_object() && json.contains("end")) {
            if (json["end"] == true && !content.unfinished.is_null()) content.steps.push_back(content.unfinished);
            content.unfinished = nullptr;
        } else break; // damaged from here on
    }
    if (first) throw Error("\"" + to_utf8(path) + "\" is not a recovery file.");
    return content;
}

} // namespace cad
