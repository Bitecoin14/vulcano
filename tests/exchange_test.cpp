// SPDX-License-Identifier: LGPL-2.1-or-later
// Files from and for other programs, and the native file with imported geometry and stored results.
#include "base64.hpp"
#include "error.hpp"
#include "perf.hpp"
#include "session.hpp"
#include "step.hpp"
#include "stl.hpp"
#include "zip.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>
#include <random>
#include <set>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

using namespace cad;
namespace fs = std::filesystem;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using std::numbers::pi;

namespace {

struct Folder { // a new, empty folder that is removed afterwards
    fs::path path = fs::temp_directory_path() / ("vulcano-exchange-" + std::to_string(std::random_device{}()));
    Folder() { fs::create_directories(path); }
    ~Folder() { fs::remove_all(path); }
};

Session made(const char *commands) {
    Session s;
    const Outcome o = s.run_all(Json::parse(commands));
    INFO(o.message);
    REQUIRE(o.ok);
    return s;
}
Outcome must(Session &s, const Json &command) {
    const Outcome o = command.is_array() ? s.run_all(command) : s.run(command);
    INFO(o.message);
    REQUIRE(o.ok);
    return o;
}
std::string refused(Session &s, const Json &command) {
    const Outcome o = s.run(command);
    REQUIRE_FALSE(o.ok);
    return o.message;
}
double volume(const Document &d) { return geometry::measure(d.body()).volume; }
std::string text(const Document &d) { return to_json(d).dump(); }
void write(const fs::path &path, const std::string &content) { std::ofstream(path, std::ios::binary) << content; }

const char *const kBlock = R"([{"cmd":"box","name":"b","size":[100,60,20]},{"cmd":"hole","diameter":10,"at":[50,30,20]}])";
constexpr double kBlockVolume = 120000 - pi * 500;

// A cube with a side of 10, as text, written by hand.
std::string cube_text() {
    const int p[8][3] = {{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}, {0, 0, 10}, {10, 0, 10}, {10, 10, 10}, {0, 10, 10}};
    const int t[12][3] = {{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}, {0, 1, 5}, {0, 5, 4}, {1, 2, 6}, {1, 6, 5}, {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7}};
    std::string out = "solid cube\n";
    for (const auto &c : t) {
        out += " facet normal 0 0 0\n  outer loop\n";
        for (const int i : c) out += "   vertex " + std::to_string(p[i][0]) + ".0 " + std::to_string(p[i][1]) + "e0 +" + std::to_string(p[i][2]) + "\n";
        out += "  endloop\n endfacet\n";
    }
    return out + "endsolid cube\n";
}

int events(perf::Subsystem subsystem) {
    int n = 0;
    for (const perf::Event &e : perf::Recorder::instance().snapshot()) n += e.subsystem == subsystem;
    return n;
}

} // namespace

TEST_CASE("Base64 matches the examples in RFC 4648", "[exchange]") {
    for (const auto &[plain, coded] : {std::pair{"", ""}, {"f", "Zg=="}, {"fo", "Zm8="}, {"foo", "Zm9v"}, {"foob", "Zm9vYg=="}, {"fooba", "Zm9vYmE="}, {"foobar", "Zm9vYmFy"}}) {
        CHECK(to_base64(plain) == coded);
        CHECK(from_base64(coded) == plain);
    }
    std::string all;
    for (int i = 0; i < 256; ++i) all += static_cast<char>(i);
    CHECK(from_base64(to_base64(all)) == all);
    CHECK_THROWS_AS(from_base64("Zg="), Error);
    CHECK_THROWS_AS(from_base64("Z*=="), Error);
}

