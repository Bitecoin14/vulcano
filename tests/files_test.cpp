// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Our own files: saving, opening, older versions, links between files, and recovery after a crash.
#include "error.hpp"
#include "linked.hpp"
#include "session.hpp"
#include "step.hpp"

#include <algorithm>
#include <fstream>
#include <random>
#ifdef __linux__
#include <csignal>
#include <sys/resource.h>
#endif

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

using namespace cad;
namespace fs = std::filesystem;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;

namespace {

struct Folder { // a new, empty folder that is removed afterwards
    fs::path path = fs::temp_directory_path() / ("vulcano-test-" + std::to_string(std::random_device{}()));
    Folder() { fs::create_directories(path); }
    ~Folder() { fs::remove_all(path); }
};

Session sample() {
    Session s;
    const Outcome o = s.run_all(Json::parse(R"([{"cmd":"part","number":"A-1","title":"Test \"part\" \u00e9"},{"cmd":"set_parameter","name":"d","value":"6 mm"},
        {"cmd":"box","name":"plate","size":[100,60,20]},{"cmd":"hole","diameter":"d","at":[[20,20,20],[60,20,20]]},
        {"cmd":"fillet","radius":3,"edges":[{"between":["plate/top","plate/left"]}]}])"));
    REQUIRE(o.ok);
    return s;
}

std::string text(const Document &d) { return to_json(d).dump(); }
double volume(const Document &d) { return geometry::measure(d.body()).volume; }

} // namespace

TEST_CASE("A saved part opens as the same part", "[files]") {
    const Folder folder;
    const fs::path file = folder.path / fs::path(u8"Prüfstück 1.vpart");
    const Session s = sample();
    save(s.document(), file);
    const Document opened = load(file);
    CHECK(text(opened) == text(s.document()));
    CHECK(volume(opened) == volume(s.document()));
    CHECK(geometry::face_names(opened.body()) == geometry::face_names(s.document().body()));
    // Saving again keeps the previous version and leaves no other files.
    Session changed(opened);
    REQUIRE(changed.run(Json::parse(R"({"cmd":"delete","feature":"fillet1"})")).ok);
    save(changed.document(), file);
    CHECK(text(load(file)) == text(changed.document()));
    fs::path backup = file;
    backup += ".bak";
    CHECK(text(load(backup)) == text(opened));
    CHECK(std::distance(fs::directory_iterator(folder.path), fs::directory_iterator()) == 2);
}

TEST_CASE("A failed save leaves the old file alone", "[files]") {
    const Folder folder;
    const fs::path file = folder.path / "a.vpart";
    save(sample().document(), file);
    const std::string before = read_file(file);
    fs::create_directory(folder.path / "a.vpart.new"); // stands in the way of the new file
    CHECK_THROWS_MATCHES(save(Document(), file), Error, MessageMatches(ContainsSubstring("The previous file is unchanged")));
    CHECK(read_file(file) == before);
    CHECK_THROWS_AS(save(Document(), folder.path / "missing" / "a.vpart"), Error);
}

TEST_CASE("Damaged files are refused without a crash", "[files]") {
    const std::string good = text(sample().document());
    std::mt19937 random(1);
    int opened = 0, refused = 0;
    const auto open = [&](const std::string &content) {
        const Json json = Json::parse(content, nullptr, false);
        if (json.is_discarded()) {
            ++refused;
            return;
        }
        try {
            Document d = document_from_json(json);
            rebuild(d); // must not crash, whatever is in it
            ++opened;
        } catch (const Error &) {
            ++refused;
        }
    };
    for (int i = 0; i < 150; ++i) { // random bytes changed
        std::string bad = good;
        for (int k = 0; k < 1 + i % 3; ++k) bad[random() % bad.size()] = static_cast<char>(32 + random() % 95);
        open(bad);
    }
    for (std::size_t n = 0; n < good.size(); n += 1 + good.size() / 50) open(good.substr(0, n)); // cut short
    const std::function<void(Json &, const Json &)> wreck = [&](Json &root, const Json &value) { // each value replaced by one of the wrong kind
        const Json flat = root.flatten();
        for (const auto &[pointer, old] : flat.items()) {
            Json copy = root;
            copy[Json::json_pointer(pointer)] = value;
            open(copy.dump());
        }
    };
    Json root = Json::parse(good);
    for (const Json &value : {Json(nullptr), Json(-1), Json("x"), Json::array(), Json(1e300)}) wreck(root, value);
    CHECK(opened + refused > 300);
    CHECK(refused > 100);
    Json newer = root;
    newer["format_version"] = 99;
    CHECK_THROWS_MATCHES(document_from_json(newer), Error, MessageMatches(ContainsSubstring("newer version")));
}

