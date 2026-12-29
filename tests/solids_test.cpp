// SPDX-License-Identifier: LGPL-2.1-or-later
// Sketch commands, extrude and revolve, compared with formulas.
#include "session.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

using namespace cad;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using std::numbers::pi;

namespace {

Outcome run(Session &s, const std::string &command) {
    const Json json = Json::parse(command);
    return json.is_array() ? s.run_all(json) : s.run(json);
}
Outcome must(Session &s, const std::string &command) {
    CAPTURE(command);
    const Outcome o = run(s, command);
    INFO(o.message);
    REQUIRE(o.ok);
    return o;
}
std::string refused(Session &s, const std::string &command) {
    CAPTURE(command);
    const std::string before = to_json(s.document()).dump();
    const Outcome o = run(s, command);
    REQUIRE_FALSE(o.ok);
    CHECK(to_json(s.document()).dump() == before);
    return o.message;
}
geometry::Measures measures(const Session &s) { return geometry::measure(s.document().body()); }
double volume(const Session &s) { return measures(s).volume; }
void sound(const Session &s) {
    for (const geometry::Issue &issue : geometry::check(s.document().body())) {
        INFO(issue.text);
        CHECK_FALSE(issue.error);
    }
    for (const Feature &f : s.document().features) {
        INFO(f.name << ": " << f.problem);
        CHECK(f.problem.empty());
    }
}
void near(const Vec3 &p, double x, double y, double z, double tolerance = 1e-5) {
    CHECK_THAT(p.x, WithinAbs(x, tolerance));
    CHECK_THAT(p.y, WithinAbs(y, tolerance));
    CHECK_THAT(p.z, WithinAbs(z, tolerance));
}

const std::string kRectangle = R"({"cmd":"sketch","name":"s","shapes":[{"shape":"rectangle","corner":[10,5],"size":[40,20]}]})";
std::string on(const std::string &plane, const std::string &more = "") {
    return R"({"cmd":"sketch","name":"s","plane":")" + plane + R"(",)" + more + R"("shapes":[{"shape":"rectangle","corner":[10,5],"size":[40,20]}]})";
}

} // namespace

TEST_CASE("Extruded solids are where they should be", "[solids]") {
    const struct {
        const char *plane, *more, *extrude;
        Vec3 low, high;
    } cases[] = {
        {"xy", "", R"("distance":7)", {10, 5, 0}, {50, 25, 7}},
        {"xz", "", R"("distance":7)", {10, -7, 5}, {50, 0, 25}}, // seen from the front, towards the viewer
        {"yz", "", R"("distance":7)", {0, 10, 5}, {7, 50, 25}},
        {"xy", R"("offset":3,)", R"("distance":7,"reverse":true)", {10, 5, -4}, {50, 25, 3}},
        {"xz", R"("offset":"-1 cm",)", R"("distance":7)", {10, 3, 5}, {50, 10, 25}},
        {"yz", "", R"("distance":8,"symmetric":true)", {-4, 10, 5}, {4, 50, 25}},
        {"xy", "", R"("distance":8,"second_distance":2)", {10, 5, -2}, {50, 25, 8}},
        {"xy", "", R"("distance":8,"second_distance":2,"reverse":true)", {10, 5, -8}, {50, 25, 2}},
    };
    for (const auto &c : cases) {
        CAPTURE(c.plane, c.more, c.extrude);
        Session s;
        must(s, on(c.plane, c.more));
        must(s, R"({"cmd":"extrude","sketch":"s",)" + std::string(c.extrude) + "}");
        const geometry::Measures m = measures(s);
        near(m.low, c.low.x, c.low.y, c.low.z), near(m.high, c.high.x, c.high.y, c.high.z);
        CHECK_THAT(m.volume, WithinAbs((c.high.x - c.low.x) * (c.high.y - c.low.y) * (c.high.z - c.low.z), 1e-6));
        CHECK(m.faces == 6);
        sound(s);
    }
}

