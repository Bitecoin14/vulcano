// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Every change works on a copy of the document. Only if all of it succeeds does the copy take the place of the original, so a
// refused command can't leave anything behind. The README in this folder lists the steps.
#include "session.hpp"

#include "error.hpp"
#include "linked.hpp"
#include "perf.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <set>

namespace cad {
namespace {

std::string value_text(const Json &v) { return v.is_string() ? v.get<std::string>() : format(v.get<double>()); }

const Definition &definition_of(const Json &command) {
    if (!command.is_object() || !command.contains("cmd") || !command["cmd"].is_string()) throw Error("A command must look like {\"cmd\": \"box\", ...}.");
    const std::string name = command["cmd"].get<std::string>();
    if (const Definition *d = find_definition(name)) return *d;
    std::vector<std::string> names;
    for (const Definition &d : definitions()) names.push_back(d.name);
    throw Error("There is no command called \"" + name + "\"." + did_you_mean(name, names));
}

std::size_t index_of(const Document &d, const std::string &name) {
    for (std::size_t i = 0; i < d.features.size(); ++i)
        if (d.features[i].name == name) return i;
    throw Error("There is no feature called \"" + name + "\"." + did_you_mean(name, d.feature_names()));
}

// Edges can only be picked on a finished body, so everything before the feature is brought up to date first.
void pick(Document &document, std::size_t index, const std::string &body) {
    rebuild(document, index);
    for (std::size_t i = 0; i < index; ++i)
        if (!document.features[i].problem.empty()) throw Error(document.features[i].name + ": " + document.features[i].problem);
    Feature &f = document.features[index];
    Picked picked = pick_edges(document, index, f.args["edges"], body);
    f.picked = std::move(picked.edges);
    if (!picked.body.empty()) f.args["body"] = picked.body;
}

Feature &sketch_called(Document &document, const std::string &name) {
    Feature &f = document.features[index_of(document, name)];
    if (f.type != "sketch") throw Error("\"" + name + "\" is not a sketch, but a " + f.type + ".");
    return f;
}

Json without(Json args, std::initializer_list<const char *> keys) {
    for (const char *key : keys) args.erase(key);
    return args;
}

void change_values(Json &values, const Json &set) {
    for (const auto &[key, value] : set.items()) {
        if (value.is_null()) values.erase(key);
        else values[key] = value;
    }
}

// About how much memory only "document" uses, and "next" does not. Shapes and files are shared between them.
std::size_t own_bytes(const Document &document, const Document &next) {
    std::map<std::uint32_t, const Feature *> later;
    for (const Feature &f : next.features) later[f.id] = &f;
    std::size_t bytes = sizeof(Document);
    std::set<const void *> counted; // a feature that does not work passes on the body from before
    for (const Feature &f : document.features) {
        const auto it = later.find(f.id);
        const Feature *other = it == later.end() ? nullptr : it->second;
        bytes += sizeof(Feature) + f.args.dump().size() * 4 + 200 * f.picked.size();
        if (f.body) {
            const void *body = &f.body.get();
            if ((!other || !other->body || &other->body.get() != body) && counted.insert(body).second) bytes += geometry::memory(f.body);
        }
        if (f.asset && (!other || other->asset != f.asset)) bytes += f.asset->content.size();
        if (f.imported && (!other || other->imported != f.imported)) {
            bytes += geometry::memory(f.imported->shape);
            if (f.imported->mesh) bytes += f.imported->mesh->points.size() * sizeof(Vec3) + f.imported->mesh->triangles.size() * 12;
        }
        if (f.sketch && (!other || other->sketch != f.sketch)) bytes += 500 * f.sketch->solution.shapes.size();
    }
    return bytes;
}

} // namespace

Session::Session(Document document) : current_(std::move(document)) {
    if (current_.id.empty()) current_.id = new_document_id();
}

std::size_t Session::undo_memory() const {
    std::size_t bytes = 0;
    for (const auto *list : {&undo_, &redo_})
        for (const Past &p : *list) bytes += p.bytes;
    return bytes;
}

void Session::set_undo_memory(std::size_t bytes) {
    undo_limit_ = bytes;
    forget_old_steps();
}

void Session::forget_old_steps() {
    std::size_t bytes = undo_memory(), old = 0;
    while (bytes > undo_limit_ && old + 1 < undo_.size()) bytes -= undo_[old++].bytes;
    undo_.erase(undo_.begin(), undo_.begin() + static_cast<std::ptrdiff_t>(old));
}

// Changes the list of features, parameters and checks, one branch for each command. Shapes are not calculated here, except when
// edges have to be picked. "touched" collects the features that this step must get right.
void Session::apply(Document &document, const Json &command, std::vector<std::uint32_t> &touched, Outcome &outcome) {
    const Definition &definition = definition_of(command);
    Json args = command;
    args.erase("cmd");
    validate(definition, args);
    const std::string &cmd = definition.name;

    if (definition.is_feature) {
        Feature f;
        f.type = cmd;
        if (args.contains("name")) {
            f.name = args["name"].get<std::string>();
            args.erase("name");
        } else
            do f.name = cmd + std::to_string(++document.counters[cmd]);
            while (document.find(f.name));
        const bool taken = document.find(f.name) || std::any_of(document.parameters.begin(), document.parameters.end(), [&](const Parameter &p) { return p.name == f.name; });
        if (taken) throw Error("The name \"" + f.name + "\" is already used.");
        f.id = document.next_id++;
        if (cmd == "import") take_asset(f, args);
        f.args = cmd == "sketch" ? without(args, {"join"}) : args;
        touched.push_back(f.id);
        outcome.created.push_back(f.name);
        document.features.push_back(std::move(f));
        if (args.contains("edges")) pick(document, document.features.size() - 1, args.value("body", ""));
        if (cmd == "sketch") arrange_sketch(document, document.features.back(), 0, args.value("join", true));
    } else if (cmd == "draw") {
        Feature &f = sketch_called(document, args["sketch"].get<std::string>());
        const std::size_t shapes = f.args["shapes"].size(), constraints = f.args["constraints"].size();
        for (const char *list : {"shapes", "constraints"})
            if (args.contains(list)) f.args[list].insert(f.args[list].end(), args[list].begin(), args[list].end());
        if (f.args["shapes"].size() == shapes && f.args["constraints"].size() == constraints) throw Error("\"draw\" needs \"shapes\" or \"constraints\".");
        const std::size_t given = f.args["constraints"].size();
        arrange_sketch(document, f, shapes, args.value("join", true));
        for (std::size_t i = shapes; i < f.args["shapes"].size(); ++i) outcome.created.push_back(f.name + "/" + f.args["shapes"][i]["name"].get<std::string>());
        for (std::size_t i = constraints; i < given; ++i) outcome.created.push_back(f.name + "/" + f.args["constraints"][i]["name"].get<std::string>());
        touched.push_back(f.id);
    } else if (cmd == "edit" && args.contains("item")) {
        Feature &f = sketch_called(document, args["feature"].get<std::string>());
        const Json &set = args["set"];
        if (set.contains("name")) throw Error("Renaming is not possible yet.");
        if (set.contains("shape") || set.contains("constraint")) throw Error("A shape or constraint can't become another kind. Delete it and make a new one.");
        change_values(sketch_item(f, args["item"].get<std::string>()), set);
        validate(*find_definition(f.type), f.args);
        arrange_sketch(document, f, f.args["shapes"].size(), false);
        touched.push_back(f.id);
    } else if (cmd == "edit") {
        const std::size_t i = index_of(document, args["feature"].get<std::string>());
        const Json &set = args["set"];
        Json changed = document.features[i].args;
        if (set.contains("name")) throw Error("Renaming a feature is not possible yet.");
        change_values(changed, set);
        validate(*find_definition(document.features[i].type), changed);
        const bool sketch = document.features[i].type == "sketch";
        if (document.features[i].type == "import") take_asset(document.features[i], changed);
        document.features[i].args = sketch ? without(changed, {"join"}) : changed;
        if (sketch) {
            const bool join = changed.value("join", set.contains("shapes")); // new shapes are joined, as when drawing
            arrange_sketch(document, document.features[i], join ? 0 : changed["shapes"].size(), join);
        }
        if (changed.contains("edges") && (set.contains("edges") || set.contains("body"))) pick(document, i, set.contains("body") ? changed.value("body", "") : "");
        touched.push_back(document.features[i].id);
    } else if (cmd == "delete" && args.contains("items")) {
        Feature &f = sketch_called(document, args["feature"].get<std::string>());
        const auto names = args["items"].is_string() ? std::vector<std::string>{args["items"].get<std::string>()} : args["items"].get<std::vector<std::string>>();
        const auto also = remove_items(f, names);
        if (!also.empty()) outcome.warnings.push_back(f.name + ": " + listed(also) + (also.size() == 1 ? " was" : " were") + " removed as well, because the shape is gone.");
        touched.push_back(f.id);
    } else if (cmd == "delete") {
        document.features.erase(document.features.begin() + static_cast<std::ptrdiff_t>(index_of(document, args["feature"].get<std::string>())));
    } else if (cmd == "set_parameter") {
        const std::string name = args["name"].get<std::string>();
        if (document.find(name)) throw Error("The name \"" + name + "\" is already used by a feature.");
        const auto p = std::find_if(document.parameters.begin(), document.parameters.end(), [&](const Parameter &q) { return q.name == name; });
        if (p == document.parameters.end()) document.parameters.push_back({name, value_text(args["value"])});
        else p->expression = value_text(args["value"]);
        parameter_values(document); // reports mistakes now
    } else if (cmd == "delete_parameter") {
        const std::string name = args["name"].get<std::string>();
        const auto p = std::find_if(document.parameters.begin(), document.parameters.end(), [&](const Parameter &q) { return q.name == name; });
        if (p == document.parameters.end()) throw Error("There is no parameter called \"" + name + "\".");
        document.parameters.erase(p);
        parameter_values(document);
        for (const Feature &f : document.features)
            each_expression(*find_definition(f.type), f.args, [&](const std::string &text) {
                if (names_used(text).count(name) > 0) throw Error("\"" + f.name + "\" still uses the parameter \"" + name + "\".");
            });
        for (const DesignCheck &c : document.checks)
            each_expression(*find_definition("set_check"), c.args, [&](const std::string &text) {
                if (names_used(text).count(name) > 0) throw Error("The design check \"" + c.name + "\" still uses the parameter \"" + name + "\".");
            });
    } else if (cmd == "set_check") {
        DesignCheck check{args["name"].get<std::string>(), without(args, {"name"})};
        validate_check(document, check);
        const auto known = std::find_if(document.checks.begin(), document.checks.end(), [&](const DesignCheck &c) { return c.name == check.name; });
        if (known == document.checks.end()) document.checks.push_back(std::move(check));
        else *known = std::move(check);
    } else if (cmd == "delete_check") {
        const std::string name = args["name"].get<std::string>();
        std::vector<std::string> names;
        for (const DesignCheck &c : document.checks) names.push_back(c.name);
        if (std::erase_if(document.checks, [&](const DesignCheck &c) { return c.name == name; }) == 0) throw Error("There is no design check called \"" + name + "\"." + did_you_mean(name, names));
    } else if (cmd == "part") {
        for (const auto &[key, value] : args.items()) {
            if (key == "density") {
                const auto values = parameter_values(document);
                if (!(to_number(value.is_string() ? evaluate(value.get<std::string>(), lookup_in(values)) : Quantity{value.get<double>(), 0, 0}, key) > 0)) throw Error("The density must be greater than 0.");
            }
            document.part[key] = value_text(value);
        }
    } else throw Error("\"" + cmd + "\" can't be part of a list of commands.");
}

// The way of every change, see the README in this folder. "single" only matters for messages: in a list, they begin with the number
// of the command.
Outcome Session::step(const Json &given, bool single) {
    perf::Zone zone(perf::Subsystem::Commands);
    Outcome outcome;
    Json commands = given;
    std::string no_journal;
    const auto note = [&](const std::function<void(Journal &)> &write) { // a full disk must not stop the work
        if (journal_ && !journal_->broken()) try { write(*journal_); } catch (const Error &error) { no_journal = std::string("Save your work now. ") + error.what(); }
    };
    try {
        // Files are read before anything is written to the journal, so that recovery doesn't need them again.
        for (std::size_t i = 0; i < commands.size(); ++i) try {
                Json &c = commands[i];
                if (!c.is_object()) continue;
                if (c.value("cmd", Json()) == "import") embed_file(c);
                else if (c.value("cmd", Json()) == "edit" && c.contains("set") && c["set"].is_object()) embed_file(c["set"]);
            } catch (const Error &error) {
                throw single ? error : Error("Command " + std::to_string(i + 1) + ": " + error.what());
            }
        note([&](Journal &j) { j.begin(commands); });
        const std::string cmd = single ? definition_of(commands[0]).name : "";
        if (cmd == "undo" || cmd == "redo") {
            validate(*find_definition(cmd), [&] { Json a = commands[0]; a.erase("cmd"); return a; }());
            auto &from = cmd == "undo" ? undo_ : redo_, &to = cmd == "undo" ? redo_ : undo_;
            if (from.empty()) throw Error("There is nothing to " + cmd + ".");
            const std::size_t bytes = own_bytes(current_, from.back().document);
            to.push_back({std::move(current_), bytes});
            current_ = std::move(from.back().document);
            from.pop_back(); // nothing is forgotten here: going back must not cost older steps
        } else {
            Document next = current_;
            std::vector<std::uint32_t> touched;
            for (std::size_t i = 0; i < commands.size(); ++i) try {
                    apply(next, commands[i], touched, outcome);
                } catch (const Error &error) {
                    throw single ? error : Error("Command " + std::to_string(i + 1) + ": " + error.what());
                }
            rebuild(next);
            for (const Feature &f : next.features) {
                for (const std::string &w : f.warnings) outcome.warnings.push_back(f.name + ": " + w);
                if (f.problem.empty()) continue;
                if (std::find(touched.begin(), touched.end(), f.id) != touched.end()) throw Error(f.name + ": " + f.problem);
                outcome.warnings.push_back(f.name + " does not work: " + f.problem);
            }
            const std::size_t bytes = own_bytes(current_, next);
            undo_.push_back({std::move(current_), bytes});
            redo_.clear();
            current_ = std::move(next);
            forget_old_steps();
        }
    } catch (const Error &error) {
        outcome = {false, error.what(), {}, {}};
        zone.set_result(perf::Result::Failed);
    }
    note([&](Journal &j) { j.end(outcome.ok); });
    if (!no_journal.empty()) outcome.warnings.insert(outcome.warnings.begin(), no_journal);
    return outcome;
}

void Session::time_features() {
    Document copy = current_;
    calculate_again(copy);
    for (std::size_t i = 0; i < copy.features.size(); ++i) current_.features[i].took = copy.features[i].took;
}

Outcome Session::run(const Json &command) { return step(Json::array({command}), true); }

Outcome Session::run_all(const Json &commands) {
    if (!commands.is_array() || commands.empty()) return {false, "This is not a list of commands.", {}, {}};
    return step(commands, commands.size() == 1);
}

void Session::start_journal(const std::filesystem::path &path, bool unsaved) { journal_.emplace(path, to_json(current_, true), unsaved); }

std::string Session::saved() {
    if (!journal_) return {};
    const std::filesystem::path path = journal_->path();
    try {
        start_journal(path);
        return {};
    } catch (const Error &error) {
        std::error_code ignored;
        std::filesystem::remove(path, ignored); // its steps are in the saved file
        return std::string("The part is saved, but later steps would be lost in a crash. ") + error.what();
    }
}

void Session::close_journal() {
    if (journal_) journal_->remove();
    journal_.reset();
}

Session Session::recover(const std::filesystem::path &path, std::vector<std::string> &report) {
    const Journal::Content content = Journal::read(path);
    Document start = document_from_json(content.document);
    rebuild(start);
    Session session(std::move(start));
    std::size_t repeated = 0;
    for (const Json &commands : content.steps) {
        const Outcome outcome = session.run_all(commands);
        if (!outcome.ok) {
            report.push_back("Step " + std::to_string(repeated + 1) + " could not be repeated: " + outcome.message);
            break;
        }
        ++repeated;
    }
    report.insert(report.begin(), std::to_string(repeated) + " of " + std::to_string(content.steps.size()) + " steps were recovered.");
    if (!content.unfinished.is_null()) report.push_back("The last step was not finished when the program stopped, so it was left out: " + content.unfinished.dump());
    return session;
}

} // namespace cad