TEST_CASE("Files from older versions still open", "[files]") {
    // Written by hand in the first format. Never change it: users have files like this.
    const char *const first = R"({"format":"vulcano-part","format_version":1,"naming_version":1,"units":{"length":"mm","angle":"deg"},"standards_profile":"ISO","part":{"number":"A-7"},
        "parameters":[{"name":"d","value":"6 mm"}],"features":[{"id":1,"name":"plate","type":"box","args":{"size":[100,60,20]}},{"id":2,"name":"hole1","type":"hole","args":{"diameter":"d","at":[20,20,20]}}],
        "counters":{"hole":1},"next_id":3})";
    const Folder folder;
    write_safely(folder.path / "old.vpart", first, false);
    const Document d = load(folder.path / "old.vpart");
    CHECK(d.part.at("number") == "A-7");
    CHECK(d.standards.editions == current_standards().editions);
    CHECK_THAT(volume(d), Catch::Matchers::WithinAbs(120000 - 3.14159265358979 * 9 * 20, 1e-6));
    const Session s{Document(d)};
    CHECK(s.document().id.size() == 32); // from now on it has one
    save(s.document(), folder.path / "new.vpart");
    CHECK(text(load(folder.path / "new.vpart")) == text(s.document()));
}

TEST_CASE("A document keeps its editions of the standards", "[files]") {
    CHECK(current_standards().editions.size() > 20);
    CHECK(current_standards().editions.at("ISO 2768") == "2026");
    Document d = sample().document();
    CHECK(other_editions(d.standards).empty());
    d.standards.editions["ISO 2768"] = "1989";
    d.standards.pack = "2020-01-01";
    const Document opened = document_from_json(to_json(d));
    CHECK(opened.standards.editions.at("ISO 2768") == "1989");
    CHECK(opened.standards.pack == "2020-01-01");
    CHECK(other_editions(opened.standards) == std::vector<std::string>{"ISO 2768:2026 instead of 1989"});
    Json other = to_json(d);
    other["standards"]["profile"] = "ASME";
    CHECK_THROWS_MATCHES(document_from_json(other), Error, MessageMatches(ContainsSubstring("\"ASME\"")));
}