TEST_CASE("Zip archives survive packing and refuse tricks", "[exchange]") {
    std::string noise, zeros(100000, '\0');
    std::mt19937 random(3);
    for (int i = 0; i < 5000; ++i) noise += static_cast<char>(random());
    const std::vector<std::pair<std::string, std::string>> entries{{"model.json", "{}"}, {"empty", ""}, {"assets/\u00e9.step", zeros}, {"noise", noise}};
    const std::string packed = zip(entries);
    CHECK(zip(entries) == packed);
    CHECK(packed.size() < 6000);
    const auto back = unzip(packed);
    REQUIRE(back.size() == 4);
    for (const auto &[name, content] : entries) CHECK(back.at(name) == content);

    for (const char *name : {"../evil", "a/../../evil", "/etc/evil", "C:evil", "a\\b", "", "a/.."}) {
        CAPTURE(name);
        CHECK_THROWS_MATCHES(unzip(zip({{name, "x"}})), Error, MessageMatches(ContainsSubstring("not allowed")));
    }
    CHECK_THROWS_MATCHES(unzip(zip({{"a", "1"}, {"a", "2"}})), Error, MessageMatches(ContainsSubstring("twice")));
    std::string bomb = zip({{"a", zeros}});
    const std::size_t directory = bomb.rfind("PK\x01\x02");
    for (std::size_t i = 0; i < 4; ++i) bomb[directory + 24 + i] = '\x7F'; // says that it unpacks to 2 GB
    CHECK_THROWS_MATCHES(unzip(bomb), Error, MessageMatches(ContainsSubstring("larger than 1 GB")));
    // Damage anywhere is either noticed or changes nothing.
    int noticed = 0;
    for (std::size_t i = 0; i < packed.size(); i += 7) {
        std::string bad = packed;
        bad[i] = static_cast<char>(bad[i] ^ 0x55);
        try {
            const auto content = unzip(bad);
            for (const auto &[name, value] : content)
                if (back.count(name)) CHECK(back.at(name) == value);
        } catch (const Error &) {
            ++noticed;
        }
        if (i % 5 == 0) CHECK_THROWS_AS(unzip(packed.substr(0, i)), Error);
    }
    CHECK(noticed > 600);
}

TEST_CASE("An imported STEP file is the same solid", "[exchange]") {
    const Folder folder;
    const fs::path file = folder.path / fs::path(u8"Block \u00e9.step");
    io::export_step(made(kBlock).document().body(), file, {"B-1", "Block", "", ""});
    Session s;
    const Json import{{"cmd", "import"}, {"name", "block"}, {"file", to_utf8(file)}};
    CHECK(must(s, import).warnings.empty());
    CHECK_THAT(volume(s.document()), WithinRel(kBlockVolume, 1e-9));
    const auto names = geometry::face_names(s.document().body());
    CHECK(names.size() == 7);
    CHECK(std::all_of(names.begin(), names.end(), [](const std::string &n) { return n.rfind("block/face", 0) == 0; }));
    for (const geometry::Issue &issue : geometry::check(s.document().body())) CHECK_FALSE(issue.error);
    CHECK(s.document().features[0].args["file"] == to_utf8(file.filename())); // no folder names in the part
    CHECK(text(s.document()).find(to_base64("ISO-10303")) == std::string::npos);

    // It can be worked on like anything else, and is only read once.
    perf::Recorder::instance().clear();
    must(s, Json::parse(R"([{"cmd":"hole","name":"h","diameter":8,"at":[20,20,20]},{"cmd":"box","corner":[100,0,0],"size":[10,60,20]}])"));
    CHECK_THAT(volume(s.document()), WithinRel(kBlockVolume - pi * 320 + 12000, 1e-9));
    CHECK(events(perf::Subsystem::ImportExport) == 0);
    must(s, {{"cmd", "import"}, {"file", to_utf8(file)}, {"operation", "intersect"}});
    CHECK_THAT(volume(s.document()), WithinRel(kBlockVolume - pi * 320, 1e-9));

    // The unit in the file counts.
    std::string content = read_file(file);
    const std::string unit = "SI_UNIT(.MILLI.,.METRE.)";
    REQUIRE(content.find(unit) != std::string::npos);
    content.replace(content.find(unit), unit.size(), "SI_UNIT(.CENTI.,.METRE.)");
    Session bigger;
    must(bigger, {{"cmd", "import"}, {"file", "x.step"}, {"content", to_base64(content)}});
    CHECK_THAT(volume(bigger.document()), WithinRel(kBlockVolume * 1000, 1e-9));

    CHECK_THAT(refused(s, {{"cmd", "import"}, {"file", to_utf8(folder.path / "missing.step")}}), ContainsSubstring("Could not open"));
    CHECK_THAT(refused(s, {{"cmd", "import"}, {"file", "a.txt"}, {"content", to_base64("hello")}}), ContainsSubstring("neither a STEP nor an STL file"));
    CHECK_THAT(refused(s, {{"cmd", "import"}, {"file", "a.step"}, {"content", to_base64("ISO-10303-21;\nHEADER;\nnonsense")}}), ContainsSubstring("STEP file"));
    CHECK_THAT(refused(s, {{"cmd", "import"}, {"file", to_utf8(file)}, {"unit", "cm"}}), ContainsSubstring("its own unit"));
}