TEST_CASE("Extruded faces are named after the sketch", "[solids]") {
    Session s;
    must(s, kRectangle);
    must(s, R"({"cmd":"extrude","name":"e","sketch":"s","distance":10})");
    CHECK(geometry::face_names(s.document().body()) == std::vector<std::string>{"e/end", "e/side(s/rectangle1_bottom)", "e/side(s/rectangle1_left)", "e/side(s/rectangle1_right)", "e/side(s/rectangle1_top)", "e/start"});
    must(s, R"x({"cmd":"fillet","name":"f","radius":3,"edges":[{"between":["e/end","e/side(s/rectangle1_right)"]}]})x");
    CHECK_THAT(volume(s), WithinAbs(8000 - 9 * (1 - pi / 4) * 20, 1e-5));
    // The rectangle grows and gets a hole. The fillet stays on its edge.
    must(s, R"([{"cmd":"edit","feature":"s","item":"rectangle1","set":{"size":[60,30]}},{"cmd":"draw","sketch":"s","shapes":[{"shape":"circle","centre":[30,20],"diameter":10}]}])");
    CHECK_THAT(volume(s), WithinAbs(18000 - 250 * pi - 9 * (1 - pi / 4) * 30, 1e-5));
    sound(s);
}

TEST_CASE("Outlines with holes, islands and arcs", "[solids]") {
    Session s;
    must(s, R"({"cmd":"sketch","name":"s","shapes":[{"shape":"rectangle","centre":[0,0],"size":[100,60]},{"shape":"circle","centre":[0,0],"diameter":40},{"shape":"circle","centre":[0,0],"diameter":20},
        {"shape":"line","name":"a","from":[-40,-5],"to":[-40,5]},{"shape":"arc","name":"b","centre":[-40,0],"from":[-40,5],"to":[-40,-5],"clockwise":true}]})");
    must(s, R"({"cmd":"extrude","sketch":"s","distance":10})");
    CHECK_THAT(volume(s), WithinAbs(10 * (6000 - 400 * pi + 100 * pi - 12.5 * pi), 1e-5));
    CHECK(measures(s).solids == 2);
    // Both pieces can be joined, cut and intersected in one go.
    must(s, R"([{"cmd":"box","name":"floor","corner":[-60,-40,-5],"size":[120,80,5]}])");
    CHECK_THAT(volume(s), WithinAbs(10 * (6000 - 312.5 * pi) + 48000, 1e-4));
    CHECK(measures(s).solids == 1);
    sound(s);
    Session cut;
    must(cut, R"({"cmd":"box","corner":[-60,-40,-5],"size":[120,80,20]})");
    must(cut, R"([{"cmd":"sketch","name":"s","shapes":[{"shape":"circle","centre":[-30,0],"diameter":20},{"shape":"circle","centre":[30,0],"diameter":20}]},{"cmd":"extrude","sketch":"s","through":true,"symmetric":true,"operation":"cut"}])");
    CHECK_THAT(volume(cut), WithinAbs(192000 - 200 * pi * 20, 1e-4));
    must(cut, R"([{"cmd":"undo"}])");
    must(cut, R"([{"cmd":"sketch","name":"s","shapes":[{"shape":"circle","centre":[-30,0],"diameter":20},{"shape":"circle","centre":[30,0],"diameter":20}]},{"cmd":"extrude","sketch":"s","distance":10,"operation":"intersect"}])");
    CHECK_THAT(volume(cut), WithinAbs(200 * pi * 10, 1e-4));
    sound(cut);
}

