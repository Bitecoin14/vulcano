// SPDX-License-Identifier: LGPL-2.1-or-later
//
// What the program says about its own speed and memory: the recorder, the table of reactions, and the costs of each feature.
#include "perf_report.hpp"
#include "reactions.hpp"
#include "session.hpp"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <filesystem>
#include <numeric>

using namespace cad;
using Catch::Matchers::WithinAbs;

namespace {
constexpr std::uint64_t kMs = 1'000'000;

void must(Session &s, const char *commands) {
    const Json json = Json::parse(commands);
    const Outcome o = json.is_array() ? s.run_all(json) : s.run(json);
    INFO(o.message);
    REQUIRE(o.ok);
}
std::map<std::string, std::uint64_t> times(const Document &d) {
    std::map<std::string, std::uint64_t> out;
    for (const Feature &f : d.features) out[f.name] = f.took;
    return out;
}
} // namespace

TEST_CASE("Reactions are counted in the right column", "[perf]") {
    perf::Reactions table;
    const auto count = [&](double ms) { table.count(perf::Action::Preview, static_cast<std::uint64_t>(ms * 1e6)); };
    for (const double ms : {0.0, 0.999, 1.0, 1.999, 15.9, 16.0, 99.9, 100.0, 199.0, 200.0, 5000.0}) count(ms);
    std::vector<std::uint32_t> row;
    for (std::size_t c = 0; c < perf::kReactionColumns; ++c) row.push_back(table.at(perf::Action::Preview, c));
    CHECK(row == std::vector<std::uint32_t>{2, 2, 0, 0, 1, 1, 0, 1, 2, 2}); // below 1, 2, 5, 10, 16, 33, 50, 100, 200, longer
    CHECK(table.total(perf::Action::Preview) == 11);
    CHECK(table.total(perf::Action::Save) == 0);
    table.clear();
    CHECK(table.total(perf::Action::Preview) == 0);
}

TEST_CASE("A long row of short operations needs one event for each second", "[perf]") {
    auto &recorder = perf::Recorder::instance();
    recorder.clear();
    {
        perf::Series pictures(perf::Subsystem::Rendering);
        for (std::uint64_t i = 0; i < 250; ++i) pictures.add((1000 + i * 10) * kMs, 3 * kMs); // 100 pictures a second for 2.5 s
    }
    const auto events = recorder.snapshot();
    REQUIRE(events.size() == 3);
    CHECK((events[0].start_ns == 1000 * kMs && events[0].duration_ns == 300 * kMs));
    CHECK((events[1].start_ns == 2000 * kMs && events[1].duration_ns == 300 * kMs));
    CHECK((events[2].start_ns == 3000 * kMs && events[2].duration_ns == 150 * kMs));
    // It lies beside other operations of the same thread, never inside them.
    { perf::Zone zone(perf::Subsystem::Interface); }
    for (const perf::Event &e : recorder.snapshot()) CHECK((e.subsystem == perf::Subsystem::Interface) == (e.thread < 0x8000));
    recorder.clear();
}

TEST_CASE("Activity counts nested work once, in the right slice", "[perf]") {
    using perf::Subsystem;
    // Commands from 0 to 1000 ms, with a fillet inside from 200 to 500 ms, in which naming takes 490 to 500 ms. Another thread saves.
    const std::vector<perf::Event> events{{0, 1000 * kMs, 1, 0, Subsystem::Commands}, {200 * kMs, 300 * kMs, 1, 0, Subsystem::Fillet}, {490 * kMs, 10 * kMs, 1, 0, Subsystem::Naming}, {900 * kMs, 400 * kMs, 0, 1, Subsystem::Saving}};
    const auto busy = perf::activity(events, 0, 250 * kMs, 4);
    const auto row = [&](Subsystem s) { return busy[static_cast<std::size_t>(s)]; };
    const auto same = [](const std::vector<double> &a, const std::vector<double> &b) {
        for (std::size_t i = 0; i < b.size(); ++i) CHECK_THAT(a.at(i), WithinAbs(b[i], 1e-9));
    };
    same(row(Subsystem::Commands), {200, 0, 250, 250});
    same(row(Subsystem::Fillet), {50, 240, 0, 0});
    same(row(Subsystem::Naming), {0, 10, 0, 0});
    same(row(Subsystem::Saving), {0, 0, 0, 100}); // the rest comes after the last slice
    same(perf::activity(events, 450 * kMs, 100 * kMs, 1)[static_cast<std::size_t>(Subsystem::Fillet)], {40}); // starts in the middle

    const perf::Summary s = perf::summarise(events);
    CHECK_THAT(s.total_ms, WithinAbs(1400, 1e-9));
    CHECK(s.subsystems[0].name == "Commands");
    CHECK_THAT(s.subsystems[0].ms, WithinAbs(700, 1e-9));

    CHECK(perf::heat_level(0) == 0);
    CHECK(perf::heat_level(1e-9) == 1);
    CHECK(perf::heat_level(0.5) == 4);
    CHECK(perf::heat_level(1) == 7);
}