TEST_CASE("Damaged STEP files don't crash the program", "[exchange-damaged]") {
    const Folder folder;
    const fs::path file = folder.path / "a.step";
    io::export_step(made(kBlock).document().body(), file, {"B-1", "Block", "", ""});
    const std::string good = read_file(file);
    std::mt19937 random(5);
    int opened = 0, failed = 0;
    for (int i = 0; i < 60; ++i) {
        std::string bad = good;
        if (i % 3 == 0) bad.resize(random() % bad.size());
        else
            for (int k = 0; k < 1 + i % 5; ++k) bad[random() % bad.size()] = static_cast<char>(32 + random() % 95);
        Session s;
        const Outcome o = s.run({{"cmd", "import"}, {"file", "a.step"}, {"content", to_base64(bad)}});
        ++(o.ok ? opened : failed);
        if (!o.ok) CHECK_THAT(o.message, ContainsSubstring("STEP") || ContainsSubstring("neither"));
    }
    CHECK(opened + failed == 60);
    CHECK(failed > 10);
}

TEST_CASE("STL files are read as a mesh", "[exchange]") {
    const std::string cube = cube_text();
    const geometry::Mesh mesh = io::read_stl(cube);
    CHECK(mesh.points.size() == 8);
    CHECK(mesh.triangles.size() == 12);
    const geometry::MeshMeasures m = geometry::measure(mesh);
    CHECK_THAT(m.volume, WithinAbs(1000, 1e-9));
    CHECK_THAT(m.area, WithinAbs(600, 1e-9));
    CHECK((m.open == 0 && m.pieces == 1 && m.high.x == 10 && m.low.z == 0));
    CHECK(io::read_stl(io::to_stl(mesh)).triangles == mesh.triangles); // text and binary say the same

    Session s = made(kBlock);
    const double before = volume(s.document());
    CHECK(must(s, {{"cmd", "import"}, {"name", "scan"}, {"file", "cube.stl"}, {"content", to_base64(cube)}, {"unit", "in"}}).warnings.empty());
    CHECK_THAT(geometry::measure(*s.document().find("scan")->imported->mesh).volume, WithinRel(1000 * 25.4 * 25.4 * 25.4, 1e-9));
    CHECK(volume(s.document()) == before); // it lies next to the body
    must(s, Json::parse(R"({"cmd":"hole","diameter":8,"at":[20,20,20]})"));
    CHECK_THAT(volume(s.document()), WithinRel(kBlockVolume - pi * 320, 1e-9));

    std::string open = cube;
    open.erase(open.find(" facet"), open.find("endfacet") + 9 - open.find(" facet"));
    const Outcome o = must(s, {{"cmd", "import"}, {"file", "open.stl"}, {"content", to_base64(open)}});
    REQUIRE(o.warnings.size() == 1);
    CHECK_THAT(o.warnings[0], ContainsSubstring("not closed: 3 sides"));
    CHECK_THAT(refused(s, {{"cmd", "import"}, {"file", "a.stl"}, {"content", to_base64(cube)}, {"operation", "cut"}}), ContainsSubstring("only triangles"));
    CHECK_THROWS_MATCHES(io::read_stl("solid x\nfacet\nvertex 1 2 a\n"), Error, MessageMatches(ContainsSubstring("\"a\" is not a coordinate")));
    CHECK_THROWS_MATCHES(io::read_stl(cube.substr(0, cube.size() / 2)), Error, MessageMatches(ContainsSubstring("damaged") || ContainsSubstring("cut short")));
    CHECK_THROWS_AS(io::read_stl(io::to_stl(mesh).substr(0, 300)), Error);
}