TEST_CASE("Assemblies and drawings are stored and their links checked", "[files]") {
    const Folder folder;
    fs::create_directories(folder.path / "parts");
    Session part = sample();
    REQUIRE(part.run(Json::parse(R"({"cmd":"part","revision":"B"})")).ok);
    const fs::path file = folder.path / "parts" / "plate.vpart";
    save(part.document(), file);
    const Link link{part.document().id, "parts/plate.vpart", "B"};

    Assembly a;
    a.heading.id = new_document_id(), a.heading.info["title"] = "Two plates";
    a.components = {{1, "base", link, {}, {1, 0, 0}, {0, 1, 0}, true}, {2, "lid", link, {0, 0, 20}, {0, 1, 0}, {-1, 0, 0}, false}};
    a.joints = {{3, "pin", "revolute", {"base", "lid"}, {"hole1/side", "hole1/side"}, {{"limits", {0, "90 deg"}}}}};
    a.next_id = 4;
    save(a, folder.path / "a.vassembly");
    CHECK(to_json(load_assembly(folder.path / "a.vassembly")).dump() == to_json(a).dump());

    Drawing d;
    d.heading.id = new_document_id(), d.model = link;
    d.sheets = {{1, "sheet1", "A3", "1:1", {{2, "front1", "front", "", 100, 150, ""}, {3, "section1", "section", "front1", 250, 150, "2:1"}}, {{4, "d1", "front1", "diameter", {"hole1/side"}, 120, 170}}}};
    d.next_id = 5;
    save(d, folder.path / "d.vdrawing");
    CHECK(to_json(load_drawing(folder.path / "d.vdrawing")).dump() == to_json(d).dump());
    CHECK_THROWS_MATCHES(load_drawing(folder.path / "a.vassembly"), Error, MessageMatches(ContainsSubstring("not a drawing file")));
    CHECK_THROWS_MATCHES(load_assembly(file), Error, MessageMatches(ContainsSubstring("not an assembly file")));
    CHECK_THROWS_MATCHES(load(folder.path / "d.vdrawing"), Error, MessageMatches(ContainsSubstring("not a part file")));

    const fs::path from = folder.path / "a.vassembly";
    CHECK(check_link(link, from) == LinkState::Good);
    CHECK(check_link({link.document, "parts/other.vpart", "B"}, from) == LinkState::Missing);
    CHECK(check_link({"0123", link.path, "B"}, from) == LinkState::OtherDocument);
    CHECK(check_link({link.document, link.path, "A"}, from) == LinkState::OtherRevision);
    write_safely(file, "nonsense", false);
    CHECK(check_link(link, from) == LinkState::Unreadable);

    // Mistakes in the files are named.
    const auto assembly_with = [&](const char *pointer, const Json &value) {
        Json j = to_json(a);
        j[Json::json_pointer(pointer)] = value;
        try {
            assembly_from_json(j);
        } catch (const Error &e) {
            return std::string(e.what());
        }
        return std::string("(fine)");
    };
    CHECK_THAT(assembly_with("/joints/0/between/1/component", "top"), ContainsSubstring("\"pin\" refers to \"top\""));
    CHECK_THAT(assembly_with("/joints/0/between/1/component", "base"), ContainsSubstring("to itself"));
    CHECK_THAT(assembly_with("/joints/0/type", "glue"), ContainsSubstring("unknown type \"glue\""));
    CHECK_THAT(assembly_with("/components/1/name", "base"), ContainsSubstring("used twice"));
    CHECK_THAT(assembly_with("/components/1/x", {0, 2, 0}), ContainsSubstring("axes of \"lid\""));
    CHECK_THAT(assembly_with("/components/1/link/path", "C:/parts/plate.vpart"), ContainsSubstring("relative path"));
    Json released = to_json(d);
    released["state"] = "released";
    CHECK_THROWS_MATCHES(drawing_from_json(released), Error, MessageMatches(ContainsSubstring("stay drafts")));
    Json lost = to_json(d);
    lost["sheets"][0]["dimensions"][0]["view"] = "top1";
    CHECK_THROWS_MATCHES(drawing_from_json(lost), Error, MessageMatches(ContainsSubstring("\"d1\" refers to \"top1\"")));

    // No value of the wrong kind crashes the program.
    for (const Json &root : {to_json(a), to_json(d)}) {
        const Json flat = root.flatten();
        for (const auto &[pointer, old] : flat.items())
            for (const Json &value : {Json(nullptr), Json(-1), Json("x"), Json::array(), Json(1e300)}) {
                Json copy = root;
                copy[Json::json_pointer(pointer)] = value;
                try {
                    if (root["format"] == "vulcano-drawing") drawing_from_json(copy);
                    else assembly_from_json(copy);
                } catch (const Error &) {
                }
            }
    }
}

TEST_CASE("Work survives a crash", "[files]") {
    const Folder folder;
    const fs::path file = folder.path / "journal";
    Session s = sample();
    s.start_journal(file);
    for (const char *c : {R"({"cmd":"hole","diameter":4,"at":[80,40,20]})", R"({"cmd":"hole","diameter":-4,"at":[80,40,20]})", R"({"cmd":"set_parameter","name":"d","value":"8 mm"})",
                          R"({"cmd":"undo"})", R"({"cmd":"box","size":[5,5,40]})"})
        s.run(Json::parse(c));
    // The journal is complete after every step, so a copy taken now is what a crash would leave behind.
    const fs::path crashed = folder.path / "crashed";
    std::vector<std::string> report;

    fs::copy_file(file, crashed);
    CHECK(text(Session::recover(crashed, report).document()) == text(s.document()));
    CHECK(report == std::vector<std::string>{"4 of 4 steps were recovered."});

    // Stopped in the middle of a step: that step is left out and named.
    std::ofstream(crashed, std::ios::app | std::ios::binary) << R"({"begin":[{"cmd":"sphere","diameter":3}]})" << "\n";
    report.clear();
    CHECK(text(Session::recover(crashed, report).document()) == text(s.document()));
    REQUIRE(report.size() == 2);
    CHECK_THAT(report[1], ContainsSubstring("left out") && ContainsSubstring("sphere"));

    // Stopped in the middle of writing a line.
    fs::copy_file(file, crashed, fs::copy_options::overwrite_existing);
    std::ofstream(crashed, std::ios::app | std::ios::binary) << R"({"begin":[{"cmd":"sph)";
    report.clear();
    CHECK(text(Session::recover(crashed, report).document()) == text(s.document()));
    CHECK(report.size() == 1);

    s.saved(); // the steps so far are in the part file now
    report.clear();
    CHECK(text(Session::recover(file, report).document()) == text(s.document()));
    CHECK(report[0] == "0 of 0 steps were recovered.");
    s.close_journal();
    CHECK_FALSE(fs::exists(file));
    CHECK_THROWS_AS(Session::recover(file, report), Error);
}

