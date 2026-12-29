// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Messages are JSON-RPC. Each request is finished before the next one begins. Older versions of the protocol start with
// "initialize", and the server can ask the user in between (ask_now). In the newest version the client repeats a request together
// with the user's answer, so the server remembers what it asked.
#include "server.hpp"

#include "base64.hpp"
#include "error.hpp"

#include <algorithm>
#include <random>

#ifndef VULCANO_VERSION
#define VULCANO_VERSION "0"
#endif

namespace cad::mcp {
namespace {

const std::string kNewest = "2026-07-28";
const std::vector<std::string> kOlder{"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"}; // begin with "initialize"
const char *const kVersion = "io.modelcontextprotocol/protocolVersion";
const char *const kAbilities = "io.modelcontextprotocol/clientCapabilities";

enum Code { ParseError = -32700, InvalidRequest = -32600, MethodNotFound = -32601, InvalidParams = -32602, InternalError = -32603, MissingAbility = -32021, UnsupportedVersion = -32022 };

struct Failure {
    int code;
    std::string message;
    Json data;
};
struct Silence {}; // the client no longer wants the answer

std::vector<std::string> all_versions() {
    std::vector<std::string> out{kNewest};
    out.insert(out.end(), kOlder.begin(), kOlder.end());
    return out;
}

Json server_info() { return {{"name", "vulcano"}, {"title", "Vulcano"}, {"version", VULCANO_VERSION}, {"description", "Parametric 3D CAD"}, {"websiteUrl", "https://github.com/Bitecoin14/vulcano"}}; }

bool is_id(const Json &id) { return id.is_string() || id.is_number(); }

// An empty object stands for forms, which is all that is needed for a yes or no.
bool asks_with_forms(const Json &abilities) {
    if (!abilities.is_object() || !abilities.contains("elicitation") || !abilities["elicitation"].is_object()) return false;
    const Json &e = abilities["elicitation"];
    return e.empty() || e.contains("form");
}

std::string secret() {
    std::random_device random;
    std::string out;
    for (int i = 0; i < 32; ++i) out += "0123456789abcdef"[random() & 15];
    return out;
}

} // namespace

void Server::send(const Json &message) {
    if (batch_) batch_->push_back(message);
    else write_(message.dump(-1, ' ', false, Json::error_handler_t::replace)); // no line breaks, and always valid UTF-8
}

bool Server::next(Json &message) {
    for (std::string line; read_(line);) {
        if (line.find_first_not_of(" \t\r\n") == std::string::npos) continue;
        message = Json::parse(line, nullptr, false);
        if (!message.is_discarded()) return true;
        send({{"jsonrpc", "2.0"}, {"id", nullptr}, {"error", {{"code", ParseError}, {"message", "This is not valid JSON."}}}});
    }
    return false;
}

void Server::run() {
    for (;;) {
        Json message;
        if (!waiting_.empty()) message = std::move(waiting_.front()), waiting_.pop_front();
        else if (!next(message)) return;
        handle(message);
    }
}

void Server::handle(const Json &message) {
    if (!message.is_array() || message.empty()) return request(message);
    Json answers = Json::array();
    batch_ = &answers;
    for (const Json &m : message) request(m);
    batch_ = nullptr;
    if (!answers.empty()) send(answers);
}

void Server::request(const Json &message) {
    const Json id = message.is_object() ? message.value("id", Json()) : Json();
    const auto refuse = [&](const Failure &f) {
        Json error{{"code", f.code}, {"message", f.message}};
        if (!f.data.is_null()) error["data"] = f.data;
        send({{"jsonrpc", "2.0"}, {"id", is_id(id) ? id : Json()}, {"error", error}});
    };
    if (!message.is_object() || message.value("jsonrpc", Json()) != "2.0") return refuse({InvalidRequest, "This is not a JSON-RPC 2.0 message.", {}});
    if (!message.contains("method")) {
        if (message.contains("result") || message.contains("error")) return; // a late answer to a question
        return refuse({InvalidRequest, "The message has no \"method\".", {}});
    }
    if (!message.contains("id")) return; // notifications need no answer. Requests are finished one after the other, so there is nothing left to cancel
    if (!is_id(id) || !message["method"].is_string()) return refuse({InvalidRequest, "\"id\" must be a text or number, and \"method\" a text.", {}});
    const Json params = message.value("params", Json::object());
    if (!params.is_object()) return refuse({InvalidParams, "\"params\" must be an object.", {}});
    try {
        send({{"jsonrpc", "2.0"}, {"id", id}, {"result", respond(message["method"].get<std::string>(), params, id)}});
    } catch (const Failure &f) {
        refuse(f);
    } catch (const Silence &) {
    } catch (const std::exception &e) {
        refuse({InternalError, e.what(), {}});
    }
}

Json Server::respond(const std::string &method, const Json &params, const Json &id) {
    if (method == "initialize") {
        const std::string wanted = params.contains("protocolVersion") && params["protocolVersion"].is_string() ? params["protocolVersion"].get<std::string>() : "";
        legacy_ = std::find(kOlder.begin(), kOlder.end(), wanted) != kOlder.end() ? wanted : kOlder[0];
        can_ask_ = asks_with_forms(params.value("capabilities", Json()));
        return {{"protocolVersion", legacy_}, {"capabilities", {{"tools", Json::object()}}}, {"serverInfo", server_info()}, {"instructions", Tools::instructions()}};
    }
    if (method == "ping") return Json::object();

    const Json about = params.contains("_meta") && params["_meta"].is_object() ? params["_meta"] : Json::object();
    const bool modern = about.contains(kVersion) || legacy_.empty();
    if (modern) {
        if (method != "server/discover" && method != "tools/list" && method != "tools/call") throw Failure{MethodNotFound, "There is no method \"" + method + "\".", {}};
        if (!about.contains(kVersion) || !about[kVersion].is_string()) throw Failure{InvalidParams, std::string("\"_meta\" lacks \"") + kVersion + "\". Clients for older versions must send \"initialize\" first.", {{"supported", all_versions()}}};
        if (about[kVersion] != kNewest) throw Failure{UnsupportedVersion, "Unsupported protocol version", {{"supported", all_versions()}, {"requested", about[kVersion]}}};
        if (!about.contains(kAbilities) || !about[kAbilities].is_object()) throw Failure{InvalidParams, std::string("\"_meta\" lacks \"") + kAbilities + "\".", {}};
    }
    Json result;
    if (method == "server/discover" && modern)
        result = {{"supportedVersions", all_versions()}, {"capabilities", {{"tools", Json::object()}}}, {"instructions", Tools::instructions()}, {"_meta", {{"io.modelcontextprotocol/serverInfo", server_info()}}}};
    else if (method == "tools/list") {
        if (params.contains("cursor")) throw Failure{InvalidParams, "Invalid cursor", {}}; // there is only one page
        result = {{"tools", Tools::list()}};
    } else if (method == "tools/call") return call(params, id);
    else throw Failure{MethodNotFound, "There is no method \"" + method + "\".", {}};
    if (modern) result["resultType"] = "complete", result["ttlMs"] = 3600000, result["cacheScope"] = "public"; // the same for everybody until the program is updated
    return result;
}

// Runs a tool, and before that gets the approval of the user if the tool needs one. A refusal is a normal result, so that the AI
// program can react to it.
Json Server::call(const Json &params, const Json &id) {
    const std::string tool = params.contains("name") && params["name"].is_string() ? params["name"].get<std::string>() : "";
    if (!Tools::exists(tool)) throw Failure{InvalidParams, "Unknown tool: " + tool, {}};
    const Json arguments = params.value("arguments", Json::object());
    const bool modern = params.contains("_meta") && params["_meta"].contains(kVersion);
    const auto packed = [&](const Answer &a) {
        Json out{{"content", {{{"type", "text"}, {"text", a.text}}}}, {"isError", !a.ok}};
        for (const auto &[view, png] : a.pictures) out["content"].push_back({{"type", "image"}, {"data", to_base64(png)}, {"mimeType", "image/png"}});
        if (modern) out["resultType"] = "complete";
        return out;
    };
    const std::string question = tools_.question(tool, arguments);
    if (!question.empty()) {
        const Answer declined{false, "The user did not approve this, so nothing was done. Ask what they would like instead."};
        if (modern) {
            if (!asks_with_forms(params["_meta"][kAbilities])) throw Failure{MissingAbility, "This server asks the user before every change, but the client can't show questions. Start the server with --automatic or --read-only instead.", {{"requiredCapabilities", {{"elicitation", {{"form", Json::object()}}}}}}};
            const std::string purpose = tool + arguments.dump(-1, ' ', false, Json::error_handler_t::replace);
            const Json response = params.value("inputResponses", Json()).is_object() ? params["inputResponses"].value("approval", Json()) : Json();
            const auto known = params.contains("requestState") && params["requestState"].is_string() ? open_questions_.find(params["requestState"].get<std::string>()) : open_questions_.end();
            // An answer only counts for exactly what was asked, and only once.
            const bool answered = known != open_questions_.end() && known->second == purpose && response.is_object();
            if (known != open_questions_.end()) open_questions_.erase(known);
            if (!answered) {
                const std::string state = secret();
                open_questions_[state] = purpose, order_.push_back(state);
                for (; order_.size() > 100; order_.pop_front()) open_questions_.erase(order_.front());
                return {{"resultType", "input_required"},
                        {"inputRequests", {{"approval", {{"method", "elicitation/create"}, {"params", {{"mode", "form"}, {"message", question}, {"requestedSchema", {{"type", "object"}, {"properties", Json::object()}}}}}}}}},
                        {"requestState", state}};
            }
            if (response.value("action", Json()) != "accept") return packed(declined);
        } else {
            switch (ask_now(question, id)) {
            case Consent::Yes: break;
            case Consent::No: return packed(declined);
            case Consent::Impossible: return packed({false, "This server asks the user before every change, but this AI client can't show questions. The user can start the server with --automatic or --read-only instead."});
            case Consent::Cancelled: throw Silence{};
            }
        }
    }
    return packed(tools_.call(tool, arguments));
}

// Older versions: the server sends the question, and other messages wait until the user has answered.
Server::Consent Server::ask_now(const std::string &question, const Json &id) {
    if (!can_ask_ || batch_) return Consent::Impossible;
    const std::string name = "approval-" + std::to_string(++asked_);
    const Json form{{"type", "object"}, {"properties", {{"approve", {{"type", "boolean"}, {"title", "Approve"}, {"default", true}}}}}, {"required", {"approve"}}};
    send({{"jsonrpc", "2.0"}, {"id", name}, {"method", "elicitation/create"}, {"params", {{"message", question}, {"requestedSchema", form}}}});
    for (Json m; next(m);) {
        if (m.is_object() && !m.contains("method") && m.value("id", Json()) == name) {
            const Json result = m.value("result", Json());
            const bool yes = result.is_object() && result.value("action", Json()) == "accept" && result.value("content", Json()).is_object() && result["content"].value("approve", Json()) == true;
            return yes ? Consent::Yes : Consent::No;
        }
        if (m.is_object() && m.value("method", Json()) == "ping") request(m);
        else if (m.is_object() && m.value("method", Json()) == "notifications/cancelled" && m.value("params", Json()).is_object() && m["params"].value("requestId", Json()) == id) return Consent::Cancelled;
        else waiting_.push_back(std::move(m));
    }
    return Consent::Cancelled; // the client is gone
}

} // namespace cad::mcp
