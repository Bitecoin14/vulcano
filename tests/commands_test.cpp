// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Basic shapes against formulas, and every command: it runs, can be undone and redone, and a wrong one changes nothing.
#include "error.hpp"
#include "inspect.hpp"
#include "perf.hpp"
#include "session.hpp"

#include <cmath>
#include <map>
#include <numbers>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

using namespace cad;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using std::numbers::pi;

namespace {

Json parse(const char *text) { return Json::parse(text); }

void must(Session &s, const char *command) {
    CAPTURE(command);
    const Json json = parse(command);
    const Outcome o = json.is_array() ? s.run_all(json) : s.run(json);
    INFO(o.message);
    REQUIRE(o.ok);
}

std::string refused(Session &s, const char *command) {
    CAPTURE(command);
    const std::string before = to_json(s.document()).dump();
    const std::size_t steps = s.undo_steps();
    const Json json = parse(command);
    const Outcome o = json.is_array() ? s.run_all(json) : s.run(json);
    REQUIRE_FALSE(o.ok);
    CHECK(to_json(s.document()).dump() == before); // a refused command changes nothing
    CHECK(s.undo_steps() == steps);
    return o.message;
}

double volume(const Session &s) { return geometry::measure(s.document().body()).volume; }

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

constexpr const char *kPlate = R"({"cmd": "box", "name": "plate", "size": [100, 60, 20]})";

} // namespace

TEST_CASE("Solids have the volume from the textbook", "[geometry]") {
    const struct {
        const char *what, *commands;
        double volume;
    } cases[] = {
        {"box", R"([{"cmd":"box","size":[100,60,20]}])", 120000},
        {"cylinder", R"([{"cmd":"cylinder","diameter":10,"height":30,"direction":[1,2,3]}])", pi * 25 * 30},
        {"sphere", R"([{"cmd":"sphere","diameter":20}])", 4.0 / 3 * pi * 1000},
        {"cone", R"([{"cmd":"cone","diameter":12,"height":20,"direction":[0,1,1]}])", pi * 36 * 20 / 3},
        {"truncated cone, upside down", R"([{"cmd":"cone","diameter":12,"top_diameter":20,"height":30}])", pi * 30 / 3 * (36 + 60 + 100)},
        {"torus", R"([{"cmd":"torus","diameter":30,"thickness":8,"direction":"x"}])", 2 * pi * pi * 15 * 16},
        {"chamfer with two distances", R"([{"cmd":"box","name":"b","size":[100,60,20]},{"cmd":"chamfer","distance":6,"second_distance":2,"side":"b/top","edges":[{"between":["b/top","b/right"]}]}])", 120000 - 6 * 60},
        {"chamfer with an angle", R"([{"cmd":"box","name":"b","size":[100,60,20]},{"cmd":"chamfer","distance":4,"angle":30,"side":"b/right","edges":[{"between":["b/top","b/right"]}]}])", 120000 - 16 * std::tan(pi / 6) / 2 * 60},
        {"overlapping boxes", R"([{"cmd":"box","size":[10,10,10]},{"cmd":"box","corner":[5,5,5],"size":[10,10,10]}])", 2000 - 125},
        {"boxes side by side", R"([{"cmd":"box","size":[10,10,10]},{"cmd":"box","corner":[10,0,0],"size":[5,10,10]}])", 1500},
        {"box in common with a sphere", R"([{"cmd":"box","size":[10,10,10]},{"cmd":"sphere","diameter":20,"operation":"intersect"}])", 4.0 / 3 * pi * 1000 / 8},
        {"cut by a box", R"([{"cmd":"box","size":[10,10,10]},{"cmd":"box","corner":[5,5,5],"size":[10,10,10],"operation":"cut"}])", 875},
        {"through hole", R"([{"cmd":"box","size":[100,60,20]},{"cmd":"hole","diameter":10,"at":[50,30,20]}])", 120000 - pi * 25 * 20},
        {"blind hole", R"([{"cmd":"box","size":[100,60,20]},{"cmd":"hole","diameter":10,"at":[50,30,20],"depth":5}])", 120000 - pi * 25 * 5},
        {"two equal holes that cross (Steinmetz)", R"([{"cmd":"box","size":[40,40,40]},{"cmd":"hole","diameter":10,"at":[20,20,40]},{"cmd":"hole","diameter":10,"at":[0,20,20],"direction":"x"}])",
         64000 - 2 * pi * 25 * 40 + 16.0 / 3 * 125},
        {"fillet on one edge", R"([{"cmd":"box","name":"b","size":[100,60,20]},{"cmd":"fillet","radius":5,"edges":[{"between":["b/top","b/right"]}]}])", 120000 - 25 * (1 - pi / 4) * 60},
        {"chamfer on one edge", R"([{"cmd":"box","name":"b","size":[100,60,20]},{"cmd":"chamfer","distance":3,"edges":[{"between":["b/top","b/right"]}]}])", 120000 - 4.5 * 60},
        {"fillet around a hole's rim (Pappus)", R"([{"cmd":"box","name":"b","size":[100,60,20]},{"cmd":"hole","name":"h","diameter":20,"at":[50,30,20]},{"cmd":"fillet","radius":2,"edges":[{"between":["b/top","h/side"]}]}])",
         // area of the removed corner, times the path of its centre of gravity
         120000 - pi * 100 * 20 - 4 * (1 - pi / 4) * 2 * pi * (10 + 2 * (10 - 3 * pi) / (3 * (4 - pi)))},
    };
    for (const auto &c : cases) {
        CAPTURE(c.what);
        Session s;
        must(s, c.commands);
        CHECK_THAT(volume(s), WithinAbs(c.volume, 1e-6 * c.volume));
        sound(s);
    }
}