TEST_CASE("Revolved solids match Pappus and the textbook", "[solids]") {
    const struct {
        const char *what, *shapes, *revolve;
        double volume;
    } cases[] = {
        {"tube", R"({"shape":"rectangle","corner":[10,5],"size":[40,20]})", R"("axis":"y_axis")", pi * (2500 - 100) * 20},
        {"quarter of a tube", R"({"shape":"rectangle","corner":[10,5],"size":[40,20]})", R"("axis":"y_axis","angle":90)", pi * (2500 - 100) * 20 / 4},
        {"both ways", R"({"shape":"rectangle","corner":[10,5],"size":[40,20]})", R"("axis":"x_axis","angle":"30 deg","symmetric":true)", pi * (625 - 25) * 40 / 12},
        {"ring", R"({"shape":"circle","centre":[30,0],"diameter":10})", R"("axis":"y_axis")", 2 * pi * 30 * pi * 25},
        {"cone", R"({"shape":"line","from":[0,0],"to":[10,0]},{"shape":"line","from":[10,0],"to":[0,30]},{"shape":"line","name":"up","from":[0,30],"to":[0,0]})", R"("axis":"up")", pi * 100 * 30 / 3},
        {"ball", R"({"shape":"arc","centre":[0,0],"from":[0,-10],"to":[0,10]},{"shape":"line","from":[0,10],"to":[0,-10]})", R"("axis":"y_axis","reverse":true)", 4.0 / 3 * pi * 1000},
        {"left of the axis", R"({"shape":"rectangle","corner":[-50,5],"size":[40,20]})", R"("axis":"y_axis","angle":200)", pi * (2500 - 100) * 20 * 200 / 360},
        {"around a sloping guide", R"({"shape":"circle","centre":[30,0],"diameter":10},{"shape":"line","name":"guide","from":[0,0],"to":[10,10],"construction":true})", R"("axis":"guide")", 2 * pi * 30 / std::sqrt(2) * pi * 25},
    };
    for (const auto &c : cases) {
        CAPTURE(c.what);
        Session s;
        must(s, R"({"cmd":"sketch","name":"s","shapes":[)" + std::string(c.shapes) + "]}");
        must(s, R"({"cmd":"revolve","sketch":"s",)" + std::string(c.revolve) + "}");
        CHECK_THAT(volume(s), WithinAbs(c.volume, 1e-6 * c.volume));
        sound(s);
    }
    // The direction: counter-clockwise around y, seen against it, goes from x to -z.
    Session s;
    must(s, kRectangle);
    must(s, R"({"cmd":"revolve","name":"r","sketch":"s","axis":"y_axis","angle":90})");
    near(measures(s).low, 0, 5, -50, 1e-3), near(measures(s).high, 50, 25, 0, 1e-3);
    CHECK(geometry::face_names(s.document().body()) == std::vector<std::string>{"r/end", "r/side(s/rectangle1_bottom)", "r/side(s/rectangle1_left)", "r/side(s/rectangle1_right)", "r/side(s/rectangle1_top)", "r/start"});
    must(s, R"({"cmd":"edit","feature":"r","set":{"reverse":true}})");
    near(measures(s).low, 0, 5, 0, 1e-3), near(measures(s).high, 50, 25, 50, 1e-3);
}

TEST_CASE("Sketches on faces follow the face", "[solids]") {
    Session s;
    must(s, R"({"cmd":"box","name":"b","corner":[0,0,0],"size":[100,60,20]})");
    must(s, R"([{"cmd":"sketch","name":"s","plane":"b/top","shapes":[{"shape":"circle","centre":[30,20],"diameter":10}]},{"cmd":"extrude","name":"pocket","sketch":"s","distance":5,"operation":"cut"},
                {"cmd":"sketch","name":"t","plane":"b/front","shapes":[{"shape":"rectangle","corner":[10,5],"size":[20,10]}]},{"cmd":"extrude","name":"boss","sketch":"t","distance":8}])");
    CHECK_THAT(volume(s), WithinAbs(120000 - 125 * pi + 1600, 1e-4));
    near(measures(s).low, 0, -8, 0);
    must(s, R"({"cmd":"edit","feature":"b","set":{"size":[100,60,30]}})");
    CHECK_THAT(volume(s), WithinAbs(180000 - 125 * pi + 1600, 1e-4));
    sound(s);
    // On every side, y points up and the outside is towards the viewer.
    for (const auto &[face, low, high] : {std::tuple{"b/right", Vec3{100, 10, 5}, Vec3{108, 30, 15}}, {"b/left", Vec3{-8, -30, 5}, Vec3{0, -10, 15}}, {"b/back", Vec3{-30, 60, 5}, Vec3{-10, 68, 15}}}) {
        CAPTURE(face);
        Session side;
        must(side, R"({"cmd":"box","name":"b","corner":[0,0,0],"size":[100,60,20]})");
        must(side, R"({"cmd":"sketch","name":"s","plane":")" + std::string(face) + R"(","shapes":[{"shape":"rectangle","corner":[10,5],"size":[20,10]}]})");
        must(side, R"({"cmd":"extrude","sketch":"s","distance":8})");
        near(measures(side).low, std::min(0.0, low.x), std::min(0.0, low.y), 0), near(measures(side).high, std::max(100.0, high.x), std::max(60.0, high.y), 20);
    }
    CHECK_THAT(refused(s, R"({"cmd":"sketch","plane":"b/tpo","shapes":[]})"), ContainsSubstring("Did you mean \"b/top\"?"));
    CHECK_THAT(refused(s, R"x({"cmd":"sketch","plane":"pocket/side(s/circle1)","shapes":[]})x"), ContainsSubstring("is not flat"));
    Session empty;
    CHECK_THAT(refused(empty, R"({"cmd":"sketch","plane":"b/top","shapes":[]})"), ContainsSubstring("no body"));
}

