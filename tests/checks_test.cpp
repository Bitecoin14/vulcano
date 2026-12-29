// SPDX-License-Identifier: LGPL-2.1-or-later
// Design checks, overlaps between bodies, and the examples that AI clients are given.
#include "describe.hpp"
#include "error.hpp"
#include "inspect.hpp"
#include "session.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <thread>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

using namespace cad;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using std::numbers::pi;

namespace {

Outcome give(Session &s, const std::string &commands) {
    const Json json = Json::parse(commands);
    return json.is_array() ? s.run_all(json) : s.run(json);
}

void must(Session &s, const std::string &commands) {
    CAPTURE(commands);
    const Outcome o = give(s, commands);
    INFO(o.message);
    REQUIRE(o.ok);
}

std::string refused(Session &s, const std::string &commands) {
    CAPTURE(commands);
    const std::string before = to_json(s.document()).dump();
    const Outcome o = give(s, commands);
    REQUIRE_FALSE(o.ok);
    CHECK(to_json(s.document()).dump() == before);
    return o.message;
}

CheckResult only_check(const Session &s) {
    const auto results = run_checks(s.document());
    REQUIRE(results.size() == 1);
    INFO(results[0].text);
    return results[0];
}

// 100 x 60 x 20 mm with two holes of 10 mm, 40 mm apart.
const std::string kPlate = R"({"cmd":"box","name":"plate","size":[100,60,20]},{"cmd":"hole","name":"bolt","diameter":10,"at":[[20,30,20],[60,30,20]]})";

} // namespace

TEST_CASE("Design checks measure what the drawing says", "[checks]") {
    const double holes = 2 * pi * 25 * 20;
    const struct {
        const char *what;
        std::string commands, check;
        double value;
    } cases[] = {
        {"size in x", kPlate, R"("measure":"size_x","equals":100)", 100},
        {"size in y", kPlate, R"("measure":"size_y","equals":"6 cm")", 60},
        {"size in z", kPlate, R"("measure":"size_z","equals":20)", 20},
        {"longest side", kPlate, R"("measure":"size","at_most":100)", 100},
        {"size of something round", R"({"cmd":"sphere","diameter":30})", R"("measure":"size","equals":30)", 30},
        {"size of a leaning cylinder", R"({"cmd":"cylinder","diameter":10,"height":50,"direction":[3,0,4]})", R"("measure":"size_x","equals":38)", 50 * 0.6 + 10 * 0.8},
        {"volume", kPlate, R"("measure":"volume","at_least":116000,"at_most":117000)", 120000 - holes},
        {"area", kPlate, R"("measure":"area","at_least":1)", 2 * (6000 + 2000 + 1200) - 4 * pi * 25 + 2 * pi * 10 * 20},
        {"area of a face", kPlate, R"("measure":"area","of":"plate/top","at_least":1)", 6000 - 2 * pi * 25},
        {"mass", R"({"cmd":"box","size":[100,60,20]},{"cmd":"part","density":7850})", R"("measure":"mass","equals":0.942)", 0.942},
        {"one body", kPlate, R"("measure":"bodies","equals":1)", 1},
        {"faces", kPlate, R"("measure":"faces","equals":8)", 8},
        {"two pieces in one body", R"({"cmd":"box","size":[1,1,1]},{"cmd":"box","corner":[5,0,0],"size":[1,1,1]})", R"("measure":"solids","equals":2)", 2},
        {"shortest distance", kPlate, R"("measure":"distance","of":["bolt.1/side","bolt.2/side"],"equals":30)", 30},
        {"spacing of holes", kPlate, R"("measure":"spacing","of":["bolt.1/side","bolt.2/side"],"equals":40)", 40},
        {"angle", kPlate, R"("measure":"angle","of":["plate/top","plate/right"],"equals":"90 deg")", 90},
        {"length of an edge", kPlate, R"("measure":"length","of":"plate/top & plate/left","equals":60)", 60},
        {"radius", kPlate, R"("measure":"radius","of":["bolt.1/side"],"equals":5)", 5},
        {"diameter", kPlate, R"("measure":"diameter","of":"bolt.2/side","equals":10)", 10},
        {"bodies that overlap", R"({"cmd":"box","name":"a","size":[10,10,10]},{"cmd":"box","name":"b","corner":[5,5,5],"size":[10,10,10],"operation":"new"})", R"("measure":"overlap","equals":125)", 125},
        {"bodies that touch", R"({"cmd":"box","name":"a","size":[10,10,10]},{"cmd":"box","name":"b","corner":[10,0,0],"size":[10,10,10],"operation":"new"})", R"("measure":"overlap","equals":0)", 0},
        {"one body inside another", R"({"cmd":"box","name":"a","size":[30,30,30]},{"cmd":"sphere","name":"b","centre":[15,15,15],"diameter":10,"operation":"new"})", R"("measure":"overlap","at_least":1)", pi * 1000 / 6},
        {"the same body twice", R"({"cmd":"box","name":"a","size":[10,10,10]},{"cmd":"box","name":"b","size":[10,10,10],"operation":"new"})", R"("measure":"overlap","at_least":1)", 1000},
        {"three bodies, each pair counts", R"({"cmd":"box","name":"a","size":[10,10,10]},{"cmd":"box","name":"b","corner":[5,0,0],"size":[10,10,10],"operation":"new"},{"cmd":"box","name":"c","corner":[8,0,0],"size":[10,10,10],"operation":"new"})",
         R"("measure":"overlap","at_least":1)", 500 + 200 + 700},
        {"one of several bodies", R"({"cmd":"box","name":"a","size":[10,10,10]},{"cmd":"box","name":"b","corner":[50,0,0],"size":[7,10,10],"operation":"new"})", R"("measure":"size_x","body":"b","equals":7)", 7},
    };
    for (const auto &c : cases) {
        CAPTURE(c.what);
        Session s;
        must(s, "[" + c.commands + R"(,{"cmd":"set_check","name":"rule",)" + c.check + "}]");
        const CheckResult r = only_check(s);
        CHECK(r.good);
        CHECK_THAT(r.value, WithinAbs(c.value, 1e-6 * std::max(1.0, c.value)));
    }
}