TEST_CASE("Boxes that lie in one plane are joined without a seam", "[geometry]") {
    Session s;
    must(s, R"([{"cmd":"box","name":"a","size":[10,10,10]},{"cmd":"box","name":"b","corner":[10,0,0],"size":[5,10,10]}])");
    CHECK(geometry::measure(s.document().body()).faces == 6);
    CHECK(geometry::face_names(s.document().body()) == std::vector<std::string>{"a/back", "a/bottom", "a/front", "a/left", "a/top", "b/right"});
}

TEST_CASE("The M1 bracket is right", "[geometry]") {
    Session s;
    const Json script = Json::parse(read_file(std::filesystem::path(__FILE__).parent_path().parent_path() / "examples/bracket.json"), nullptr, true, true);
    const Outcome o = s.run_all(script["commands"]);
    INFO(o.message);
    REQUIRE(o.ok);
    CHECK(o.warnings.empty());
    sound(s);
    const double expected = 90000 - 6 * pi * 16 * 10 + 64 * (1 - pi / 4) * 60 - 2 * 60;
    CHECK_THAT(volume(s), WithinAbs(expected, 1e-3));
    // A new size: every feature follows, and the fillet stays in its corner.
    must(s, R"({"cmd":"set_parameter","name":"thickness","value":"12 mm"})");
    sound(s);
    const double thicker = 100 * 60 * 12 + 12 * 60 * 48 - 6 * pi * 16 * 12 + 64 * (1 - pi / 4) * 60 - 2 * 60;
    CHECK_THAT(volume(s), WithinAbs(thicker, 1e-3));
}

