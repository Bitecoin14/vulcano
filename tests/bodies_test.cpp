// SPDX-License-Identifier: LGPL-2.1-or-later
// Parts with several bodies (feature SM-03). All volumes come from formulas.
#include "error.hpp"
#include "inspect.hpp"
#include "perf.hpp"
#include "session.hpp"
#include "step.hpp"
#include "stl.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <filesystem>
#include <numbers>

using namespace cad;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using std::numbers::pi;

namespace {

Outcome run(Session &s, const char *command) {
    const Json json = Json::parse(command);
    return json.is_array() ? s.run_all(json) : s.run(json);
}
Outcome must(Session &s, const char *command) {
    CAPTURE(command);
    Outcome o = run(s, command);
    INFO(o.message);
    REQUIRE(o.ok);
    return o;
}
std::string refused(Session &s, const char *command) {
    CAPTURE(command);
    const std::string before = to_json(s.document()).dump();
    const Outcome o = run(s, command);
    REQUIRE_FALSE(o.ok);
    CHECK(to_json(s.document()).dump() == before);
    return o.message;
}

std::vector<std::string> names(const Document &d) {
    std::vector<std::string> out;
    for (const Body &b : d.bodies()) out.push_back(b.name);
    return out;
}
geometry::Shape shape(const Document &d, const std::string &name) {
    for (const Body &b : d.bodies())
        if (b.name == name) return b.shape;
    FAIL("There is no body called " << name);
    return {};
}
double volume(const Document &d, const std::string &name) { return geometry::measure(shape(d, name)).volume; }

void sound(const Document &d) {
    for (const Body &b : d.bodies())
        for (const geometry::Issue &issue : geometry::check(b.shape)) {
            INFO(b.name << ": " << issue.text);
            CHECK_FALSE(issue.error);
        }
}
std::size_t booleans() {
    const auto all = perf::Recorder::instance().snapshot();
    return static_cast<std::size_t>(std::count_if(all.begin(), all.end(), [](const perf::Event &e) { return e.subsystem == perf::Subsystem::Boolean; }));
}

// A plate and a post that stands in it.
constexpr const char *kTwo = R"([{"cmd":"box","name":"plate","size":[100,60,20]},{"cmd":"cylinder","name":"post","diameter":10,"height":50,"centre":[50,30,0],"operation":"new"}])";
using Names = std::vector<std::string>;

} // namespace

TEST_CASE("Bodies stay separate until they are combined", "[bodies]") {
    Session s;
    must(s, kTwo);
    CHECK(names(s.document()) == Names{"plate", "post"});
    CHECK_THAT(volume(s.document(), "plate"), WithinAbs(120000, 1e-6));
    CHECK_THAT(volume(s.document(), "post"), WithinAbs(pi * 25 * 50, 1e-6));
    CHECK_THAT(geometry::measure(s.document().body()).volume, WithinAbs(120000 + pi * 25 * 50, 1e-6));

    // Each change goes to one body.
    must(s, R"({"cmd":"hole","name":"h","diameter":4,"at":[50,30,20],"body":"plate"})");
    CHECK_THAT(volume(s.document(), "plate"), WithinAbs(120000 - pi * 4 * 20, 1e-6));
    CHECK_THAT(volume(s.document(), "post"), WithinAbs(pi * 25 * 50, 1e-6));
    must(s, R"({"cmd":"box","name":"foot","size":[4,4,10],"corner":[0,0,-10],"body":"plate"})");
    CHECK_THAT(volume(s.document(), "plate"), WithinAbs(120000 - pi * 4 * 20 + 160, 1e-6));

    // The faces say which body a fillet belongs to.
    must(s, R"({"cmd":"chamfer","name":"c","distance":1,"edges":[{"between":["post/top","post/side"]}]})");
    CHECK(s.document().find("c")->args["body"] == "post");
    const double tip = pi * 25 * 49 + pi / 3 * (25 + 20 + 16);
    CHECK_THAT(volume(s.document(), "post"), WithinAbs(tip, 1e-6));
    must(s, R"({"cmd":"edit","feature":"c","set":{"edges":[{"between":["plate/top","plate/left"]}]}})");
    CHECK(s.document().find("c")->args["body"] == "plate");
    CHECK_THAT(volume(s.document(), "post"), WithinAbs(pi * 25 * 50, 1e-6));
    CHECK_THAT(volume(s.document(), "plate"), WithinAbs(120000 - pi * 4 * 20 + 160 - 30, 1e-6));
    sound(s.document());
}

