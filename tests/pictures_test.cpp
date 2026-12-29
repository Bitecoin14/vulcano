// SPDX-License-Identifier: LGPL-2.1-or-later
// Pictures and geometry search. Pictures are compared with rays that are worked out here, not with the program's own output.
#include "error.hpp"
#include "query.hpp"
#include "scene.hpp"
#include "session.hpp"
#include "zip.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <filesystem>
#include <optional>
#include <random>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <zlib.h>

using namespace cad;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using Catch::Matchers::WithinAbs;

namespace {

Session made(const std::string &commands) {
    Session s;
    const Outcome o = s.run_all(Json::parse(commands));
    INFO(o.message);
    REQUIRE(o.ok);
    return s;
}

double dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

struct Ray {
    Vec3 start, way; // looks along "way"
};
// The ray through the middle of a pixel.
Ray ray(const render::Drawn &d, int x, int y) {
    const double u = (x + 0.5 - d.picture.width / 2.0) / d.pixels_per_mm, v = (d.picture.height / 2.0 - y - 0.5) / d.pixels_per_mm;
    const auto at = [&](double Vec3::*k) { return d.centre.*k + d.right.*k * u + d.up.*k * v + d.back.*k * 1000; };
    return {{at(&Vec3::x), at(&Vec3::y), at(&Vec3::z)}, {-d.back.x, -d.back.y, -d.back.z}};
}

struct Hit {
    double far = 1e300;
    std::string face;
};
void hit_box(const Ray &r, const Vec3 &low, const Vec3 &high, const std::string &name, Hit &best, const std::function<bool(const Vec3 &)> &missing = {}) {
    const struct {
        double Vec3::*axis, Vec3::*second, Vec3::*third;
        const char *below, *above;
    } axes[] = {{&Vec3::x, &Vec3::y, &Vec3::z, "left", "right"}, {&Vec3::y, &Vec3::x, &Vec3::z, "front", "back"}, {&Vec3::z, &Vec3::x, &Vec3::y, "bottom", "top"}};
    for (const auto &a : axes)
        for (const bool above : {false, true}) {
            if (std::abs(r.way.*a.axis) < 1e-12) continue;
            const double t = ((above ? high : low).*a.axis - r.start.*a.axis) / (r.way.*a.axis);
            const Vec3 p{r.start.x + r.way.x * t, r.start.y + r.way.y * t, r.start.z + r.way.z * t};
            if (t < 0 || t >= best.far || p.*a.second < low.*a.second || p.*a.second > high.*a.second || p.*a.third < low.*a.third || p.*a.third > high.*a.third) continue;
            if (missing && missing(p)) continue;
            best = {t, name + "/" + (above ? a.above : a.below)};
        }
}
void hit_sphere(const Ray &r, const Vec3 &centre, double radius, const std::string &face, Hit &best) {
    const Vec3 o{r.start.x - centre.x, r.start.y - centre.y, r.start.z - centre.z};
    const double b = dot(o, r.way), root = b * b - dot(o, o) + radius * radius;
    if (root < 0) return;
    if (const double t = -b - std::sqrt(root); t > 0 && t < best.far) best = {t, face};
}
// The inner wall of an upright hole: the far side of it.
void hit_hole(const Ray &r, double x, double y, double radius, double low, double high, const std::string &face, Hit &best) {
    const double a = r.way.x * r.way.x + r.way.y * r.way.y;
    if (a < 1e-12) return;
    const double ox = r.start.x - x, oy = r.start.y - y, b = ox * r.way.x + oy * r.way.y, root = b * b - a * (ox * ox + oy * oy - radius * radius);
    if (root < 0) return;
    const double t = (-b + std::sqrt(root)) / a, z = r.start.z + r.way.z * t;
    if (t > 0 && t < best.far && z >= low && z <= high) best = {t, face};
}

// Compares what the picture shows with the rays. Returns how many of the compared pixels are wrong.
double wrong(const render::Drawn &d, const std::function<Hit(const Ray &)> &expected) {
    int all = 0, bad = 0;
    for (int y = 1; y + 1 < d.picture.height; y += 3)
        for (int x = 1; x + 1 < d.picture.width; x += 3) {
            const std::string want = expected(ray(d, x, y)).face;
            bool border = false; // beside another face, half a pixel decides
            for (const auto &[i, j] : {std::array<int, 2>{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) border = border || expected(ray(d, x + i, y + j)).face != want;
            if (border) continue;
            const std::int32_t f = d.seen[static_cast<std::size_t>(y) * static_cast<std::size_t>(d.picture.width) + static_cast<std::size_t>(x)];
            ++all, bad += (f < 0 ? "" : d.faces[static_cast<std::size_t>(f)].face) != want;
        }
    CHECK(all > 5000);
    return static_cast<double>(bad) / all;
}

std::uint32_t number(const std::string &s, std::size_t at) {
    std::uint32_t v = 0;
    for (std::size_t i = 0; i < 4; ++i) v = v << 8 | static_cast<unsigned char>(s.at(at + i));
    return v;
}

} // namespace

TEST_CASE("A picture shows what is really in front", "[pictures]") {
    const Session s = made(R"([{"cmd":"box","name":"plate","size":[100,60,20]},{"cmd":"hole","name":"h","diameter":24,"at":[30,30,20]},{"cmd":"sphere","name":"ball","centre":[75,30,45],"diameter":36,"operation":"new"},
                              {"cmd":"box","name":"post","corner":[-30,-20,0],"size":[10,10,70],"operation":"new"}])");
    const auto objects = scene(s.document(), 600);
    REQUIRE(objects.size() == 3);
    for (const std::string &view : render::view_names()) {
        CAPTURE(view);
        render::Options options;
        options.view = view, options.width = 600, options.height = 450;
        const render::Drawn d = render::draw(objects, options);
        const double share = wrong(d, [](const Ray &r) {
            Hit best;
            const auto in_hole = [](const Vec3 &p) { return std::hypot(p.x - 30, p.y - 30) < 12; };
            hit_box(r, {0, 0, 0}, {100, 60, 20}, "plate", best, in_hole);
            hit_hole(r, 30, 30, 12, 0, 20, "h/side", best);
            hit_sphere(r, {75, 30, 45}, 18, "ball/surface", best);
            hit_box(r, {-30, -20, 0}, {-20, -10, 70}, "post", best);
            return best;
        });
        CHECK(share < 0.001); // round things consist of triangles
    }
}

TEST_CASE("Views look from the right side", "[pictures]") {
    const Session s = made(R"([{"cmd":"box","name":"b","size":[100,60,20]}])");
    const auto objects = scene(s.document(), 400);
    const std::map<std::string, std::vector<std::string>> visible{
        {"front", {"b/front"}}, {"back", {"b/back"}}, {"left", {"b/left"}}, {"right", {"b/right"}}, {"top", {"b/top"}}, {"bottom", {"b/bottom"}},
        {"iso", {"b/front", "b/right", "b/top"}}, {"iso_left", {"b/front", "b/left", "b/top"}}, {"iso_back", {"b/back", "b/right", "b/top"}},
        {"iso_back_left", {"b/back", "b/left", "b/top"}}, {"iso_below", {"b/bottom", "b/front", "b/right"}}};
    REQUIRE(visible.size() == render::view_names().size());
    for (const auto &[view, faces] : visible) {
        CAPTURE(view);
        render::Options options;
        options.view = view, options.width = 400, options.height = 300, options.labels = true;
        const render::Drawn d = render::draw(objects, options);
        std::vector<std::string> tagged;
        for (const render::Tag &t : d.tags) {
            tagged.push_back(t.face);
            CHECK(t.number == static_cast<int>(tagged.size()));
        }
        std::sort(tagged.begin(), tagged.end());
        CHECK(tagged == faces);
        CHECK_THAT(dot(d.right, d.up), WithinAbs(0, 1e-12));
        CHECK(d.up.z > -1e-12); // up stays up
        // The corners of a 100 x 60 box fill the picture, except for the margin, and are not distorted.
        if (view == "top") {
            const auto covered = std::count_if(d.seen.begin(), d.seen.end(), [](std::int32_t f) { return f >= 0; });
            CHECK_THAT(static_cast<double>(covered), WithinAbs(6000 * d.pixels_per_mm * d.pixels_per_mm, 2 * 160 * d.pixels_per_mm));
            CHECK(100 * d.pixels_per_mm > 0.8 * 400);
        }
    }
    // The three visible sides of a box have clearly different brightness.
    render::Options options;
    const render::Drawn d = render::draw(objects, options);
    std::map<std::int32_t, std::map<int, int>> shades;
    for (std::size_t i = 0; i < d.seen.size(); ++i)
        if (d.seen[i] >= 0) ++shades[d.seen[i]][d.picture.rgb[3 * i]];
    std::vector<int> common;
    for (const auto &[face, list] : shades) common.push_back(std::max_element(list.begin(), list.end(), [](const auto &a, const auto &b) { return a.second < b.second; })->first);
    std::sort(common.begin(), common.end());
    REQUIRE(common.size() == 3);
    CHECK(common[1] - common[0] > 20);
    CHECK(common[2] - common[1] > 20);
}

TEST_CASE("Pictures can mark, zoom and measure", "[pictures]") {
    const Session s = made(R"([{"cmd":"box","name":"plate","size":[100,60,20]},{"cmd":"hole","name":"h","diameter":6,"at":[[20,30,20],[80,30,20]]}])");
    const auto objects = scene(s.document(), 900);
    render::Options plain;
    plain.view = "top";
    const auto orange = [](const render::Drawn &d) {
        int n = 0;
        for (std::size_t i = 0; i < d.picture.rgb.size(); i += 3) n += d.picture.rgb[i] > d.picture.rgb[i + 2] + 80;
        return n;
    };
    const render::Drawn whole = render::draw(objects, plain);
    render::Options marked = plain;
    marked.highlight = {"plate/top"};
    CHECK(orange(render::draw(objects, marked)) > 0.9 * 5900 * whole.pixels_per_mm * whole.pixels_per_mm);
    CHECK(orange(whole) < 200); // only the letters of the axes

    render::Options zoomed = plain;
    zoomed.view = "iso", zoomed.zoom = {"h.2/side"};
    const render::Drawn close = render::draw(objects, zoomed);
    // Seen from a corner, a height shrinks to sqrt(2/3), a distance in x to sqrt(1/6) of its length upwards, and a circle to sqrt(1/3).
    // A detail leaves a fifth of the picture free on each side.
    const double hole_height = 20 * std::sqrt(2.0 / 3) + 6 * std::sqrt(1.0 / 3);
    CHECK_THAT(close.pixels_per_mm, WithinAbs(700 * 0.6 / hole_height, 0.01));
    CHECK_THAT(dot(close.right, close.centre), WithinAbs(dot(close.right, {80, 30, 10}), 0.1)); // the middle of the hole
    zoomed.zoom = {"h"}; // both holes
    CHECK_THAT(render::draw(objects, zoomed).pixels_per_mm, WithinAbs(700 * 0.6 / (hole_height + 60 * std::sqrt(1.0 / 6)), 0.01));

    render::Options sizes = plain;
    sizes.dimensions = true, sizes.hidden = true;
    CHECK(render::draw(objects, sizes).picture.rgb != whole.picture.rgb);
    CHECK(render::draw(objects, sizes).picture.rgb == render::draw(objects, sizes).picture.rgb); // the same every time

    CHECK(render::draw(objects, sizes).sizes == std::vector<std::string>{"100 mm", "60 mm"}); // from above, the height can't be seen
    sizes.view = "iso";
    CHECK(render::draw(objects, sizes).sizes == std::vector<std::string>{"100 mm", "60 mm", "20 mm"});
    // Round things must have their real size, not that of the triangles.
    const Session disc = made(R"([{"cmd":"cylinder","diameter":123.4,"height":10}])");
    CHECK(render::draw(scene(disc.document(), 900), sizes).sizes == std::vector<std::string>{"123.4 mm", "123.4 mm", "10 mm"});

    const auto message = [&](render::Options o) { return [&objects, o] { render::draw(objects, o); }; };
    render::Options bad;
    bad.view = "font";
    CHECK_THROWS_MATCHES(message(bad)(), Error, MessageMatches(ContainsSubstring("Did you mean \"front\"?")));
    bad = {}, bad.zoom = {"plate/topp"};
    CHECK_THROWS_MATCHES(message(bad)(), Error, MessageMatches(ContainsSubstring("Did you mean \"plate/top\"?")));
    bad = {}, bad.width = 100000;
    CHECK_THROWS_MATCHES(message(bad)(), Error, MessageMatches(ContainsSubstring("100 to 4000 pixels")));
    CHECK_THROWS_MATCHES(scene(Document{}, 500), Error, MessageMatches(ContainsSubstring("nothing to draw")));
    CHECK_THROWS_MATCHES(scene(s.document(), 500, "plte"), Error, MessageMatches(ContainsSubstring("Did you mean \"plate\"?")));
}

TEST_CASE("PNG files hold exactly the picture", "[pictures]") {
    render::Picture p{37, 11, {}};
    for (int i = 0; i < 37 * 11 * 3; ++i) p.rgb.push_back(static_cast<std::uint8_t>(i * i * 7 + i / 5));
    const std::string file = render::png(p);
    CHECK(file.substr(0, 8) == "\x89PNG\r\n\x1a\n");
    std::string packed, order;
    for (std::size_t at = 8; at < file.size();) {
        const std::uint32_t size = number(file, at);
        const std::string type = file.substr(at + 4, 4), body = file.substr(at + 4, size + 4);
        CHECK(number(file, at + 8 + size) == crc32(0, reinterpret_cast<const Bytef *>(body.data()), static_cast<uInt>(body.size())));
        order += type + " ";
        if (type == "IHDR") {
            CHECK(number(file, at + 8) == 37);
            CHECK(number(file, at + 12) == 11);
            CHECK(file.substr(at + 16, 5) == std::string("\x08\x02\x00\x00\x00", 5));
        }
        if (type == "IDAT") packed += file.substr(at + 8, size);
        at += 12 + size;
    }
    CHECK(order == "IHDR IDAT IEND ");
    std::vector<std::uint8_t> raw(11 * (37 * 3 + 1));
    uLongf size = static_cast<uLongf>(raw.size());
    REQUIRE(uncompress(raw.data(), &size, reinterpret_cast<const Bytef *>(packed.data()), static_cast<uLong>(packed.size())) == Z_OK);
    REQUIRE(size == raw.size());
    std::vector<std::uint8_t> back;
    for (std::size_t y = 0; y < 11; ++y) {
        REQUIRE(raw[y * 112] == 2); // filter "up"
        for (std::size_t x = 0; x < 111; ++x) back.push_back(static_cast<std::uint8_t>(raw[y * 112 + 1 + x] + (y ? back[(y - 1) * 111 + x] : 0)));
    }
    CHECK(back == p.rgb);
    CHECK_THROWS_AS(render::png({}), Error);
}

TEST_CASE("Both systems draw the same picture", "[pictures]") {
    // Seen from below, a strip of the rounding lies exactly edge-on, and only the last digit says on which side. The number is not a
    // reference for how it should look: it only shows whether Windows and Linux agree. Change it when the drawing changes on purpose.
    const Session s = made(R"([{"cmd":"box","name":"base","size":[100,60,10]},{"cmd":"box","name":"wall","size":[10,60,60]},{"cmd":"fillet","radius":8,"edges":[{"between":["base/top","wall/right"]}]}])");
    render::Options options;
    options.view = "iso_below", options.width = 400, options.height = 300, options.hidden = options.labels = options.dimensions = true;
    const auto pixels = render::draw(scene(s.document(), 400), options).picture.rgb;
    CHECK(fingerprint(std::string(pixels.begin(), pixels.end())) == "13746212984702648319-12622660693890863901");
}

TEST_CASE("A part file contains a small picture", "[pictures]") {
    const auto path = std::filesystem::temp_directory_path() / ("vulcano-picture-" + std::to_string(std::random_device{}()) + ".vpart");
    const auto size = [](const std::string &png) { return std::vector<std::uint32_t>{number(png, 16), number(png, 20)}; };
    const Session s = made(R"([{"cmd":"box","name":"b","size":[100,60,20]}])");
    save(s.document(), path);
    const auto files = unzip(read_file(path));
    REQUIRE(files.count("thumbnail.png") == 1);
    CHECK(size(files.at("thumbnail.png")) == std::vector<std::uint32_t>{256, 256});
    CHECK(files.at("thumbnail.png").size() < 20000);
    CHECK(to_json(load(path)) == to_json(s.document()));
    save(Session().document(), path); // nothing to draw, but it can be saved
    CHECK(unzip(read_file(path)).count("thumbnail.png") == 0);
    std::filesystem::remove(path);
    std::filesystem::remove(path.string() + ".bak");
}

TEST_CASE("Faces and edges are found by description", "[pictures]") {
    // An angle bracket, 100 x 60 x 60 mm with walls of 10 mm, a slot-like pocket and three holes.
    const Session s = made(R"([{"cmd":"set_parameter","name":"bolt","value":"8 mm"},{"cmd":"box","name":"base","size":[100,60,10]},{"cmd":"box","name":"wall","size":[10,60,60]},
        {"cmd":"hole","name":"bolts","diameter":"bolt","at":[[40,15,10],[40,45,10]]},{"cmd":"hole","name":"pin","diameter":5,"direction":"x","at":[0,30,40]},
        {"cmd":"box","name":"pocket","corner":[60,20,6],"size":[20,20,10],"operation":"cut"},{"cmd":"fillet","name":"bend","radius":4,"edges":[{"between":["wall/right","base/top"]}]}])");
    const auto names = [&](const char *query) {
        const Json found = find_geometry(s.document(), Json::parse(query));
        std::vector<std::string> out;
        for (const Json &e : found.contains("edges") ? found["edges"] : found["faces"]) out.push_back(e["name"]);
        CHECK(found["found"] == out.size());
        std::sort(out.begin(), out.end());
        return out;
    };
    using Names = std::vector<std::string>;
    CHECK(names(R"({"what":"faces","kind":"hole","diameter":"bolt"})") == Names{"bolts.1/side", "bolts.2/side"});
    CHECK(names(R"({"what":"faces","kind":"cylinder","diameter":"bolt"})") == Names{"bend/round(base/top|wall/right)", "bolts.1/side", "bolts.2/side"}); // the fillet has a radius of 4 mm
    CHECK(names(R"({"what":"faces","kind":"hole","direction":"-z"})") == Names{"bolts.1/side", "bolts.2/side"});
    CHECK(names(R"({"what":"faces","kind":"shaft"})").empty());
    CHECK(names(R"({"what":"faces","kind":"cylinder","direction":"x"})") == Names{"pin/side"});
    CHECK(names(R"({"what":"faces","feature":"pocket"})") == Names{"pocket/back", "pocket/bottom", "pocket/front", "pocket/left", "pocket/right"});
    CHECK(names(R"({"what":"faces","direction":"z"})") == Names{"base/top", "pocket/bottom", "wall/top"});
    CHECK(names(R"({"what":"faces","direction":"-z"})") == Names{"base/bottom"});
    CHECK(names(R"({"what":"faces","side":"top"})") == Names{"wall/top"});
    CHECK(names(R"({"what":"edges","feature":"pocket","direction":"z"})") == Names{"pocket/back & pocket/left", "pocket/back & pocket/right", "pocket/front & pocket/left", "pocket/front & pocket/right"});
    CHECK(names(R"({"what":"edges","feature":"pocket","corner":"inside"})").size() == 8); // four at the floor and four upright
    CHECK(names(R"({"what":"edges","feature":"pocket","corner":"outside"})").size() == 4); // around the opening
    CHECK(names(R"({"what":"edges","corner":"smooth"})") == Names{"base/top & bend/round(base/top|wall/right)", "bend/round(base/top|wall/right) & wall/right"});
    CHECK(names(R"({"what":"edges","kind":"circle","side":"bottom"})") == Names{"base/bottom & bolts.1/side", "base/bottom & bolts.2/side"});
    CHECK(names(R"({"what":"edges","side":"top"})").size() == 4);
    CHECK(names(R"({"what":"edges","face":["base/top","bolts.1/side"]})") == Names{"base/top & bolts.1/side"});
    const Json nearest = find_geometry(s.document(), Json::parse(R"({"what":"edges","near":[40,15,11],"limit":1})"));
    REQUIRE(nearest["edges"].size() == 1);
    CHECK(nearest["edges"][0]["name"] == "base/top & bolts.1/side");
    // A pin on a plate is a shaft, and so is a round part itself.
    const Session round = made(R"([{"cmd":"cylinder","name":"disc","diameter":50,"height":5},{"cmd":"cylinder","name":"pin","diameter":8,"height":30},{"cmd":"hole","name":"eye","diameter":3,"at":[0,0,30]}])");
    const Json shafts = find_geometry(round.document(), Json::parse(R"({"what":"faces","kind":"shaft","order":"largest"})"));
    REQUIRE(shafts["found"] == 2);
    CHECK(shafts["faces"][0]["name"] == "disc/side"); // 785 mm2, the pin has 628 mm2
    CHECK(shafts["faces"][1]["name"] == "pin/side");
    CHECK(find_geometry(round.document(), Json::parse(R"({"what":"faces","kind":"hole"})"))["faces"][0]["name"] == "eye/side");