TEST_CASE("Every command runs, undoes, redoes and fails cleanly", "[commands]") {
    const char *start = R"([{"cmd":"box","name":"plate","size":[100,60,20]},{"cmd":"set_parameter","name":"free","value":"7 mm"},{"cmd":"set_parameter","name":"used","value":"5 mm"},
                            {"cmd":"hole","name":"first","diameter":"used","at":[20,20,20]},
                            {"cmd":"sketch","name":"outline","shapes":[{"shape":"rectangle","corner":[40,20],"size":[30,30]}]},
                            {"cmd":"set_check","name":"small","measure":"size","at_most":"2 * free + 100 mm"}])";
    const std::map<std::string, std::pair<const char *, const char *>> examples{
        {"box", {R"({"cmd":"box","size":[10,10,40]})", R"({"cmd":"box","size":[10,-10,40]})"}},
        {"cylinder", {R"({"cmd":"cylinder","diameter":10,"height":40,"centre":[50,30,0]})", R"({"cmd":"cylinder","diameter":10,"height":0})"}},
        {"sphere", {R"({"cmd":"sphere","diameter":10,"operation":"cut"})", R"({"cmd":"sphere","diameter":0})"}},
        {"cone", {R"({"cmd":"cone","diameter":10,"height":40,"centre":[50,30,0]})", R"({"cmd":"cone","diameter":10,"top_diameter":10,"height":10})"}},
        {"torus", {R"({"cmd":"torus","diameter":30,"thickness":8,"centre":[50,30,20]})", R"({"cmd":"torus","diameter":10,"thickness":12})"}},
        {"hole", {R"({"cmd":"hole","diameter":6,"at":[[50,30,20],[70,30,20]]})", R"({"cmd":"hole","diameter":500,"at":[50,30,20]})"}},
        {"import", {R"({"cmd":"import","file":"tetrahedron.stl","content":"c29saWQgdApmYWNldCBub3JtYWwgMCAwIDAKb3V0ZXIgbG9vcAp2ZXJ0ZXggMCAwIDAKdmVydGV4IDAgOSAwCnZlcnRleCA5IDAgMAplbmRsb29wCmVuZGZhY2V0CmZhY2V0IG5vcm1hbCAwIDAgMApvdXRlciBsb29wCnZlcnRleCAwIDAgMAp2ZXJ0ZXggOSAwIDAKdmVydGV4IDAgMCA5CmVuZGxvb3AKZW5kZmFjZXQKZmFjZXQgbm9ybWFsIDAgMCAwCm91dGVyIGxvb3AKdmVydGV4IDAgMCAwCnZlcnRleCAwIDAgOQp2ZXJ0ZXggMCA5IDAKZW5kbG9vcAplbmRmYWNldApmYWNldCBub3JtYWwgMCAwIDAKb3V0ZXIgbG9vcAp2ZXJ0ZXggOSAwIDAKdmVydGV4IDAgOSAwCnZlcnRleCAwIDAgOQplbmRsb29wCmVuZGZhY2V0CmVuZHNvbGlkIHQK"})", R"({"cmd":"import","file":"no such file.step"})"}},
        {"sketch", {R"({"cmd":"sketch","shapes":[{"shape":"circle","centre":[0,0],"diameter":5}]})", R"({"cmd":"sketch","shapes":[{"shape":"circle","centre":[0,0],"diameter":0}]})"}},
        {"draw", {R"({"cmd":"draw","sketch":"outline","shapes":[{"shape":"circle","centre":[60,40],"diameter":4}]})", R"({"cmd":"draw","sketch":"outline"})"}},
        {"extrude", {R"({"cmd":"extrude","sketch":"outline","distance":30})", R"({"cmd":"extrude","sketch":"outline","distance":0})"}},
        {"revolve", {R"({"cmd":"revolve","sketch":"outline","axis":"y_axis","angle":90})", R"({"cmd":"revolve","sketch":"outline","axis":"z_axis"})"}},
        {"fillet", {R"({"cmd":"fillet","radius":2,"edges":[{"face":"plate/top"}]})", R"({"cmd":"fillet","radius":45,"edges":[{"between":["plate/top","plate/left"]}]})"}},
        {"chamfer", {R"({"cmd":"chamfer","distance":2,"edges":[{"between":["plate/top","plate/left"]}]})", R"({"cmd":"chamfer","distance":45,"edges":[{"between":["plate/top","plate/left"]}]})"}},
        {"combine", {R"([{"cmd":"box","name":"lid","size":[10,10,40],"operation":"new"},{"cmd":"combine","body":"plate","tools":"lid"}])", R"({"cmd":"combine","body":"plate","tools":"plate"})"}},
        {"set_parameter", {R"({"cmd":"set_parameter","name":"used","value":"free + 1 mm"})", R"({"cmd":"set_parameter","name":"used","value":"used + 1 mm"})"}},
        {"delete_parameter", {R"([{"cmd":"delete_check","name":"small"},{"cmd":"delete_parameter","name":"free"}])", R"({"cmd":"delete_parameter","name":"used"})"}},
        {"set_check", {R"({"cmd":"set_check","name":"small","measure":"volume","at_most":"0.2 * (100 mm) ^ 3"})", R"({"cmd":"set_check","name":"small","measure":"size"})"}},
        {"delete_check", {R"({"cmd":"delete_check","name":"small"})", R"({"cmd":"delete_check","name":"smal"})"}},
        {"edit", {R"({"cmd":"edit","feature":"first","set":{"diameter":8,"depth":5}})", R"({"cmd":"edit","feature":"plate","set":{"size":[0,60,20]}})"}},
        {"delete", {R"({"cmd":"delete","feature":"first"})", R"({"cmd":"delete","feature":"second"})"}},
        {"part", {R"({"cmd":"part","number":"A-1","density":7850})", R"({"cmd":"part","density":-1})"}},
        {"undo", {R"({"cmd":"undo"})", nullptr}},
        {"redo", {nullptr, R"({"cmd":"redo"})"}},
    };
    for (const Definition &d : definitions()) {
        CAPTURE(d.name);
        REQUIRE(examples.count(d.name) == 1); // a new command needs an example here
        const auto &[works, fails] = examples.at(d.name);
        Session s;
        must(s, start);
        if (fails) CHECK_FALSE(refused(s, fails).empty());
        if (!works || d.name == "undo") continue;
        const std::string before = to_json(s.document()).dump();
        const double volume_before = volume(s);
        must(s, works);
        sound(s);
        const std::string after = to_json(s.document()).dump();
        const double volume_after = volume(s);
        CHECK(after != before);
        must(s, R"({"cmd":"undo"})");
        CHECK(to_json(s.document()).dump() == before);
        CHECK(volume(s) == volume_before);
        must(s, R"({"cmd":"redo"})");
        CHECK(to_json(s.document()).dump() == after);
        CHECK(volume(s) == volume_after);
    }
}

