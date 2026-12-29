// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The Model Context Protocol over standard input and output: one JSON message per line. Opens no network port.
// Speaks the version of 2026-07-28, in which every request stands alone, and the older ones that begin with "initialize".
#pragma once
#include "tools.hpp"

#include <deque>
#include <functional>
#include <map>

namespace cad::mcp {

class Server {
public:
    using Read = std::function<bool(std::string &line)>; // false at the end of the input
    using Write = std::function<void(const std::string &line)>;
    Server(Tools &tools, Read read, Write write) : tools_(tools), read_(std::move(read)), write_(std::move(write)) {}
    void run(); // until the client closes the input

private:
    enum class Consent { Yes, No, Impossible, Cancelled };

    void handle(const Json &message);
    void request(const Json &message);
    Json respond(const std::string &method, const Json &params, const Json &id); // the result; throws Failure
    Json call(const Json &params, const Json &id);
    Consent ask_now(const std::string &question, const Json &id);
    void send(const Json &message);
    bool next(Json &message);

    Tools &tools_;
    Read read_;
    Write write_;
    std::deque<Json> waiting_;  // messages that arrived while the user was asked
    Json *batch_ = nullptr;     // collects the answers to a list of requests, which older versions allow
    std::string legacy_;        // the version agreed on with "initialize", if the client used it
    bool can_ask_ = false;      // the client can put a question to the user
    std::map<std::string, std::string> open_questions_; // the newest version repeats the request with the answer
    std::deque<std::string> order_;                     // of the open questions, oldest first
    int asked_ = 0;
};

} // namespace cad::mcp