    const Json largest = find_geometry(s.document(), Json::parse(R"({"what":"faces","order":"largest","limit":1})"));
    CHECK(largest["faces"][0]["name"] == "base/bottom");
    CHECK(largest["found"].get<int>() > 1);
    CHECK_THAT(largest["hint"].get<std::string>(), ContainsSubstring("Only the first 1"));
    CHECK_THAT(largest["faces"][0]["area_mm2"].get<double>(), WithinAbs(6000 - 2 * 3.14159265358979 * 16, 1e-5));

    // Nothing found is explained, and mistakes are refused.
    const Json none = find_geometry(s.document(), Json::parse(R"({"what":"faces","kind":"cylinder","diameter":7})"));
    CHECK(none["found"] == 0);
    CHECK_THAT(none["hint"].get<std::string>(), ContainsSubstring("diameters: 5 and 8 mm"));
    const auto refused = [&](const char *query, const char *message) { CHECK_THROWS_MATCHES(find_geometry(s.document(), Json::parse(query)), Error, MessageMatches(ContainsSubstring(message))); };
    refused(R"({"what":"faces","corner":"inside"})", "only goes with \"what\": \"edges\"");
    refused(R"({"what":"edges","feature":"poket"})", "Did you mean \"pocket\"?");
    refused(R"({"what":"edges","face":"base/tp"})", "Did you mean \"base/top\"?");
    refused(R"({"what":"walls"})", "faces");
    refused(R"({"kind":"flat"})", "needs \"what\"");
    CHECK_THROWS_MATCHES(find_geometry(Document{}, Json::parse(R"({"what":"faces"})")), Error, MessageMatches(ContainsSubstring("no body yet")));
}