TEST_CASE("Constraints with parameters drive the solid", "[solids]") {
    Session s;
    must(s, R"([{"cmd":"set_parameter","name":"w","value":"40 mm"},{"cmd":"set_parameter","name":"bore","value":"w / 4"},
        {"cmd":"sketch","name":"s","shapes":[{"shape":"line","name":"a","from":[0,0],"to":[38,1]},{"shape":"line","name":"b","from":[38,1],"to":[41,22]},{"shape":"line","name":"c","from":[41,22],"to":[2,19]},
          {"shape":"line","name":"d","from":[2,19],"to":[0,0]},{"shape":"circle","name":"h","centre":[18,11],"diameter":"bore"}],
         "constraints":[{"constraint":"horizontal","of":["a","c"]},{"constraint":"vertical","of":["b","d"]},{"constraint":"distance","name":"width","of":"a","value":"w"},{"constraint":"distance","name":"height","of":"b","value":"w / 2"},
          {"constraint":"diameter","of":"h","value":"bore"},{"constraint":"distance_x","of":["origin","h.centre"],"value":"w / 2"},{"constraint":"distance_y","of":["origin","h.centre"],"value":"w / 4"}]},
        {"cmd":"extrude","sketch":"s","distance":10}])");
    const Feature *f = s.document().find("s");
    CHECK(f->sketch->solution.freedom == 0);
    CHECK(f->args["constraints"].size() == 7 + 5); // three corners were joined, and both lines at the fourth to the origin
    CHECK(f->sketch->solution.repeated.empty());
    const auto expected = [](double w) { return 10 * (w * w / 2 - pi * w * w / 64); };
    CHECK_THAT(volume(s), WithinAbs(expected(40), 1e-6));
    for (const double w : {55.0, 400.0, 12.0, 40.0}) {
        must(s, R"({"cmd":"set_parameter","name":"w","value":")" + std::to_string(w) + R"( mm"})");
        CHECK_THAT(volume(s), WithinAbs(expected(w), 1e-9 * w * w * w + 1e-6));
        sound(s);
    }
    must(s, R"({"cmd":"edit","feature":"s","item":"height","set":{"value":30}})");
    CHECK_THAT(volume(s), WithinAbs(10 * (1200 - 25 * pi), 1e-6));
    CHECK_THAT(refused(s, R"({"cmd":"delete_parameter","name":"bore"})"), ContainsSubstring("\"s\" still uses the parameter \"bore\""));
    CHECK_THAT(refused(s, R"({"cmd":"draw","sketch":"s","constraints":[{"constraint":"distance","name":"again","of":"c","value":50}]})"), ContainsSubstring("contradict each other") && ContainsSubstring("again (50 mm)"));
    // A change that breaks the sketch is reported, and the sketch works again afterwards.
    must(s, R"({"cmd":"draw","sketch":"s","constraints":[{"constraint":"distance","name":"fixed_top","of":"c","value":40}]})");
    const Outcome broken = must(s, R"({"cmd":"set_parameter","name":"w","value":"50 mm"})");
    REQUIRE(broken.warnings.size() == 2);
    CHECK_THAT(broken.warnings[0], ContainsSubstring("s does not work") && ContainsSubstring("fixed_top (40 mm)"));
    CHECK_THAT(broken.warnings[1], ContainsSubstring("extrude1 does not work: s does not work"));
    must(s, R"({"cmd":"delete","feature":"s","items":"fixed_top"})");
    sound(s);
    CHECK_THAT(volume(s), WithinAbs(10 * (1500 - pi * 12.5 * 12.5 / 4), 1e-6));
}