TEST_CASE("Bodies are joined, cut and intersected", "[bodies]") {
    const double post = pi * 25 * 50, inside = pi * 25 * 20, more = pi * 25 * 30;
    const struct {
        const char *command;
        double plate, higher; // the volume, and when the plate is 30 mm high instead of 20
        bool keeps;
    } cases[] = {
        {R"({"cmd":"combine","name":"x","body":"plate","tools":"post"})", 120000 + post - inside, 180000 + post - more, false},
        {R"({"cmd":"combine","name":"x","body":"plate","tools":["post"],"operation":"cut"})", 120000 - inside, 180000 - more, false},
        {R"({"cmd":"combine","name":"x","body":"plate","tools":["post"],"operation":"intersect"})", inside, more, false},
        {R"({"cmd":"combine","name":"x","body":"plate","tools":["post"],"operation":"cut","keep":true})", 120000 - inside, 180000 - more, true},
        {R"({"cmd":"combine","name":"x","body":"plate","tools":["post"],"keep":true})", 120000 + post - inside, 180000 + post - more, true},
    };
    for (const auto &c : cases) {
        CAPTURE(c.command);
        Session s;
        must(s, kTwo);
        must(s, c.command);
        CHECK(names(s.document()) == (c.keeps ? Names{"plate", "post"} : Names{"plate"}));
        CHECK_THAT(volume(s.document(), "plate"), WithinAbs(c.plate, 1e-6 * c.plate));
        if (c.keeps) CHECK_THAT(volume(s.document(), "post"), WithinAbs(post, 1e-6));
        sound(s.document());
        must(s, R"({"cmd":"undo"})");
        CHECK(names(s.document()) == Names{"plate", "post"});
        must(s, R"({"cmd":"redo"})");
        // It follows when an earlier feature changes.
        must(s, R"({"cmd":"edit","feature":"plate","set":{"size":[100,60,30]}})");
        CHECK_THAT(volume(s.document(), "plate"), WithinAbs(c.higher, 1e-6 * c.higher));
    }
    Session s; // two equal cylinders that cross (Steinmetz)
    must(s, R"([{"cmd":"cylinder","name":"a","diameter":10,"height":40,"centre":[0,0,-20]},{"cmd":"cylinder","name":"b","diameter":10,"height":40,"centre":[-20,0,0],"direction":"x","operation":"new"},
                {"cmd":"combine","body":"b","tools":"a","operation":"intersect"}])");
    CHECK(names(s.document()) == Names{"b"});
    CHECK_THAT(volume(s.document(), "b"), WithinAbs(16.0 / 3 * 125, 1e-3));
}

