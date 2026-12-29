// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The file formats of assemblies and drawings. They are defined together with the part format, so that links between files don't
// change it later. The commands that edit them come with milestones M5 (drawings) and M6 (assemblies). docs/FILE-FORMAT.md
// describes all three.
#pragma once
#include "edge_ref.hpp"
#include "standards.hpp"

#include <cstdint>
#include <filesystem>

namespace cad {

// What every document has.
struct Heading {
    std::string id;                          // the same for all versions of a document
    std::map<std::string, std::string> info; // number, title, revision, author, ...
    Standards standards = current_standards();
};

// Points to another document. The path is relative to the file that contains the link, with "/" between folders.
struct Link {
    std::string document, path, revision;
};
enum class LinkState { Good, Missing, OtherDocument, OtherRevision, Unreadable };
LinkState check_link(const Link &link, const std::filesystem::path &from);
std::string describe(LinkState state, const Link &link);

struct Component { // one use of a part or assembly
    std::uint32_t id = 0;
    std::string name;
    Link link;
    Vec3 origin, x{1, 0, 0}, y{0, 1, 0}; // where its own coordinate system lies
    bool fixed = false;
};
struct Joint {
    std::uint32_t id = 0;
    std::string name, type;       // fixed, revolute, sliding, cylindrical, planar, spherical, screw, gear, rack
    std::string component[2], face[2]; // names as in the parts, such as "h/side"
    Json values = Json::object(); // limits, offsets, ratios; numbers or expressions
};
struct Assembly {
    Heading heading;
    std::vector<Component> components;
    std::vector<Joint> joints;
    std::map<std::string, int> counters;
    std::uint32_t next_id = 1;
};

struct View {
    std::uint32_t id = 0;
    std::string name, type, from; // front, top, section, detail, ...; "from" names the view it is derived from
    double x = 0, y = 0;          // its middle on the sheet, in mm from the lower left corner
    std::string scale;            // such as "1:2"; empty means the scale of the sheet
};
struct Dimension { // only refers to the model, so the value can't be wrong
    std::uint32_t id = 0;
    std::string name, view, type;   // distance, angle, radius, diameter
    std::vector<std::string> faces; // one or two
    double x = 0, y = 0;            // place of the text
};
struct Sheet {
    std::uint32_t id = 0;
    std::string name, size, scale; // the size is a name, such as "A3"; its measures come from the standards pack
    std::vector<View> views;
    std::vector<Dimension> dimensions;
};
struct Drawing {
    Heading heading;
    Link model;
    std::string state = "draft"; // only "draft" until M5: a person has to release a drawing
    std::vector<Sheet> sheets;
    std::map<std::string, int> counters;
    std::uint32_t next_id = 1;
};

Json to_json(const Assembly &assembly);
Json to_json(const Drawing &drawing);
// Both check everything and throw Error with the reason.
Assembly assembly_from_json(const Json &json);
Drawing drawing_from_json(const Json &json);

// Zip files with model.json, like parts. The endings are .vassembly and .vdrawing.
void save(const Assembly &assembly, const std::filesystem::path &path);
void save(const Drawing &drawing, const std::filesystem::path &path);
Assembly load_assembly(const std::filesystem::path &path);
Drawing load_drawing(const std::filesystem::path &path);

// Used by all three: the start of the file, reading model.json, and bringing older versions up to date.
constexpr int kFormatVersion = 3;
Json heading_json(const char *format, const Heading &heading);
Heading heading_from_json(const Json &json, const char *format);
Json read_model(const std::filesystem::path &path, std::map<std::string, std::string> *files = nullptr);
Json upgraded(Json json); // from any older version
std::string new_document_id(); // random

} // namespace cad