TEST_CASE("Design checks fail exactly beyond their limit", "[checks]") {
    const struct {
        const char *limit;
        bool good;
    } cases[] = {
        {R"("at_most":100)", true},
        {R"("at_most":99.9999)", false},
        {R"("at_least":100)", true},
        {R"("at_least":100.0001)", false},
        {R"("at_least":90,"at_most":110)", true},
        {R"("at_least":101,"at_most":110)", false},
        {R"("equals":100)", true},
        {R"("equals":100.01)", false},
        {R"("equals":100.01,"tolerance":0.02)", true},
        {R"("equals":100.5,"tolerance":0.5)", true},
        {R"("equals":100.5,"tolerance":0.4999)", false},
    };
    for (const auto &c : cases) {
        CAPTURE(c.limit);
        Session s;
        must(s, "[" + kPlate + R"(,{"cmd":"set_check","name":"rule","measure":"size_x",)" + c.limit + "}]");
        CHECK(only_check(s).good == c.good);
    }
}

TEST_CASE("Design checks follow the model", "[checks]") {
    Session s;
    // Rules can come first, before there is any geometry.
    must(s, R"([{"cmd":"set_parameter","name":"width","value":"100 mm"},{"cmd":"set_check","name":"fits","measure":"size","at_most":"width + 10 mm"}])");
    CHECK_FALSE(only_check(s).good);
    CHECK_THAT(only_check(s).text, ContainsSubstring("no geometry yet"));
    must(s, R"({"cmd":"box","name":"plate","size":[105,60,20]})");
    CHECK(only_check(s).good);
    must(s, R"({"cmd":"set_parameter","name":"width","value":"90 mm"})");
    CHECK(only_check(s).text == "The longest side is 105 mm, but should be at most 100 mm.");
    must(s, R"({"cmd":"undo"})");
    CHECK(only_check(s).good);
    CHECK_THAT(refused(s, R"({"cmd":"delete_parameter","name":"width"})"), ContainsSubstring("design check \"fits\" still uses"));

    // Setting it again replaces it, and a face that has gone is reported instead of passing quietly.
    must(s, R"([{"cmd":"hole","name":"h","diameter":8,"at":[20,20,20]},{"cmd":"set_check","name":"fits","measure":"diameter","of":"h/side","equals":8}])");
    CHECK(only_check(s).good);
    must(s, R"({"cmd":"delete","feature":"h"})");
    CHECK_FALSE(only_check(s).good);
    CHECK_THAT(only_check(s).text, ContainsSubstring("no face called \"h/side\""));

    const Document opened = document_from_json(to_json(s.document()));
    REQUIRE(opened.checks.size() == 1);
    CHECK(opened.checks[0].args == s.document().checks[0].args);
    must(s, R"({"cmd":"delete_check","name":"fits"})");
    CHECK(run_checks(s.document()).empty());

    const ModelReport report = check_model(s.document());
    CHECK(report.json["ok"] == true);
    must(s, R"({"cmd":"set_check","name":"small","measure":"size","at_most":10})");
    const ModelReport failed = check_model(s.document());
    CHECK(failed.sound); // the geometry is fine, only not as wanted
    CHECK_FALSE(failed.as_wanted);
    CHECK(failed.json["ok"] == false);
}