TEST_CASE("Messages about bodies", "[bodies]") {
    Session s;
    CHECK_THAT(refused(s, R"({"cmd":"combine","body":"a","tools":"b"})"), ContainsSubstring("There is no body yet"));
    must(s, kTwo);
    CHECK_THAT(refused(s, R"({"cmd":"hole","diameter":4,"at":[50,30,20]})"), ContainsSubstring("There are 2 bodies: plate") && ContainsSubstring("Add \"body\""));
    CHECK_THAT(refused(s, R"({"cmd":"box","size":[1,1,1]})"), ContainsSubstring("\"operation\": \"new\""));
    CHECK_THAT(refused(s, R"({"cmd":"hole","diameter":4,"at":[50,30,20],"body":"plat"})"), ContainsSubstring("Did you mean \"plate\"?"));
    CHECK_THAT(refused(s, R"({"cmd":"box","size":[1,1,1],"operation":"new","body":"plate"})"), ContainsSubstring("leave out \"body\""));
    CHECK_THAT(refused(s, R"({"cmd":"combine","body":"plate","tools":"plate"})"), ContainsSubstring("named twice"));
    CHECK_THAT(refused(s, R"({"cmd":"combine","body":"plate","tools":["post","pots"]})"), ContainsSubstring("Did you mean \"post\"?"));
    CHECK_THAT(refused(s, R"({"cmd":"fillet","radius":1,"edges":[{"between":["plate/top","plate/left"]},{"face":"post/top"}]})"), ContainsSubstring("different bodies"));
    CHECK_THAT(refused(s, R"({"cmd":"fillet","radius":1,"edges":[{"face":"post/topp"}]})"), ContainsSubstring("Did you mean \"post/top\"?"));
    must(s, R"({"cmd":"combine","name":"x","body":"plate","tools":["post"],"operation":"cut","keep":true})"); // now both have a face "post/side"
    CHECK_THAT(refused(s, R"({"cmd":"chamfer","distance":1,"edges":[{"face":"post/side"}]})"), ContainsSubstring("several bodies: plate") && ContainsSubstring("Add \"body\""));
    must(s, R"({"cmd":"chamfer","distance":1,"edges":[{"between":["post/side","plate/top"]}]})"); // only the plate has this edge's faces
    must(s, R"({"cmd":"combine","name":"y","body":"plate","tools":["post"]})");
    CHECK_THAT(refused(s, R"({"cmd":"hole","diameter":4,"at":[50,30,20],"body":"post"})"), ContainsSubstring("no body called \"post\" at this point"));
    must(s, R"({"cmd":"hole","diameter":4,"at":[20,30,20]})"); // only one is left
    // Without the last combination there are two again. The hole says so and waits.
    const Outcome o = must(s, R"({"cmd":"delete","feature":"y"})");
    REQUIRE(o.warnings.size() == 1);
    CHECK_THAT(o.warnings[0], ContainsSubstring("hole1 does not work: There are 2 bodies"));
}

TEST_CASE("Sketches find their face among several bodies", "[bodies]") {
    Session s;
    must(s, kTwo);
    must(s, R"([{"cmd":"sketch","name":"k","plane":"post/top","shapes":[{"shape":"rectangle","centre":[50,30],"size":[2,2]}]},{"cmd":"extrude","name":"key","sketch":"k","distance":3,"body":"post"}])");
    CHECK_THAT(volume(s.document(), "post"), WithinAbs(pi * 25 * 50 + 12, 1e-6));
    must(s, R"({"cmd":"extrude","name":"slot","sketch":"k","through":true,"operation":"cut","body":"plate"})"); // a cut goes down from the face
    CHECK_THAT(volume(s.document(), "plate"), WithinAbs(120000 - 80, 1e-6));
    must(s, R"({"cmd":"extrude","name":"pin","sketch":"k","distance":5,"operation":"new"})");
    CHECK(names(s.document()) == Names{"plate", "post", "pin"});
    CHECK_THAT(volume(s.document(), "pin"), WithinAbs(20, 1e-9));
    CHECK_THAT(refused(s, R"({"cmd":"extrude","sketch":"k","through":true,"operation":"new"})"), ContainsSubstring("\"through\" only works"));
    CHECK_THAT(refused(s, R"({"cmd":"sketch","plane":"post/topp","shapes":[]})"), ContainsSubstring("post/top"));
    must(s, R"({"cmd":"edit","feature":"post","set":{"height":60}})");
    CHECK(s.document().find("k")->sketch->frame.origin.z == 60);
    sound(s.document());
}