TEST_CASE("Work goes on when the journal can't be written", "[files]") {
    const Folder folder;
    Session s = sample();
    CHECK_THROWS_AS(s.start_journal(folder.path / "missing" / "journal"), Error);
    CHECK(s.run(Json::parse(R"({"cmd":"box","size":[5,5,40]})")).ok);

    s.start_journal(folder.path / "journal", true);
    CHECK(Journal::read(folder.path / "journal").unsaved);
    CHECK(s.saved().empty());
    CHECK_FALSE(Journal::read(folder.path / "journal").unsaved);
#ifdef __linux__
    // A full disk: files may not grow beyond what the journal has now.
    rlimit before{};
    getrlimit(RLIMIT_FSIZE, &before);
    const auto old = std::signal(SIGXFSZ, SIG_IGN);
    const rlimit full{fs::file_size(folder.path / "journal"), before.rlim_max};
    setrlimit(RLIMIT_FSIZE, &full);
    const Outcome first = s.run(Json::parse(R"({"cmd":"box","size":[5,5,41]})")), second = s.run(Json::parse(R"({"cmd":"box","size":[5,5,42]})"));
    setrlimit(RLIMIT_FSIZE, &before);
    std::signal(SIGXFSZ, old);
    CHECK(first.ok);
    REQUIRE(first.warnings.size() == 1);
    CHECK_THAT(first.warnings[0], ContainsSubstring("Save your work now") && ContainsSubstring("disk may be full"));
    CHECK(second.ok);
    CHECK(second.warnings.empty()); // said once
#endif
}

TEST_CASE("STEP files contain the same part", "[files]") {
    const Folder folder;
    const Session s = sample();
    const fs::path file = folder.path / fs::path(u8"Prüfstück é.step");
    const io::StepReport report = io::export_step(s.document().body(), file, {"A-1", "Pr\u00fcfst\u00fcck \\ 'x' \"y\" \U0001F529", "B", "Zo\u00eb"});
    CHECK_THAT(report.read_back.volume, Catch::Matchers::WithinRel(volume(s.document()), 1e-6));
    const std::string content = read_file(file);
    CHECK(std::all_of(content.begin(), content.end(), [](unsigned char c) { return c < 0x7F; }));
    std::string line; // without the line breaks that OCCT adds in long lines
    for (const char c : content)
        if (c != '\n' && c != '\r') line += c;
    for (const char *wanted : {"AP242", "SI_UNIT(.MILLI.,.METRE.)", R"(FILE_NAME('Pr\X2\00FC\X0\fst)", R"(('Zo\X2\00EB\X0\'))", "PRODUCT_DEFINITION_FORMATION('B'",
                               R"(PRODUCT('A-1','Pr\X2\00FC\X0\fst\X2\00FC\X0\ck \X2\005C\X0\ ''x'' "y" \X4\0001F529\X0\')"}) {
        CAPTURE(wanted);
        CHECK(line.find(wanted) != std::string::npos);
    }
    CHECK_THROWS_AS(io::export_step(geometry::Shape(), file, {}), Error);
    CHECK_THROWS_AS(io::export_step(s.document().body(), folder.path / "missing" / "a.step", {}), Error);
    CHECK(std::distance(fs::directory_iterator(folder.path), fs::directory_iterator()) == 1); // nothing half-finished is left
}
