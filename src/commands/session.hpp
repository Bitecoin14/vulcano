// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The only way to change a model. The window, the command line and AI tools all submit the same commands here.
#pragma once
#include "document.hpp"
#include "journal.hpp"

#include <optional>

namespace cad {

struct Outcome {
    bool ok = true;
    std::string message;               // why it was refused; the model is then unchanged
    std::vector<std::string> created;  // names of new features
    std::vector<std::string> warnings; // for example, a later feature that no longer works
};

class Session {
public:
    explicit Session(Document document = {});

    Outcome run(const Json &command); // one command, one undo step
    // Several commands as one undo step: either all of them are applied or none. Geometry is only calculated where a command
    // needs it and at the end, so a long list of cuts is made in one operation.
    Outcome run_all(const Json &commands);

    const Document &document() const { return current_; }
    // Calculates all features again on a copy, and keeps only how long each of them took.
    void time_features();
    // Old steps are forgotten when undo and redo need more memory than this. The latest one always stays.
    void set_undo_memory(std::size_t bytes);
    std::size_t undo_memory() const; // in use, estimated
    std::size_t undo_steps() const { return undo_.size(); }
    std::size_t redo_steps() const { return redo_.size(); }

    // Writes every step to a file before running it, so that work survives a crash. Starts from the current model.
    void start_journal(const std::filesystem::path &path, bool unsaved = false);
    // Repeats the steps from a journal. A step that was running when the program stopped is skipped and reported.
    static Session recover(const std::filesystem::path &path, std::vector<std::string> &report);
    // Call after saving: the journal then only holds what comes later.
    std::string saved(); // returns a warning if the journal can't go on
    void close_journal(); // removes the file; for a normal end of the program

private:
    Outcome step(const Json &commands, bool single);
    void apply(Document &document, const Json &command, std::vector<std::uint32_t> &touched, Outcome &outcome);

    struct Past {
        Document document;
        std::size_t bytes; // what would become free without it
    };
    void forget_old_steps();

    Document current_;
    std::vector<Past> undo_, redo_;
    std::size_t undo_limit_ = std::size_t{1} << 30;
    std::optional<Journal> journal_;
};

} // namespace cad