TEST_CASE("Changing one body leaves the others alone", "[bodies]") {
    Session s;
    must(s, kTwo);
    must(s, R"([{"cmd":"hole","name":"p1","diameter":4,"at":[10,10,20],"body":"plate"},{"cmd":"hole","name":"q1","diameter":2,"at":[50,30,50],"body":"post"},
                {"cmd":"hole","name":"p2","diameter":4,"at":[20,10,20],"body":"plate"},{"cmd":"hole","name":"q2","diameter":2,"at":[45,30,40],"direction":"x","body":"post"}])");
    const double plate = 120000 - 2 * pi * 4 * 20;
    CHECK_THAT(volume(s.document(), "plate"), WithinAbs(plate, 1e-6));
    const auto *before = &shape(s.document(), "plate").get();
    perf::Recorder::instance().clear();
    must(s, R"({"cmd":"edit","feature":"q1","set":{"depth":5}})");
    CHECK(&shape(s.document(), "plate").get() == before);
    const std::size_t used = booleans();
    CHECK(used > 0);
    perf::Recorder::instance().clear();
    must(s, R"({"cmd":"edit","feature":"p1","set":{"diameter":6}})");
    CHECK(booleans() == used); // two cuts each time, not four
    CHECK_THAT(volume(s.document(), "plate"), WithinAbs(120000 - pi * (9 + 4) * 20, 1e-6));
}

TEST_CASE("A combination that fails keeps both bodies", "[bodies]") {
    Session s;
    must(s, R"([{"cmd":"set_parameter","name":"x","value":"50 mm"},{"cmd":"box","name":"plate","size":[100,60,20]},{"cmd":"cylinder","name":"post","diameter":10,"height":50,"centre":["x",30,0],"operation":"new"},
                {"cmd":"combine","name":"both","body":"plate","tools":"post","operation":"intersect"},{"cmd":"hole","name":"h","diameter":2,"at":[50,30,20],"body":"plate"}])");
    CHECK_THAT(volume(s.document(), "plate"), WithinAbs(pi * (25 - 1) * 20, 1e-6));
    const Outcome o = must(s, R"({"cmd":"set_parameter","name":"x","value":"500 mm"})");
    REQUIRE(o.warnings.size() == 1);
    CHECK_THAT(o.warnings[0], ContainsSubstring("both does not work: The two bodies have no volume in common"));
    CHECK(names(s.document()) == Names{"plate", "post"});
    CHECK_THAT(volume(s.document(), "plate"), WithinAbs(120000 - pi * 20, 1e-6));
    must(s, R"({"cmd":"edit","feature":"h","set":{"diameter":4}})"); // work goes on around it
    CHECK(names(s.document()) == Names{"plate", "post"});
    CHECK_THAT(volume(s.document(), "plate"), WithinAbs(120000 - pi * 4 * 20, 1e-6));
    must(s, R"({"cmd":"set_parameter","name":"x","value":"50 mm"})");
    CHECK(names(s.document()) == Names{"plate"});
    CHECK_THAT(volume(s.document(), "plate"), WithinAbs(pi * (25 - 4) * 20, 1e-6));
}