TEST_CASE("Design checks that make no sense are refused", "[checks]") {
    const struct {
        const char *check, *message;
    } cases[] = {
        {R"("measure":"size")", "needs \"equals\", \"at_least\" or \"at_most\""},
        {R"("measure":"weight","at_most":1)", "mass"},
        {R"("measure":"size","equals":5,"at_most":6)", "Use \"equals\" alone"},
        {R"("measure":"size","at_most":5,"tolerance":1)", "only goes with \"equals\""},
        {R"("measure":"size","equals":5,"tolerance":-1)", "can't be negative"},
        {R"("measure":"size","at_least":9,"at_most":6)", "nothing could pass"},
        {R"("measure":"size","at_most":"5 deg")", "wrong unit"},
        {R"("measure":"angle","of":["a/top","a/left"],"equals":"5 mm")", "wrong unit"},
        {R"("measure":"size","of":"a/top","at_most":5)", "needs no faces or edges"},
        {R"("measure":"distance","of":"a/top","at_most":5)", "needs two faces or edges in \"of\", but got 1"},
        {R"("measure":"radius","at_most":5)", "needs one face or edge"},
        {R"("measure":"size","at_most":"widht")", "no parameter called \"widht\""},
    };
    for (const auto &c : cases) {
        CAPTURE(c.check);
        Session s;
        must(s, R"([{"cmd":"set_parameter","name":"width","value":"5 mm"},{"cmd":"box","name":"a","size":[1,1,1]}])");
        CHECK_THAT(refused(s, std::string(R"({"cmd":"set_check","name":"rule",)") + c.check + "}"), ContainsSubstring(c.message));
    }
}

TEST_CASE("Parts from before design checks still open", "[checks]") {
    // Written by hand in the second format. Never change it: users have files like this.
    const char *const second = R"({"format":"vulcano-part","format_version":2,"id":"0123456789abcdef0123456789abcdef","units":{"length":"mm","angle":"deg"},"standards":{"profile":"ISO","pack":"2026-12-01","editions":{"ISO 2768":"2026"}},
        "info":{"number":"A-7"},"naming_version":1,"parameters":[{"name":"d","value":"6 mm"}],"features":[{"id":1,"name":"plate","type":"box","args":{"size":[100,60,20]}},{"id":2,"name":"hole1","type":"hole","args":{"diameter":"d","at":[20,20,20]}}],
        "counters":{"hole":1},"next_id":3})";
    Document d = document_from_json(Json::parse(second));
    rebuild(d);
    CHECK(d.id == "0123456789abcdef0123456789abcdef");
    CHECK(d.checks.empty());
    CHECK_THAT(geometry::measure(d.body()).volume, WithinAbs(120000 - pi * 9 * 20, 1e-6));
    CHECK(to_json(d)["format_version"] == 3);
}

