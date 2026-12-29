// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Expressions with units, texts for messages, and starting other programs.
#include "definitions.hpp"
#include "error.hpp"
#include "expression.hpp"
#include "process.hpp"

#include <chrono>
#include <numbers>
#include <thread>
#include <utility>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

using namespace cad;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
using Catch::Matchers::WithinRel;

// Not tests, but the other programs for the next one. They end by themselves in case somebody starts them.
TEST_CASE("Uses the processor all the time", "[.busy]") {
    for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10); std::chrono::steady_clock::now() < end;) {}
}
TEST_CASE("Mostly waits, and works a little in between", "[.waiting]") {
    for (int i = 0; i < 200; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

TEST_CASE("Other programs are stopped when they take too long", "[base]") {
#ifdef _WIN32
    const char *const program = "C:/Windows/System32/ping.exe";
    const std::vector<std::string> slow{"-n", "20", "127.0.0.1"}, quick{"-n", "1", "127.0.0.1"};
#else
    const char *const program = "/bin/sleep";
    const std::vector<std::string> slow{"20"}, quick{"0"};
#endif
    Limits limits;
    limits.seconds = 0.3;
    CHECK(run_process(program, slow, limits).ended == Ended::TooSlow);
    limits.seconds = 20;
    const ProcessResult done = run_process(program, quick, limits);
    // One that does nothing is stopped sooner, and one that works is not.
    limits.idle = 0.5;
    CHECK(run_process(program, slow, limits).ended == Ended::Stuck);
    limits.seconds = 2, limits.idle = 1;
#ifdef _WIN32
    const auto self = program_folder() / "cad_tests.exe";
#else
    const auto self = program_folder() / "cad_tests";
#endif
    CHECK(run_process(self, {"[.busy]"}, limits).ended == Ended::TooSlow);
    CHECK(run_process(self, {"[.waiting]"}, limits).ended == Ended::TooSlow); // as when reading from a slow disk
    CHECK((done.ended == Ended::Normally && done.code == 0));
    CHECK(run_process("no such program", {}, {}).ended == Ended::NotStarted);
}

namespace {
Quantity lookup(const std::string &name) {
    if (name == "height") return {20, 1, 0};
    if (name == "tilt") return {std::numbers::pi / 6, 0, 1};
    if (name == "count") return {4, 0, 0};
    throw Error("There is no parameter called \"" + name + "\".");
}
} // namespace

TEST_CASE("Expressions have the right value and unit", "[base]") {
    const struct {
        const char *text;
        double value;
        int length, angle;
    } cases[] = {
        {"5", 5, 0, 0},
        {" 2.5 mm ", 2.5, 1, 0},
        {"2 cm + 5 mm", 25, 1, 0},
        {"1 in", 25.4, 1, 0},
        {"1 ft", 304.8, 1, 0},
        {"0.1 m - 1 mm", 99, 1, 0},
        {"250 um", 0.25, 1, 0},
        {"height * 2 + 5 mm", 45, 1, 0},
        {"height / 4 / count", 1.25, 1, 0},
        {"height / 5 mm", 4, 0, 0},
        {"(1 + 2) * 3 - -4", 13, 0, 0},
        {"2 + 3 * 4", 14, 0, 0},
        {"-2^2", -4, 0, 0},
        {"5 mm^2", 5, 2, 0},
        {"(5 mm)^2", 25, 2, 0},
        {"1 cm^2", 100, 2, 0},
        {"height^3", 8000, 3, 0},
        {"sqrt(9 mm^2)", 3, 1, 0},
        {"180 deg", std::numbers::pi, 0, 1},
        {"height * sin(tilt)", 10, 1, 0},
        {"atan2(1 mm, 1 mm)", std::numbers::pi / 4, 0, 1},
        {"min(3 mm, height, 7 mm)", 3, 1, 0},
        {"max(3, 9, 7)", 9, 0, 0},
        {"round(height / 7)", 3, 1, 0},
        {"1.5e2 mm", 150, 1, 0},
        {"2 * pi", 2 * std::numbers::pi, 0, 0},
    };
    for (const auto &c : cases) {
        CAPTURE(c.text);
        const Quantity q = evaluate(c.text, lookup);
        CHECK_THAT(q.value, WithinRel(c.value, 1e-12));
        CHECK(q.length == c.length);
        CHECK(q.angle == c.angle);
    }
}

TEST_CASE("Mistakes in expressions are explained", "[base]") {
    const std::pair<const char *, const char *> cases[] = {
        {"height + 5", "Can't add a plain number to a length; add a unit"},
        {"5 mm + 3 deg", "Can't add an angle to a length"},
        {"", "Something is missing"},
        {"2 *", "Something is missing at position 4"},
        {"(1 + 2", "closing bracket is missing"},
        {"1 / 0", "Division by zero"},
        {"5 apples", "\"apples\" is not a unit"},
        {"wide * 2", "no parameter called \"wide\""},
        {"sin(5 mm)", "needs an angle"},
        {"sqrt(-1)", "negative"},
        {"sqrt(5 mm)", "has no unit"},
        {"min(1 mm, 2)", "different units"},
        {"mm", "needs a number in front"},
        {"2 $ 3", "Unexpected \"$\""},
        {"1e300 * 1e300", "no finite value"},
        {"2 mm^12", "power must be"},
    };
    for (const auto &[text, message] : cases) {
        CAPTURE(text);
        CHECK_THROWS_MATCHES(evaluate(text, lookup), Error, MessageMatches(ContainsSubstring(message)));
    }
    CHECK_THROWS_AS(evaluate(std::string(500, '(') + "1" + std::string(499, ')'), lookup), Error);
    CHECK_THROWS_AS(evaluate(std::string(5000, '1'), lookup), Error);
}

TEST_CASE("Units are checked where a value is used", "[base]") {
    CHECK(to_length({5, 0, 0}, "size") == 5); // a plain number is mm
    CHECK_THAT(to_angle({90, 0, 0}, "tilt"), WithinRel(std::numbers::pi / 2, 1e-12)); // and degrees
    CHECK_THROWS_MATCHES(to_length({5, 2, 0}, "size"), Error, MessageMatches(ContainsSubstring("\"size\" must be a length, but the value is an area")));
    CHECK_THROWS_AS(to_number({5, 1, 0}, "count"), Error);
    CHECK(is_valid_name("wall_2"));
    for (const char *name : {"", "2wall", "mm", "sin", "pi", "wall-2", "a b", "caf\xc3\xa9"}) CHECK_FALSE(is_valid_name(name));
    CHECK(names_used("2 * wall + 1e5 mm - sin(tilt)") == std::set<std::string>{"wall", "tilt"});
    CHECK(did_you_mean("raduis", {"radius", "edges"}) == " Did you mean \"radius\"?");
    CHECK(did_you_mean("xyz", {"radius", "edges"}).empty());
}