TEST_CASE("Messages say what is wrong and what helps", "[commands]") {
    Session s;
    CHECK_THAT(refused(s, R"({"cmd":"hole","diameter":5,"at":[0,0,0]})"), ContainsSubstring("no body to cut yet"));
    must(s, kPlate);
    CHECK_THAT(refused(s, R"({"cmd":"bxo","size":[1,1,1]})"), ContainsSubstring("Did you mean \"box\"?"));
    CHECK_THAT(refused(s, R"({"cmd":"box","sise":[1,1,1]})"), ContainsSubstring("Did you mean \"size\"?"));
    CHECK_THAT(refused(s, R"({"cmd":"box"})"), ContainsSubstring("\"box\" needs \"size\""));
    CHECK_THAT(refused(s, R"({"cmd":"box","size":[1,1]})"), ContainsSubstring("a point [x, y, z]"));
    CHECK_THAT(refused(s, R"({"cmd":"box","size":["5 deg",1,1]})"), ContainsSubstring("must be a length, but the value is an angle"));
    CHECK_THAT(refused(s, R"({"cmd":"box","name":"plate","size":[1,1,1]})"), ContainsSubstring("already used"));
    CHECK_THAT(refused(s, R"({"cmd":"fillet","radius":2,"edges":[{"between":["plate/topp","plate/left"]}]})"), ContainsSubstring("Did you mean \"plate/top\"?"));
    CHECK_THAT(refused(s, R"({"cmd":"fillet","radius":2,"edges":[{"between":["plate/top","plate/bottom"]}]})"), ContainsSubstring("don't meet along an edge"));
    const std::string radius = refused(s, R"({"cmd":"fillet","radius":25,"edges":[{"between":["plate/top","plate/left"]}]})");
    CHECK_THAT(radius, ContainsSubstring("too large here. About 19.") || ContainsSubstring("too large here. About 20 mm"));
    CHECK_THAT(refused(s, R"([{"cmd":"box","size":[1,1,1]},{"cmd":"hole","diameter":-5,"at":[0,0,0]}])"), ContainsSubstring("hole1: The diameter must be greater than"));
    CHECK_THAT(refused(s, R"([{"cmd":"box","size":[1,1,1]},{"cmd":"undo"}])"), ContainsSubstring("Command 2: \"undo\" can't be part of a list"));
    CHECK_THAT(refused(s, R"([])"), ContainsSubstring("not a list of commands"));
    CHECK_THAT(refused(s, R"("box")"), ContainsSubstring("A command must look like"));
    must(s, R"({"cmd":"set_parameter","name":"a","value":"5 mm"})");
    must(s, R"({"cmd":"set_parameter","name":"b","value":"a * 2"})");
    CHECK_THAT(refused(s, R"({"cmd":"set_parameter","name":"a","value":"b / 2"})"), ContainsSubstring("depends on itself"));
    CHECK_THAT(refused(s, R"({"cmd":"delete_parameter","name":"a"})"), ContainsSubstring("no parameter called \"a\""));
}