TEST_CASE("Exported triangles keep to the tolerance", "[exchange]") {
    const Folder folder;
    const fs::path file = folder.path / "a.stl";
    const Session ball = made(R"([{"cmd":"sphere","diameter":40,"centre":[5,6,7]}])");
    std::size_t before = 0;
    for (const double tolerance : {0.5, 0.05, 0.005}) {
        CAPTURE(tolerance);
        const io::StlReport report = io::export_stl(ball.document().body(), file, {tolerance, 0.5});
        const geometry::Mesh mesh = io::read_stl(read_file(file));
        const geometry::MeshMeasures m = geometry::measure(mesh);
        CHECK((m.open == 0 && m.pieces == 1));
        CHECK(mesh.triangles.size() > 2 * before);
        CHECK(mesh.triangles.size() == report.triangles);
        before = mesh.triangles.size();
        CHECK(report.deviation <= tolerance);
        // The corners lie on the sphere, and the middles of the triangles at most the tolerance below it.
        double off = 0, deep = 0;
        const auto radius = [](double x, double y, double z) { return std::hypot(x - 5, y - 6, z - 7); };
        for (const Vec3 &p : mesh.points) off = std::max(off, std::abs(radius(p.x, p.y, p.z) - 20));
        for (const auto &t : mesh.triangles) {
            const Vec3 &a = mesh.points[t[0]], &b = mesh.points[t[1]], &c = mesh.points[t[2]];
            deep = std::max(deep, 20 - radius((a.x + b.x + c.x) / 3, (a.y + b.y + c.y) / 3, (a.z + b.z + c.z) / 3));
        }
        CHECK(off < 1e-5);
        CHECK(deep <= tolerance * 1.001);
        const double exact = 4.0 / 3 * pi * 8000;
        CHECK((m.volume < exact && m.volume > exact - tolerance * 4 * pi * 400));
    }
    // Holes, fillets, seams, cones and several pieces are closed as well.
    for (const char *script : {R"([{"cmd":"box","name":"b","size":[100,60,20]},{"cmd":"hole","name":"h","diameter":20,"at":[50,30,20]},{"cmd":"fillet","radius":2,"edges":[{"between":["b/top","h/side"]},{"between":["b/top","b/left"]}]}])",
                               R"([{"cmd":"sketch","name":"s","shapes":[{"shape":"line","from":[0,0],"to":[10,0]},{"shape":"line","from":[10,0],"to":[0,30]},{"shape":"line","from":[0,30],"to":[0,0]}]},{"cmd":"revolve","sketch":"s","axis":"y_axis"}])",
                               R"([{"cmd":"box","size":[10,10,10]},{"cmd":"cylinder","diameter":5,"height":9,"centre":[30,0,0],"direction":[1,1,1]}])",
                               R"([{"cmd":"sketch","name":"s","shapes":[{"shape":"circle","centre":[30,0],"diameter":10}]},{"cmd":"revolve","sketch":"s","axis":"y_axis"}])"}) {
        CAPTURE(script);
        const Session s = made(script);
        io::export_stl(s.document().body(), file, {});
        const geometry::MeshMeasures m = geometry::measure(io::read_stl(read_file(file)));
        const geometry::Measures exact = geometry::measure(s.document().body());
        CHECK(m.open == 0);
        CHECK(m.pieces == static_cast<std::size_t>(exact.solids));
        CHECK_THAT(m.volume, WithinAbs(exact.volume, 0.05 * exact.area));
    }
    const std::string kept = read_file(file);
    CHECK_THROWS_MATCHES(io::export_stl(ball.document().body(), file, {0, 0.5}), Error, MessageMatches(ContainsSubstring("tolerance must be between")));
    CHECK(read_file(file) == kept);
    CHECK(std::distance(fs::directory_iterator(folder.path), fs::directory_iterator()) == 1);
}

TEST_CASE("A part keeps its imported files", "[exchange]") {
    const Folder folder;
    const fs::path source = folder.path / "block.step", stl = folder.path / "cube.stl", file = folder.path / "a.vpart", journal = folder.path / "journal";
    io::export_step(made(kBlock).document().body(), source, {"B-1", "Block", "", ""});
    write(stl, cube_text());
    Session s;
    s.start_journal(journal);
    must(s, {{"cmd", "import"}, {"name", "block"}, {"file", to_utf8(source)}});
    must(s, {{"cmd", "import"}, {"name", "scan"}, {"file", to_utf8(stl)}});
    must(s, Json::parse(R"({"cmd":"hole","diameter":8,"at":[20,20,20]})"));
    save(s.document(), file);
    const std::string step = read_file(source);
    fs::remove(source), fs::remove(stl);

    const auto parts = unzip(read_file(file));
    CHECK(parts.at("assets/block.step") == step);
    CHECK(parts.at("assets/scan.stl") == cube_text());
    const Document opened = load(file);
    CHECK(text(opened) == text(s.document()));
    CHECK(volume(opened) == volume(s.document()));
    CHECK(opened.find("scan")->imported->mesh->triangles.size() == 12);

    // Recovery doesn't need the files either, neither from the steps nor from the start of the journal.
    std::vector<std::string> report;
    CHECK(text(Session::recover(journal, report).document()) == text(s.document()));
    CHECK(report[0] == "3 of 3 steps were recovered.");
    s.saved();
    CHECK(volume(Session::recover(journal, report).document()) == volume(s.document()));

    std::vector<std::pair<std::string, std::string>> without;
    for (const auto &[name, content] : parts)
        if (name != "assets/block.step") without.emplace_back(name, content);
    write(file, zip(without));
    CHECK_THROWS_MATCHES(load(file), Error, MessageMatches(ContainsSubstring("lacks \"assets/block.step\"")));
}

