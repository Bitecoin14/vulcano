// SPDX-License-Identifier: LGPL-2.1-or-later
//
// What an AI client can do with a model (feature AI-03). Knows nothing about the protocol, so the live connection to the window
// can use the same tools.
#pragma once
#include "access.hpp"
#include "session.hpp"

#include <string>
#include <vector>

namespace cad::mcp {

struct Answer {
    bool ok = true;
    std::string text;                                              // JSON, or a message if it is not ok
    std::vector<std::pair<std::string, std::string>> pictures = {}; // the name of the view and a PNG file
};

class Tools {
public:
    explicit Tools(Access access);
    void open(const std::filesystem::path &file); // before the client connects; the user chose it, so it can lie anywhere

    static const std::vector<Definition> &definitions();
    static Json list();              // as "tools/list" needs them
    static std::string instructions(); // how to work with this program, for the AI
    static bool exists(const std::string &tool);

    // What the user has to approve before this may run, or nothing.
    std::string question(const std::string &tool, const Json &arguments) const;
    Answer call(const std::string &tool, const Json &arguments);

    const Session &session() const { return session_; }

private:
    Json run(const std::string &tool, Json args, Answer &answer);
    Json apply(const Json &args);
    Json measure(const Json &args) const;
    Json import_file(const Json &args);
    Json export_file(const Json &args);
    Json render(const Json &args, Answer &answer) const;
    void may_discard(const Json &args) const;
    void restrict_files(Json &commands) const;

    Access access_;
    Session session_;
    std::string file_;                                // where the part was opened or saved
    bool unsaved_ = false;
    std::vector<std::filesystem::path> written_; // files this program wrote, which it may replace
};

} // namespace cad::mcp