TEST_CASE("Every feature remembers how long it took", "[perf]") {
    Session s;
    must(s, R"([{"cmd":"box","name":"plate","size":[60,40,10]},{"cmd":"hole","name":"a","diameter":5,"at":[[10,10,10],[50,10,10],[10,30,10]]},
                {"cmd":"hole","name":"b","diameter":5,"at":[50,30,10]},{"cmd":"fillet","name":"soft","edges":[{"between":["plate/left","plate/front"]}],"radius":3}])");
    const auto first = times(s.document());
    for (const auto &[name, ns] : first) CHECK((ns > 0 && ns < 60'000 * kMs));
    CHECK_THAT(static_cast<double>(first.at("a")) / static_cast<double>(first.at("b")), WithinAbs(3, 0.01)); // cut together: 3 holes and 1

    must(s, R"({"cmd":"edit","feature":"soft","set":{"radius":4}})");
    auto second = times(s.document());
    CHECK(second.at("soft") != first.at("soft"));
    second["soft"] = first.at("soft");
    CHECK(second == first); // nothing else was calculated

    // Opening a file calculates nothing, so there is nothing to say. Measuring changes only the times.
    const auto path = std::filesystem::temp_directory_path() / "vulcano-times.vpart";
    save(s.document(), path);
    Session opened(load(path));
    std::filesystem::remove(path);
    for (const FeatureCost &c : feature_costs(opened.document())) CHECK(c.ms == 0);
    const std::string before = to_json(opened.document()).dump();
    const auto *body = &opened.document().bodies()[0].shape.get();
    opened.time_features();
    for (const FeatureCost &c : feature_costs(opened.document())) CHECK(c.ms > 0);
    CHECK(to_json(opened.document()).dump() == before);
    CHECK(&opened.document().bodies()[0].shape.get() == body);
    CHECK(opened.undo_steps() == 0);
}

TEST_CASE("Memory counts shared parts once", "[perf]") {
    Session s;
    must(s, R"([{"cmd":"box","name":"plate","size":[60,40,10]},{"cmd":"hole","name":"a","diameter":5,"at":[30,20,10]}])");
    const auto costs = feature_costs(s.document());
    REQUIRE(costs.size() == 2);
    // A box has 6 faces, 12 edges and 8 corners. The hole adds its wall, 2 circles, a seam and 2 corners, and makes top and bottom anew.
    CHECK(costs[0].bytes == 6 * 1500 + 12 * 1200 + 8 * 300);
    CHECK(costs[1].bytes == 3 * 1500 + 3 * 1200 + 2 * 300);

    // Cut together: 4 walls, top and bottom, and 4 times 3 edges and 2 corners. Three of the four walls belong to "a".
    Session t;
    must(t, R"([{"cmd":"box","name":"plate","size":[60,40,10]},{"cmd":"hole","name":"a","diameter":5,"at":[[10,10,10],[50,10,10],[10,30,10]]},
                {"cmd":"hole","name":"b","diameter":5,"at":[50,30,10]}])");
    const std::size_t together = 6 * 1500 + 4 * (3 * 1200 + 2 * 300);
    auto shared = feature_costs(t.document());
    CHECK(shared[1].bytes == together * 3 / 4);
    CHECK(shared[2].bytes == together / 4);
    // Only opened: there is one body with 6 + 3 + 1 faces.
    const auto path = std::filesystem::temp_directory_path() / "vulcano-memory.vpart";
    save(t.document(), path);
    shared = feature_costs(load(path));
    std::filesystem::remove(path);
    const std::size_t whole = 10 * 1500 + (12 + 4 * 3) * 1200 + (8 + 4 * 2) * 300;
    CHECK(shared[0].bytes == whole * 6 / 10);
    CHECK(shared[1].bytes == whole * 3 / 10);
    CHECK(shared[2].bytes == whole * 1 / 10);

    CHECK(feature_of("plate/top") == "plate");
    CHECK(feature_of("a.12/side") == "a");
    CHECK(feature_of("fillet1/round(plate/left|plate/top)") == "fillet1");
}