TEST_CASE("Cuts made together equal cuts made one at a time", "[commands]") {
    const char *cuts = R"([{"cmd":"hole","diameter":8,"at":[[20,20,20],[24,20,20],[80,40,20]]},{"cmd":"box","corner":[40,10,10],"size":[20,40,20],"operation":"cut"},
                           {"cmd":"hole","diameter":6,"at":[0,30,8],"direction":"x"},{"cmd":"hole","diameter":12,"at":[80,40,20],"depth":6}])";
    Session together, single;
    must(together, kPlate), must(single, kPlate);
    must(together, cuts);
    for (const Json &c : parse(cuts)) REQUIRE(single.run(c).ok);
    CHECK_THAT(volume(together), WithinAbs(volume(single), 1e-6));
    CHECK(geometry::face_names(together.document().body()) == geometry::face_names(single.document().body()));
    CHECK(together.document().features[1].combined);
    CHECK_FALSE(single.document().features[1].combined);
    sound(together), sound(single);
    // Changing one of the combined cuts, or adding something between, gives the same part as well.
    for (Session *s : {&together, &single}) must(*s, R"({"cmd":"edit","feature":"hole1","set":{"diameter":9}})");
    CHECK_THAT(volume(together), WithinAbs(volume(single), 1e-6));
    sound(together);
}

TEST_CASE("A fillet stays on its edge when earlier features change", "[commands]") {
    Session s;
    must(s, kPlate);
    must(s, R"({"cmd":"hole","name":"h","diameter":20,"at":[50,30,20]})");
    must(s, R"({"cmd":"fillet","name":"rim","radius":2,"edges":[{"between":["plate/top","h/side"]}]})");
    const auto rim = [](double r) { return 4 * (1 - pi / 4) * 2 * pi * (r + 2 * (10 - 3 * pi) / (3 * (4 - pi))); };
    must(s, R"({"cmd":"edit","feature":"h","set":{"at":[70,25,20],"diameter":24}})");
    CHECK_THAT(volume(s), WithinAbs(120000 - pi * 144 * 20 - rim(12), 0.01));
    must(s, R"({"cmd":"edit","feature":"plate","set":{"size":[120,80,30]}})"); // the hole now starts inside the plate
    CHECK(s.document().find("rim")->problem.empty() == false);
    must(s, R"({"cmd":"edit","feature":"h","set":{"at":[70,25,30]}})");
    CHECK_THAT(volume(s), WithinAbs(288000 - pi * 144 * 30 - rim(12), 0.01));
    sound(s);
    // Without the hole there is no rim. The fillet says so, stays in the tree, and works again after undo.
    const Outcome gone = s.run(parse(R"({"cmd":"delete","feature":"h"})"));
    REQUIRE(gone.ok);
    REQUIRE(gone.warnings.size() == 1);
    CHECK_THAT(gone.warnings[0], ContainsSubstring("rim does not work: The edge between h/side and plate/top no longer exists"));
    CHECK_THAT(volume(s), WithinAbs(288000, 1e-6));
    must(s, R"({"cmd":"undo"})");
    sound(s);
}

