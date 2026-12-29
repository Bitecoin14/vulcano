// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Reads and writes assemblies and drawings as JSON, checks whether linked files are still the right ones, and brings files from
// older versions up to date (upgraded).
#include "linked.hpp"

#include "error.hpp"
#include "files.hpp"
#include "zip.hpp"

#include <algorithm>
#include <cmath>
#include <random>
#include <set>

namespace cad {
namespace {

template <class F> auto checked(F &&run) {
    try {
        return run();
    } catch (const nlohmann::json::exception &e) {
        throw Error(std::string("The file is damaged: ") + e.what());
    }
}

struct Names { // every name and number may only be used once
    std::set<std::string> names;
    std::set<std::uint32_t> ids;
    std::uint32_t next_id;
    void use(const std::string &name, std::uint32_t id) {
        if (!is_valid_name(name) || !names.insert(name).second) throw Error("The name \"" + name + "\" is not allowed, or used twice.");
        if (!ids.insert(id).second || id >= next_id) throw Error("\"" + name + "\" has an invalid number.");
    }
    void need(const std::string &name, const std::string &user) const {
        if (!names.count(name)) throw Error("\"" + user + "\" refers to \"" + name + "\", which doesn't exist.");
    }
};

std::string one_of(const std::string &value, const std::vector<std::string> &allowed, const std::string &name) {
    if (std::find(allowed.begin(), allowed.end(), value) == allowed.end()) throw Error("\"" + name + "\" has the unknown type \"" + value + "\".");
    return value;
}

double finite(const Json &j) {
    const double v = j.get<double>();
    if (!(std::abs(v) <= 1e9)) throw Error("A position in the file is not a sensible number.");
    return v;
}
Json point(const Vec3 &v) { return {v.x, v.y, v.z}; }
Vec3 point(const Json &j) { return {finite(j.at(0)), finite(j.at(1)), finite(j.at(2))}; }

Json link_json(const Link &l) { return {{"document", l.document}, {"path", l.path}, {"revision", l.revision}}; }
Link link_from(const Json &j) {
    Link l{j.at("document").get<std::string>(), j.at("path").get<std::string>(), j.at("revision").get<std::string>()};
    if (l.path.empty() || l.path[0] == '/' || l.path.find('\\') != std::string::npos || l.path.find(':') != std::string::npos) throw Error("The link to \"" + l.path + "\" must be a relative path with \"/\" between folders.");
    return l;
}

template <class T> void write(const T &document, const std::filesystem::path &path) { write_safely(path, zip({{"model.json", to_json(document).dump(1) + "\n"}}), true); }

} // namespace

std::string new_document_id() {
    std::random_device random;
    std::string out;
    for (int i = 0; i < 32; ++i) out += "0123456789abcdef"[random() & 15];
    return out;
}

Json heading_json(const char *format, const Heading &h) {
    return {{"format", format}, {"format_version", kFormatVersion}, {"id", h.id}, {"units", {{"length", "mm"}, {"angle", "deg"}}}, {"standards", to_json(h.standards)}, {"info", h.info}};
}

Heading heading_from_json(const Json &json, const char *format) {
    return checked([&] {
        const std::string kind = std::string(format).substr(std::string(format).find('-') + 1); // "vulcano-part" is a part
        if (!json.is_object() || json.value("format", "") != format) throw Error("This is not " + std::string(kind[0] == 'a' ? "an " : "a ") + kind + " file.");
        Heading h;
        json.at("id").get_to(h.id);
        json.at("info").get_to(h.info);
        h.standards = standards_from_json(json.at("standards"));
        return h;
    });
}

Json upgraded(Json json) {
    return checked([&] {
        if (!json.is_object() || !json.contains("format_version")) throw Error("This is not a file of this program.");
        const int version = json["format_version"].get<int>();
        if (version > kFormatVersion || version < 1) throw Error("This file was made by a newer version of the program.");
        if (version == 1) { // only parts existed. They had no ID, and named the profile without its editions.
            json["id"] = "";
            json["info"] = json.at("part");
            json["standards"] = to_json(current_standards());
            json.erase("part"), json.erase("standards_profile");
            json["format_version"] = 2;
        }
        if (json["format_version"] == 2) { // parts had no design checks
            if (json.value("format", "") == "vulcano-part") json["checks"] = Json::array();
            json["format_version"] = 3;
        }
        return std::move(json);
    });
}

Json read_model(const std::filesystem::path &path, std::map<std::string, std::string> *files) {
    std::string content = read_file(path);
    if (content.rfind("PK", 0) == 0) {
        auto parts = unzip(content);
        if (!parts.count("model.json")) throw Error("\"" + to_utf8(path) + "\" is not a file of this program.");
        content = std::move(parts["model.json"]);
        if (files) *files = std::move(parts);
    }
    Json json = Json::parse(content, nullptr, false);
    if (json.is_discarded()) throw Error("\"" + to_utf8(path) + "\" is damaged, or not a file of this program.");
    return upgraded(std::move(json));
}

LinkState check_link(const Link &link, const std::filesystem::path &from) {
    const std::filesystem::path target = from.parent_path() / from_utf8(link.path);
    std::error_code error;
    if (!std::filesystem::is_regular_file(target, error)) return LinkState::Missing;
    try {
        const Json json = read_model(target);
        if (json.at("id").get<std::string>() != link.document) return LinkState::OtherDocument;
        return json.at("info").value("revision", "") == link.revision ? LinkState::Good : LinkState::OtherRevision;
    } catch (const std::exception &) {
        return LinkState::Unreadable;
    }
}

std::string describe(LinkState state, const Link &link) {
    const std::string file = "\"" + link.path + "\"";
    switch (state) {
    case LinkState::Good: return file + " is as expected.";
    case LinkState::Missing: return file + " is missing. Put it back, or choose its new place.";
    case LinkState::OtherDocument: return file + " is a different document with the same name.";
    case LinkState::OtherRevision: return file + " has another revision than \"" + link.revision + "\", which was used here.";
    case LinkState::Unreadable: break;
    }
    return file + " can't be read. It is damaged, or not a file of this program.";
}

Json to_json(const Assembly &a) {
    Json out = heading_json("vulcano-assembly", a.heading), components = Json::array(), joints = Json::array();
    for (const Component &c : a.components)
        components.push_back({{"id", c.id}, {"name", c.name}, {"link", link_json(c.link)}, {"origin", point(c.origin)}, {"x", point(c.x)}, {"y", point(c.y)}, {"fixed", c.fixed}});
    for (const Joint &j : a.joints)
        joints.push_back({{"id", j.id}, {"name", j.name}, {"type", j.type}, {"between", {{{"component", j.component[0]}, {"face", j.face[0]}}, {{"component", j.component[1]}, {"face", j.face[1]}}}}, {"values", j.values}});
    out["components"] = components, out["joints"] = joints, out["counters"] = a.counters, out["next_id"] = a.next_id;
    return out;
}

Assembly assembly_from_json(const Json &given) {
    const Json json = upgraded(given);
    return checked([&] {
        Assembly a;
        a.heading = heading_from_json(json, "vulcano-assembly");
        json.at("counters").get_to(a.counters), json.at("next_id").get_to(a.next_id);
        Names names{{}, {}, a.next_id};
        for (const Json &j : json.at("components")) {
            Component c{j.at("id").get<std::uint32_t>(), j.at("name").get<std::string>(), link_from(j.at("link")), point(j.at("origin")), point(j.at("x")), point(j.at("y")), j.at("fixed").get<bool>()};
            names.use(c.name, c.id);
            const auto dot = [](const Vec3 &p, const Vec3 &q) { return p.x * q.x + p.y * q.y + p.z * q.z; };
            if (std::abs(dot(c.x, c.x) - 1) > 1e-9 || std::abs(dot(c.y, c.y) - 1) > 1e-9 || std::abs(dot(c.x, c.y)) > 1e-9) throw Error("The axes of \"" + c.name + "\" must have length 1 and a right angle between them.");
            a.components.push_back(std::move(c));
        }
        const Names components = names;
        for (const Json &j : json.at("joints")) {
            Joint t;
            j.at("id").get_to(t.id), j.at("name").get_to(t.name);
            names.use(t.name, t.id);
            t.type = one_of(j.at("type").get<std::string>(), {"fixed", "revolute", "sliding", "cylindrical", "planar", "spherical", "screw", "gear", "rack"}, t.name);
            for (std::size_t i = 0; i < 2; ++i) {
                j.at("between").at(i).at("component").get_to(t.component[i]), j.at("between").at(i).at("face").get_to(t.face[i]);
                components.need(t.component[i], t.name);
            }
            if (t.component[0] == t.component[1]) throw Error("\"" + t.name + "\" joins \"" + t.component[0] + "\" to itself.");
            t.values = j.at("values");
            if (!t.values.is_object()) throw Error("\"" + t.name + "\" has no values.");
            a.joints.push_back(std::move(t));
        }
        return a;
    });
}

Json to_json(const Drawing &d) {
    Json out = heading_json("vulcano-drawing", d.heading), sheets = Json::array();
    for (const Sheet &s : d.sheets) {
        Json views = Json::array(), dimensions = Json::array();
        for (const View &v : s.views) views.push_back({{"id", v.id}, {"name", v.name}, {"type", v.type}, {"from", v.from}, {"at", {v.x, v.y}}, {"scale", v.scale}});
        for (const Dimension &m : s.dimensions) dimensions.push_back({{"id", m.id}, {"name", m.name}, {"view", m.view}, {"type", m.type}, {"faces", m.faces}, {"at", {m.x, m.y}}});
        sheets.push_back({{"id", s.id}, {"name", s.name}, {"size", s.size}, {"scale", s.scale}, {"views", views}, {"dimensions", dimensions}});
    }
    out["model"] = link_json(d.model), out["state"] = d.state, out["sheets"] = sheets, out["counters"] = d.counters, out["next_id"] = d.next_id;
    return out;
}

Drawing drawing_from_json(const Json &given) {
    const Json json = upgraded(given);
    return checked([&] {
        Drawing d;
        d.heading = heading_from_json(json, "vulcano-drawing");
        d.model = link_from(json.at("model"));
        json.at("state").get_to(d.state);
        if (d.state != "draft") throw Error("The state \"" + d.state + "\" is not possible yet. Drawings stay drafts until the rules are checked against the standards.");
        json.at("counters").get_to(d.counters), json.at("next_id").get_to(d.next_id);
        Names names{{}, {}, d.next_id};
        for (const Json &j : json.at("sheets")) {
            Sheet s;
            j.at("id").get_to(s.id), j.at("name").get_to(s.name), j.at("size").get_to(s.size), j.at("scale").get_to(s.scale);
            names.use(s.name, s.id);
            Names views{{}, {}, d.next_id};
            for (const Json &k : j.at("views")) {
                View v{k.at("id").get<std::uint32_t>(), k.at("name").get<std::string>(), "", k.at("from").get<std::string>(), finite(k.at("at").at(0)), finite(k.at("at").at(1)), k.at("scale").get<std::string>()};
                v.type = one_of(k.at("type").get<std::string>(), {"front", "back", "left", "right", "top", "bottom", "isometric", "section", "detail", "auxiliary", "partial", "broken"}, v.name);
                names.use(v.name, v.id);
                if (!v.from.empty()) views.need(v.from, v.name); // only an earlier view, so there are no circles
                views.use(v.name, v.id);
                s.views.push_back(std::move(v));
            }
            for (const Json &k : j.at("dimensions")) {
                Dimension m{k.at("id").get<std::uint32_t>(), k.at("name").get<std::string>(), k.at("view").get<std::string>(), "", k.at("faces").get<std::vector<std::string>>(), finite(k.at("at").at(0)), finite(k.at("at").at(1))};
                m.type = one_of(k.at("type").get<std::string>(), {"distance", "angle", "radius", "diameter"}, m.name);
                names.use(m.name, m.id), views.need(m.view, m.name);
                if (m.faces.empty() || m.faces.size() > 2) throw Error("\"" + m.name + "\" must refer to one or two faces.");
                s.dimensions.push_back(std::move(m));
            }
            d.sheets.push_back(std::move(s));
        }
        return d;
    });
}

void save(const Assembly &assembly, const std::filesystem::path &path) { write(assembly, path); }
void save(const Drawing &drawing, const std::filesystem::path &path) { write(drawing, path); }
Assembly load_assembly(const std::filesystem::path &path) { return assembly_from_json(read_model(path)); }
Drawing load_drawing(const std::filesystem::path &path) { return drawing_from_json(read_model(path)); }

} // namespace cad