TEST_CASE("The example of every command works", "[checks]") {
    for (const Definition &d : definitions()) {
        CAPTURE(d.name);
        Json command = example(d.name);
        REQUIRE(command.is_object());
        Session s;
        must(s, R"([{"cmd":"box","name":"plate","size":[100,60,20]},{"cmd":"sketch","name":"outline","shapes":[{"shape":"rectangle","corner":[40,20],"size":[30,30]}]}])");
        if (d.name == "import") command["file"] = "tetrahedron.stl", command["content"] = "c29saWQgdApmYWNldCBub3JtYWwgMCAwIDAKb3V0ZXIgbG9vcAp2ZXJ0ZXggMCAwIDAKdmVydGV4IDAgOSAwCnZlcnRleCA5IDAgMAplbmRsb29wCmVuZGZhY2V0CmZhY2V0IG5vcm1hbCAwIDAgMApvdXRlciBsb29wCnZlcnRleCAwIDAgMAp2ZXJ0ZXggOSAwIDAKdmVydGV4IDAgMCA5CmVuZGxvb3AKZW5kZmFjZXQKZmFjZXQgbm9ybWFsIDAgMCAwCm91dGVyIGxvb3AKdmVydGV4IDAgMCAwCnZlcnRleCAwIDAgOQp2ZXJ0ZXggMCA5IDAKZW5kbG9vcAplbmRmYWNldApmYWNldCBub3JtYWwgMCAwIDAKb3V0ZXIgbG9vcAp2ZXJ0ZXggOSAwIDAKdmVydGV4IDAgOSAwCnZlcnRleCAwIDAgOQplbmRsb29wCmVuZGZhY2V0CmVuZHNvbGlkIHQK", command.erase("operation");
        if (d.name == "combine") must(s, R"({"cmd":"box","name":"lid","corner":[0,0,10],"size":[10,10,40],"operation":"new"})");
        if (d.name == "delete_parameter") must(s, example("set_parameter").dump());
        if (d.name == "delete_check") must(s, example("set_check").dump());
        if (d.name == "redo") must(s, R"({"cmd":"undo"})");
        must(s, command.dump());
        if (d.name == "undo") continue; // nothing is left
        for (const Feature &f : s.document().features) {
            CHECK(f.problem.empty());
            CHECK(f.warnings.empty());
        }
        for (const geometry::Issue &issue : geometry::check(s.document().body())) CHECK_FALSE(issue.error);
    }
}

TEST_CASE("A shape is measured once, also by several threads", "[checks]") {
    Session s;
    must(s, "[" + kPlate + "]");
    const geometry::Shape fresh = s.document().body();
    std::vector<double> volumes(8);
    std::vector<std::thread> threads;
    for (double &v : volumes) threads.emplace_back([&v, fresh] { v = geometry::measure(fresh).volume; });
    for (std::thread &t : threads) t.join();
    for (const double v : volumes) CHECK_THAT(v, WithinAbs(120000 - 2 * pi * 25 * 20, 1e-6));
    must(s, R"({"cmd":"edit","feature":"plate","set":{"size":[200,60,20]}})"); // the changed part must not get the old numbers
    CHECK_THAT(geometry::measure(s.document().body()).volume, WithinAbs(240000 - 2 * pi * 25 * 20, 1e-6));
    CHECK_THAT(geometry::measure(fresh).volume, WithinAbs(120000 - 2 * pi * 25 * 20, 1e-6));
}

TEST_CASE("Every face and edge is listed with its name", "[checks]") {
    Session s;
    must(s, "[" + kPlate + "]");
    const geometry::Shape body = s.document().body();
    const auto faces = geometry::list_faces(body);
    CHECK(faces.size() == 8);
    for (const geometry::Listed &f : faces) {
        CAPTURE(f.faces[0]);
        REQUIRE(f.faces.size() == 1);
        if (f.faces[0] == "plate/top") {
            CHECK_THAT(f.item.area, WithinAbs(6000 - 50 * pi, 1e-6));
            CHECK_THAT(f.item.direction->z, WithinAbs(1, 1e-12));
            // The centre of the rectangle, pulled away from the holes: (6000 * 50 - 25 pi * (20 + 60)) / area
            CHECK_THAT(f.position.x, WithinAbs((300000 - 25 * pi * 80) / (6000 - 50 * pi), 1e-6));
            CHECK_THAT(f.position.z, WithinAbs(20, 1e-9));
        }
        if (f.faces[0] == "bolt.2/side") {
            CHECK(f.item.kind == "cylinder");
            CHECK_THAT(*f.item.radius, WithinAbs(5, 1e-12));
            CHECK_THAT(f.position.x, WithinAbs(60, 1e-9));
            CHECK_THAT(f.position.z, WithinAbs(10, 1e-9));
        }
    }
    const auto edges = geometry::list_edges(body);
    CHECK(edges.size() == 12 + 4); // the box and two rims for each hole, without the seams of the cylinders
    CHECK(std::count_if(edges.begin(), edges.end(), [](const geometry::Listed &e) { return e.item.kind == "circle"; }) == 4);
    for (const geometry::Listed &e : edges) {
        CAPTURE(e.faces);
        REQUIRE(e.faces.size() == 2);
        CHECK(e.corner == "outside");
        CHECK(geometry::edges_between(body, e.faces[0], e.faces[1]).size() == 1);
        if (e.faces == std::vector<std::string>{"plate/left", "plate/top"}) {
            CHECK_THAT(e.item.length, WithinAbs(60, 1e-9));
            CHECK_THAT(std::hypot(e.position.x, e.position.y - 30, e.position.z - 20), WithinAbs(0, 1e-9)); // its middle
        }
    }
}