TEST_CASE("The flange example is right", "[solids]") {
    Session s;
    const Json script = Json::parse(read_file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples/flange.json"), nullptr, true, true);
    const Outcome o = s.run_all(script["commands"]);
    INFO(o.message);
    REQUIRE(o.ok);
    CHECK(o.warnings.empty());
    for (const char *name : {"section", "bolts"}) CHECK(s.document().find(name)->sketch->solution.freedom == 0);
    // Rings, four holes, and the fillet around the neck: its section is a square corner minus a quarter circle (Pappus).
    const auto expected = [](double outside, double hub, double bore, double thickness, double height, double bolt) {
        const double r = 3, corner = r * r * (1 - pi / 4), out = r * (10 - 3 * pi) / (3 * (4 - pi));
        return pi / 4 * ((outside * outside - bore * bore) * thickness + (hub * hub - bore * bore) * (height - thickness) - 4 * bolt * bolt * thickness) + corner * 2 * pi * (hub / 2 + out);
    };
    CHECK_THAT(volume(s), WithinAbs(expected(120, 60, 40, 12, 35, 9), 0.01));
    must(s, R"([{"cmd":"set_parameter","name":"outside","value":"200 mm"},{"cmd":"set_parameter","name":"hub","value":"90 mm"},{"cmd":"set_parameter","name":"thickness","value":"20 mm"},{"cmd":"set_parameter","name":"bolt","value":"14 mm"}])");
    CHECK_THAT(volume(s), WithinAbs(expected(200, 90, 40, 20, 35, 14), 0.01));
    sound(s);
}

TEST_CASE("Sketch commands change only what they should", "[solids]") {
    Session s;
    must(s, kRectangle);
    must(s, R"({"cmd":"extrude","sketch":"s","distance":10})");
    const Outcome drawn = must(s, R"({"cmd":"draw","sketch":"s","shapes":[{"shape":"circle","centre":[20,15],"diameter":6},{"shape":"circle","centre":[40,15],"diameter":6}],"constraints":[{"constraint":"equal","of":["rectangle1_left","rectangle1_right"]}]})");
    CHECK(drawn.created == std::vector<std::string>{"s/circle1", "s/circle2", "s/equal1"});
    CHECK(drawn.warnings == std::vector<std::string>{"s: equal1 says nothing new, because other constraints already settle it."});
    must(s, R"({"cmd":"draw","sketch":"s","constraints":[{"constraint":"equal","of":["circle1","circle2"]},{"constraint":"diameter","of":"circle1","value":8}]})");
    CHECK_THAT(volume(s), WithinAbs(8000 - 2 * pi * 16 * 10, 1e-6));
    const Outcome deleted = must(s, R"({"cmd":"delete","feature":"s","items":["circle1","equal1"]})");
    CHECK(deleted.warnings == std::vector<std::string>{"s: equal2 and diameter1 were removed as well, because the shape is gone."});
    CHECK_THAT(volume(s), WithinAbs(8000 - pi * 16 * 10, 1e-6)); // the other one keeps its size
    must(s, R"({"cmd":"draw","sketch":"s","shapes":[{"shape":"circle","centre":[20,15],"diameter":6}]})");
    CHECK_FALSE(s.document().find("s")->args.dump().find("circle3") == std::string::npos); // names are not used again
    CHECK_THAT(refused(s, R"({"cmd":"delete","feature":"s","items":"rectangle1_top"})"), ContainsSubstring("part of the rectangle \"rectangle1\""));
    CHECK_THAT(refused(s, R"({"cmd":"edit","feature":"s","item":"circle9","set":{"diameter":5}})"), ContainsSubstring("nothing called \"circle9\""));
    CHECK_THAT(refused(s, R"({"cmd":"edit","feature":"s","item":"circle2","set":{"diameter":null}})"), ContainsSubstring("\"circle\" needs \"diameter\""));
    CHECK_THAT(refused(s, R"({"cmd":"edit","feature":"extrude1","item":"circle2","set":{"diameter":5}})"), ContainsSubstring("not a sketch"));
    CHECK_THAT(refused(s, R"({"cmd":"draw","sketch":"s","shapes":[{"shape":"circel","centre":[20,15],"diameter":6}]})"), ContainsSubstring("Did you mean \"circle\"?"));
    CHECK_THAT(refused(s, R"({"cmd":"draw","sketch":"s","shapes":[{"shape":"circle","centre":[20,15],"diameter":"5 deg"}]})"), ContainsSubstring("\"diameter\" must be a length"));
    CHECK_THAT(refused(s, R"({"cmd":"draw","sketch":"s","shapes":[{"shape":"line","name":"rectangle1_top","from":[0,0],"to":[1,1]}]})"), ContainsSubstring("used twice"));
}

TEST_CASE("Solids from sketches say what is wrong", "[solids]") {
    Session s;
    must(s, kRectangle);
    must(s, R"({"cmd":"sketch","name":"open","shapes":[{"shape":"line","from":[0,0],"to":[10,0]},{"shape":"line","from":[10,0],"to":[10,10]}]})"); // fine while drawing
    CHECK_THAT(refused(s, R"({"cmd":"extrude","sketch":"open","distance":5})"), ContainsSubstring("open: The outline is open at line1.start (0, 0)"));
    CHECK_THAT(refused(s, R"({"cmd":"extrude","sketch":"t","distance":5})"), ContainsSubstring("no sketch called \"t\""));
    CHECK_THAT(refused(s, R"({"cmd":"extrude","sketch":"s"})"), ContainsSubstring("needs \"distance\""));
    CHECK_THAT(refused(s, R"({"cmd":"extrude","sketch":"s","distance":-5})"), ContainsSubstring("Use \"reverse\""));
    CHECK_THAT(refused(s, R"({"cmd":"extrude","sketch":"s","through":true})"), ContainsSubstring("only works with"));
    CHECK_THAT(refused(s, R"({"cmd":"extrude","sketch":"s","distance":5,"operation":"cut"})"), ContainsSubstring("no body to cut"));
    CHECK_THAT(refused(s, R"({"cmd":"revolve","sketch":"s","axis":"rectangle1_lfet"})"), ContainsSubstring("Did you mean \"rectangle1_left\"?"));
    CHECK_THAT(refused(s, R"({"cmd":"revolve","sketch":"s","axis":"y_axis","angle":400})"), ContainsSubstring("at most 360 deg"));
    must(s, R"({"cmd":"sketch","name":"across","shapes":[{"shape":"circle","centre":[2,0],"diameter":10}]})");
    CHECK_THAT(refused(s, R"({"cmd":"revolve","sketch":"across","axis":"y_axis"})"), ContainsSubstring("3 mm on") && ContainsSubstring("7 mm on"));
    must(s, R"({"cmd":"extrude","name":"e","sketch":"s","distance":5})");
    must(s, R"({"cmd":"sketch","name":"late","shapes":[{"shape":"circle","centre":[0,0],"diameter":10}]})");
    CHECK_THAT(refused(s, R"({"cmd":"edit","feature":"e","set":{"sketch":"late"}})"), ContainsSubstring("no sketch called \"late\" before e"));
    const Outcome gone = must(s, R"({"cmd":"delete","feature":"s"})");
    REQUIRE(gone.warnings.size() == 1);
    CHECK_THAT(gone.warnings[0], ContainsSubstring("e does not work: There is no sketch called \"s\""));
}

TEST_CASE("Sketches between cuts don't split them, and only what changed is calculated", "[solids]") {
    Session s;
    must(s, R"([{"cmd":"box","name":"b","size":[100,60,20]},{"cmd":"hole","diameter":8,"at":[80,40,20]},{"cmd":"sketch","name":"s","shapes":[{"shape":"circle","name":"c","centre":[30,20],"diameter":10}]},
        {"cmd":"extrude","name":"e","sketch":"s","through":true,"operation":"cut"},{"cmd":"sketch","name":"unused","shapes":[{"shape":"circle","centre":[30,20],"diameter":10}]},{"cmd":"hole","diameter":6,"at":[60,40,20]},
        {"cmd":"sketch","name":"last","shapes":[]}])");
    const auto &f = s.document().features;
    CHECK((f[1].combined && f[3].combined && !f[5].combined));
    const double holes = pi * 20 * (16 + 9);
    CHECK_THAT(volume(s), WithinAbs(120000 - holes - pi * 500, 1e-5));
    CHECK(report_names(s.document()).at(f[5].id) == "hole1 to hole2, cut together");
    const auto *body = &s.document().body().get();
    const auto *solved = f[2].sketch.get();
    must(s, R"({"cmd":"edit","feature":"unused","item":"circle1","set":{"diameter":12}})"); // nothing depends on it
    CHECK(&s.document().body().get() == body);
    must(s, R"({"cmd":"edit","feature":"hole1","set":{"diameter":"8 mm"}})");
    CHECK(&s.document().body().get() == body);
    must(s, R"({"cmd":"edit","feature":"s","item":"c","set":{"diameter":12}})");
    CHECK(&s.document().body().get() != body);
    CHECK(s.document().features[2].sketch.get() != solved);
    CHECK_THAT(volume(s), WithinAbs(120000 - holes - pi * 720, 1e-5));
    must(s, R"({"cmd":"undo"})");
    CHECK(s.document().features[2].sketch.get() == solved);
    must(s, R"({"cmd":"delete","feature":"hole1"})");
    CHECK_THAT(volume(s), WithinAbs(120000 - pi * 20 * 9 - pi * 500, 1e-5));
    // A broken cut in the middle doesn't take the others with it.
    must(s, R"({"cmd":"set_parameter","name":"d","value":"10 mm"})");
    must(s, R"({"cmd":"edit","feature":"s","item":"c","set":{"diameter":"d"}})");
    const Outcome broken = must(s, R"({"cmd":"set_parameter","name":"d","value":"-1 mm"})");
    CHECK(broken.warnings.size() == 2);
    CHECK_THAT(volume(s), WithinAbs(120000 - pi * 20 * 9, 1e-5));
}