TEST_CASE("Only what changed is calculated again", "[commands]") {
    Session s;
    must(s, kPlate);
    must(s, R"({"cmd":"fillet","name":"rounded","radius":2,"edges":[{"between":["plate/top","plate/left"]}]})");
    must(s, R"({"cmd":"hole","name":"h","diameter":"6 mm","at":[50,30,20]})");
    const auto *plate = &s.document().features[0].body.get(), *round = &s.document().features[1].body.get(), *hole = &s.document().features[2].body.get();
    must(s, R"({"cmd":"edit","feature":"h","set":{"diameter":8}})");
    CHECK(&s.document().features[0].body.get() == plate);
    CHECK(&s.document().features[1].body.get() == round);
    CHECK(&s.document().features[2].body.get() != hole);
    const auto *bigger = &s.document().features[2].body.get();
    must(s, R"({"cmd":"set_parameter","name":"unused","value":"3 mm"})");
    must(s, R"({"cmd":"edit","feature":"h","set":{"diameter":"0.8 cm"}})"); // written differently, but the same
    CHECK(&s.document().features[2].body.get() == bigger);
}

TEST_CASE("Nothing is calculated in vain", "[commands]") {
    perf::Recorder::instance().clear();
    Session s;
    must(s, R"([{"cmd":"box","name":"plate","size":[100,60,20]},{"cmd":"hole","diameter":8,"at":[50,30,20]},
                {"cmd":"fillet","radius":3,"edges":[{"between":["plate/top","plate/left"]}]},{"cmd":"hole","diameter":8,"at":[80,30,20]}])");
    int fillets = 0, booleans = 0;
    for (const perf::Event &e : perf::Recorder::instance().snapshot()) {
        CHECK(e.result == perf::Result::Done);
        fillets += e.subsystem == perf::Subsystem::Fillet, booleans += e.subsystem == perf::Subsystem::Boolean;
    }
    CHECK(fillets == 1);
    CHECK(booleans == 2);
}

TEST_CASE("A chamfer lies on the right side", "[commands]") {
    Session s;
    must(s, kPlate);
    must(s, R"({"cmd":"chamfer","name":"c","distance":6,"second_distance":2,"side":"plate/top","edges":[{"between":["plate/top","plate/right"]}]})");
    CHECK_THAT(geometry::inspect(s.document().body(), "plate/top").area, WithinAbs(94 * 60, 1e-6));
    CHECK_THAT(geometry::inspect(s.document().body(), "plate/right").area, WithinAbs(18 * 60, 1e-6));
    must(s, R"({"cmd":"edit","feature":"c","set":{"second_distance":null,"angle":"30 deg","side":"plate/right"}})");
    CHECK_THAT(geometry::inspect(s.document().body(), "plate/right").area, WithinAbs(14 * 60, 1e-6));
    CHECK_THAT(geometry::inspect(s.document().body(), "plate/top").area, WithinAbs((100 - 6 * std::tan(pi / 6)) * 60, 1e-6));
    CHECK_THAT(refused(s, R"({"cmd":"edit","feature":"c","set":{"side":null}})"), ContainsSubstring("\"side\" is missing"));
    CHECK_THAT(refused(s, R"({"cmd":"edit","feature":"c","set":{"side":"plate/left"}})"), ContainsSubstring("does not touch the face \"plate/left\""));
    CHECK_THAT(refused(s, R"({"cmd":"edit","feature":"c","set":{"second_distance":3}})"), ContainsSubstring("not both"));
}