TEST_CASE("Opening a part doesn't calculate it again", "[exchange]") {
    const Folder folder;
    const fs::path file = folder.path / "a.vpart";
    const char *script = R"([{"cmd":"box","name":"b","size":[100,60,20]},{"cmd":"sketch","name":"s","plane":"b/top","offset":-5,"shapes":[{"shape":"circle","name":"c","centre":[30,20],"diameter":10}]},
        {"cmd":"extrude","name":"e","sketch":"s","distance":15,"operation":"cut"},{"cmd":"hole","name":"away","diameter":5,"at":[500,0,0]},{"cmd":"set_parameter","name":"r","value":"2 mm"},
        {"cmd":"fillet","name":"f","radius":"r","edges":[{"between":["b/top","b/left"]}]},{"cmd":"sketch","name":"t","shapes":[{"shape":"circle","centre":[0,0],"diameter":10}]}])";
    Session s = made(script);
    save(s.document(), file);
    perf::Recorder::instance().clear();
    const Document opened = load(file);
    CHECK(events(perf::Subsystem::Boolean) == 0);
    CHECK(events(perf::Subsystem::Fillet) == 0);
    CHECK(text(opened) == text(s.document()));
    CHECK(volume(opened) == volume(s.document()));
    CHECK(geometry::face_names(opened.body()) == geometry::face_names(s.document().body()));
    for (std::size_t i = 0; i < opened.features.size(); ++i) {
        const Feature &a = opened.features[i], &b = s.document().features[i];
        CAPTURE(a.name);
        CHECK((a.problem == b.problem && a.warnings == b.warnings && (a.sketch != nullptr) == (b.sketch != nullptr)));
    }
    CHECK_FALSE(opened.find("away")->warnings.empty());
    CHECK(opened.find("s")->sketch->frame.origin.z == s.document().find("s")->sketch->frame.origin.z);
    // The faces have the right names: every edge can still be found where it was.
    for (const std::string &face : geometry::face_names(opened.body())) {
        const auto a = geometry::edges_of(opened.body(), face), b = geometry::edges_of(s.document().body(), face);
        REQUIRE(a.size() == b.size());
        for (const EdgeRef &e : a) CHECK(std::any_of(b.begin(), b.end(), [&](const EdgeRef &o) { return std::hypot(e.position.x - o.position.x, e.position.y - o.position.y, e.position.z - o.position.z) < 1e-9 && e.faces == o.faces; }));
    }
    // Work goes on from there, at the end and in the middle.
    Session again{Document(opened)};
    for (const char *c : {R"({"cmd":"hole","diameter":6,"at":[80,40,20]})", R"({"cmd":"edit","feature":"s","item":"c","set":{"diameter":14}})", R"({"cmd":"set_parameter","name":"r","value":"3 mm"})",
                          R"({"cmd":"chamfer","distance":1,"edges":[{"between":["b/bottom","b/left"]}]})", R"({"cmd":"edit","feature":"f","set":{"edges":[{"between":["b/top","b/right"]}]}})", R"({"cmd":"undo"})"}) {
        CAPTURE(c);
        must(s, Json::parse(c)), must(again, Json::parse(c));
        CHECK_THAT(volume(again.document()), WithinRel(volume(s.document()), 1e-12));
        CHECK(text(again.document()) == text(s.document()));
    }

    // A stored shape that belongs to another model is ignored.
    auto parts = unzip(read_file(file));
    const auto replace = [&](const char *part, const std::string &from, const std::string &to) {
        auto changed = parts;
        std::string &content = changed.at(part);
        REQUIRE(content.find(from) != std::string::npos);
        content.replace(content.find(from), from.size(), to);
        write(file, zip({changed.begin(), changed.end()}));
        perf::Recorder::instance().clear();
        const double v = volume(load(file));
        CHECK(events(perf::Subsystem::Boolean) > 0);
        return v;
    };
    const double rounding = 4 * (1 - pi / 4) * 60;
    CHECK_THAT(replace("model.json", "\"2 mm\"", "\"4 mm\""), WithinAbs(120000 - pi * 25 * 15 - 4 * rounding, 1e-4));
    CHECK_THAT(replace("cache/state.json", "\"kernel\":\"", "\"kernel\":\"9."), WithinAbs(120000 - pi * 25 * 15 - rounding, 1e-4));
    parts.at("cache/b.bin").resize(500);
    write(file, zip({parts.begin(), parts.end()}));
    CHECK_THAT(volume(load(file)), WithinAbs(120000 - pi * 25 * 15 - rounding, 1e-4));
    write(file, to_json(s.document()).dump()); // plain JSON, written by hand or by another tool
    CHECK(text(load(file)) == text(s.document()));
}