TEST_CASE("A saved sketch opens exactly as it was", "[solids]") {
    Session s;
    must(s, R"([{"cmd":"set_parameter","name":"w","value":"40 mm"},{"cmd":"sketch","name":"s","shapes":[{"shape":"line","name":"a","from":[0,0],"to":[38,1]},{"shape":"line","name":"b","from":[38,1],"to":[20,30]},{"shape":"line","name":"c","from":[20,30],"to":[0,0]}],
        "constraints":[{"constraint":"equal","of":["a","b","c"]},{"constraint":"distance","of":"a","value":"w"}]},{"cmd":"extrude","sketch":"s","distance":10}])"); // free to turn around the origin
    must(s, R"({"cmd":"set_parameter","name":"w","value":"70 mm"})");
    CHECK(s.document().find("s")->sketch->solution.freedom == 1);
    CHECK_THAT(volume(s), WithinAbs(10 * std::sqrt(3) / 4 * 4900, 1e-6));
    const std::string text = to_json(s.document()).dump();
    Document opened = document_from_json(Json::parse(text));
    rebuild(opened);
    CHECK(to_json(opened).dump() == text);
    for (std::size_t i = 0; i < 3; ++i) CHECK(opened.find("s")->sketch->solution.shapes[i].at == s.document().find("s")->sketch->solution.shapes[i].at);
    Json damaged = Json::parse(text);
    damaged["features"][0]["placed"]["a"]["now"] = {1, 2}; // of no use, so the sketch is solved from the drawing
    Document repaired = document_from_json(damaged);
    rebuild(repaired);
    CHECK_THAT(geometry::measure(repaired.body()).volume, WithinAbs(10 * std::sqrt(3) / 4 * 4900, 1e-6));
}