TEST_CASE("Parts with several bodies are saved, opened and exported", "[bodies]") {
    const std::filesystem::path folder = std::filesystem::temp_directory_path() / "vulcano-bodies-test";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    const char *const more = R"([{"cmd":"box","name":"block","size":[20,20,20],"corner":[100,0,0],"operation":"new"},{"cmd":"box","name":"rod","size":[4,4,40],"corner":[108,8,-10],"operation":"new"},
        {"cmd":"combine","name":"bore","body":"block","tools":"rod","operation":"cut"},{"cmd":"combine","name":"seat","body":"plate","tools":"post","operation":"cut","keep":true},
        {"cmd":"sketch","name":"k","plane":"block/top","shapes":[{"shape":"circle","centre":[103,3],"diameter":2}]},{"cmd":"extrude","name":"pin","sketch":"k","distance":5,"body":"block"}])";
    Session s;
    must(s, kTwo), must(s, more);
    const double plate = 120000 - pi * 25 * 20, post = pi * 25 * 50, block = 8000 - 16 * 20 + pi * 5;
    CHECK(names(s.document()) == Names{"plate", "post", "block"});
    CHECK_THAT(volume(s.document(), "block"), WithinAbs(block, 1e-6));
    sound(s.document());

    const auto file = folder / "a.vpart";
    save(s.document(), file);
    perf::Recorder::instance().clear();
    Session opened{load(file)};
    CHECK(booleans() == 0);
    CHECK(names(opened.document()) == names(s.document()));
    CHECK(to_json(opened.document()).dump() == to_json(s.document()).dump());
    for (const char *command : {R"({"cmd":"hole","diameter":3,"at":[10,10,20],"body":"plate"})", R"({"cmd":"edit","feature":"rod","set":{"size":[6,6,40]}})", R"({"cmd":"edit","feature":"post","set":{"diameter":12}})",
                                R"({"cmd":"edit","feature":"k","item":"circle1","set":{"diameter":3}})", R"({"cmd":"delete","feature":"bore"})", R"({"cmd":"undo"})"}) {
        CAPTURE(command);
        must(s, command), must(opened, command);
        REQUIRE(names(opened.document()) == names(s.document()));
        for (const Body &b : s.document().bodies()) CHECK_THAT(volume(opened.document(), b.name), WithinAbs(geometry::measure(b.shape).volume, 1e-6));
    }

    // The post touches its seat, and the block touches the plate. All stay separate solids in the exported files.
    Session t;
    must(t, kTwo), must(t, more);
    const double all = plate + post + block;
    const io::StepReport step = io::export_step(t.document().body(), folder / "a.step", {"A", "", "", ""});
    CHECK(step.read_back.solids == 3);
    CHECK_THAT(step.read_back.volume, WithinAbs(all, 1e-6 * all));
    const io::StlReport stl = io::export_stl(t.document().body(), folder / "a.stl", {0.01});
    CHECK_THAT(stl.volume, WithinAbs(all, 1e-3 * all));
    const geometry::Mesh back = io::read_stl(read_file(folder / "a.stl"));
    const geometry::MeshMeasures m = geometry::measure(back);
    CHECK(m.open == 0);
    CHECK(m.crowded > 0); // around the post, where two closed bodies touch
    CHECK_THAT(m.volume, WithinAbs(stl.volume, 1e-5 * all));
    CHECK_THAT(geometry::inspect(t.document().body(), "post/top").area, WithinAbs(pi * 25, 1e-6));
    std::filesystem::remove_all(folder);
}

TEST_CASE("A value of the wrong kind is reported and nothing else happens", "[bodies]") {
    Session s;
    must(s, R"([{"cmd":"set_parameter","name":"d","value":"10 mm"},{"cmd":"box","name":"plate","size":[100,60,20]},{"cmd":"sketch","name":"k","shapes":[{"shape":"circle","centre":[50,30],"diameter":"d"}]},
                {"cmd":"sketch","name":"n","plane":"plate/top","shapes":[{"shape":"circle","centre":[20,30],"diameter":"d"}]},
                {"cmd":"extrude","name":"e","sketch":"k","distance":"3 * d","operation":"new"},{"cmd":"hole","name":"h","diameter":"d","at":[80,30,20],"body":"plate"}])");
    const Outcome o = must(s, R"({"cmd":"set_parameter","name":"d","value":"10 deg"})");
    CHECK(o.warnings.size() == 4); // two sketches, the extrusion and the hole
    CHECK(names(s.document()) == Names{"plate"});
    CHECK_THAT(volume(s.document(), "plate"), WithinAbs(120000, 1e-6));
    must(s, R"({"cmd":"set_parameter","name":"d","value":"4 mm"})");
    CHECK_THAT(volume(s.document(), "e"), WithinAbs(pi * 4 * 12, 1e-6));
}