TEST_CASE("What was found can be used in a fillet", "[pictures]") {
    // Two pockets cut the front edge of the box into three pieces, all between the same faces.
    Session s = made(R"([{"cmd":"box","name":"b","size":[100,60,20]},{"cmd":"box","name":"p","corner":[20,-1,10],"size":[10,20,20],"operation":"cut"},{"cmd":"box","name":"q","corner":[60,-1,10],"size":[10,20,20],"operation":"cut"}])");
    const Json found = find_geometry(s.document(), Json::parse(R"({"what":"edges","face":["b/front","b/top"]})"));
    REQUIRE(found["found"] == 3);
    double lengths = 0;
    for (const Json &e : found["edges"]) {
        lengths += e["length_mm"].get<double>();
        REQUIRE(e["pick"].contains("near"));
        Session one{Document(s.document())};
        const double before = geometry::measure(one.document().body()).volume;
        const Outcome o = one.run({{"cmd", "chamfer"}, {"distance", 2}, {"edges", Json::array({e["pick"]})}});
        INFO(o.message);
        REQUIRE(o.ok);
        CHECK_THAT(before - geometry::measure(one.document().body()).volume, WithinAbs(2 * e["length_mm"].get<double>(), 1e-6)); // 2 x 2 / 2 per mm
    }
    CHECK_THAT(lengths, WithinAbs(80, 1e-6));
}