TEST_CASE("Measuring matches the drawing", "[geometry]") {
    Session s;
    must(s, kPlate);
    must(s, R"([{"cmd":"hole","name":"h","diameter":10,"at":[30,20,20]},{"cmd":"hole","name":"k","diameter":6,"at":[70,50,20]},{"cmd":"hole","name":"side","diameter":4,"at":[0,45,10],"depth":15,"direction":"x"},
                {"cmd":"chamfer","name":"c","distance":5,"angle":30,"side":"plate/top","edges":[{"between":["plate/top","plate/right"]}]},{"cmd":"sphere","name":"ball","diameter":8,"centre":[20,45,20]}])");
    const geometry::Shape body = s.document().body();
    const geometry::Item hole = geometry::inspect(body, "h/side");
    CHECK((hole.kind == "cylinder" && hole.pieces == 1));
    CHECK_THAT(*hole.radius, WithinAbs(5, 1e-9));
    CHECK_THAT(hole.area, WithinAbs(pi * 10 * 20, 1e-6));
    const geometry::Item rim = geometry::inspect(body, "plate/top & h/side");
    CHECK(rim.kind == "circle");
    CHECK_THAT(rim.length, WithinAbs(pi * 10, 1e-9));
    const geometry::Item bottom = geometry::inspect(body, "plate/bottom");
    CHECK_THAT(bottom.area, WithinAbs(6000 - pi * 25 - pi * 9, 1e-6));
    CHECK(bottom.direction->z == -1); // outwards
    CHECK(geometry::inspect(body, "plate/bottom & plate/left").length == 60);

    const auto between = [&](const char *a, const char *b) { return geometry::inspect(body, a, b); };
    const geometry::Between holes = between("h/side", "k/side");
    CHECK_THAT(*holes.spacing, WithinAbs(50, 1e-9)); // 40 and 30
    CHECK_THAT(holes.distance, WithinAbs(50 - 5 - 3, 1e-6));
    CHECK(*holes.angle == 0);
    const geometry::Between thick = between("plate/bottom", "plate/top");
    CHECK_THAT(thick.distance, WithinAbs(20, 1e-9));
    CHECK_THAT(*thick.spacing, WithinAbs(20, 1e-9));
    CHECK_THAT(*between("plate/top", "c/bevel(plate/right|plate/top)").angle, WithinAbs(pi / 6, 1e-9));
    CHECK_THAT(*between("plate/left", "plate/top").angle, WithinAbs(pi / 2, 1e-9));
    const geometry::Between drill = between("side/side", "plate/top"); // an axis along a plane
    CHECK_THAT(*drill.angle, WithinAbs(0, 1e-9));
    CHECK_THAT(*drill.spacing, WithinAbs(10, 1e-9));
    CHECK_THAT(*between("h/side", "plate/top").angle, WithinAbs(pi / 2, 1e-9)); // an axis at a right angle to a plane
    CHECK_THAT(between("ball/surface", "plate/back").distance, WithinAbs(11, 1e-6));
    CHECK_FALSE(between("ball/surface", "plate/back").angle.has_value());
    CHECK_THROWS_WITH(geometry::inspect(body, "plate/topp"), ContainsSubstring("Did you mean \"plate/top\"?"));
    CHECK_THROWS_WITH(geometry::inspect(body, "plate/top & plate/bottom"), ContainsSubstring("don't meet"));
}

TEST_CASE("Undo forgets old steps when memory runs out", "[commands]") {
    Session s;
    must(s, kPlate);
    must(s, R"({"cmd":"hole","diameter":5,"at":[[20,20,20],[40,20,20],[60,20,20]]})");
    for (int i = 1; i <= 20; ++i) must(s, (R"({"cmd":"edit","feature":"plate","set":{"size":[100,60,)" + std::to_string(20 + i) + "]}}").c_str()); // replaces every shape
    CHECK(s.undo_steps() == 22);
    const std::size_t all = s.undo_memory();
    CHECK(all > 20 * (6 + 9) * 1500); // 6 faces of the plate, and 9 with its holes
    CHECK(all < 5000000);
    s.set_undo_memory(all / 2);
    const std::size_t left = s.undo_steps();
    CHECK((left > 5 && left < 22));
    CHECK(s.undo_memory() <= all / 2);
    must(s, R"({"cmd":"sphere","diameter":10})");
    CHECK(s.undo_memory() <= all / 2);
    const double before = volume(s);
    for (std::size_t i = s.undo_steps(); i > 0; --i) must(s, R"({"cmd":"undo"})"); // going back forgets nothing
    CHECK_THAT(refused(s, R"({"cmd":"undo"})"), ContainsSubstring("nothing to undo"));
    CHECK(s.redo_steps() >= left);
    while (s.redo_steps()) must(s, R"({"cmd":"redo"})");
    CHECK(volume(s) == before);
    s.set_undo_memory(0);
    CHECK(s.undo_steps() == 1); // the latest step always stays
}

TEST_CASE("A cut that does nothing is reported", "[commands]") {
    Session s;
    must(s, kPlate);
    const Outcome o = s.run(parse(R"({"cmd":"hole","diameter":5,"at":[[20,20,20],[500,20,20]]})"));
    REQUIRE(o.ok);
    REQUIRE(o.warnings.size() == 1);
    CHECK_THAT(o.warnings[0], ContainsSubstring("hole1: Cut number 2 leaves no trace"));
}
