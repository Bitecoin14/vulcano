// SPDX-License-Identifier: LGPL-2.1-or-later
//
// A parser that calculates while it reads, without building a tree first. Each function handles one level of precedence and calls
// the next one: sum, product, sign, power, atom. Every value carries its unit along, so "5 mm + 3 deg" is refused where it happens.
#include "expression.hpp"

#include "error.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <numbers>
#include <vector>

namespace cad {
namespace {

struct Unit {
    std::string_view name;
    double factor;
    bool is_length;
};
constexpr std::array kUnits{Unit{"mm", 1, true},      Unit{"cm", 10, true},    Unit{"m", 1000, true}, Unit{"um", 0.001, true},
                            Unit{"in", 25.4, true},   Unit{"ft", 304.8, true}, Unit{"deg", std::numbers::pi / 180, false},
                            Unit{"rad", 1.0, false}};
constexpr std::array<std::string_view, 9> kFunctions{"sin", "cos", "tan", "atan2", "sqrt", "abs", "min", "max", "round"};

bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }

const Unit *find_unit(std::string_view name) {
    const auto it = std::find_if(kUnits.begin(), kUnits.end(), [&](const Unit &u) { return u.name == name; });
    return it == kUnits.end() ? nullptr : &*it;
}

std::string unit_text(const Quantity &q) {
    if (!q.length && !q.angle) return "a plain number";
    if (q.length == 1 && !q.angle) return "a length";
    if (!q.length && q.angle == 1) return "an angle";
    if (q.length == 2 && !q.angle) return "an area";
    if (q.length == 3 && !q.angle) return "a volume";
    return "mm^" + std::to_string(q.length) + " rad^" + std::to_string(q.angle);
}

class Parser {
public:
    Parser(std::string_view text, const ParameterLookup &lookup) : text_(text), lookup_(lookup) {
        if (text.size() > 1000) throw Error("The expression is longer than 1000 characters.");
    }
    Quantity all() {
        const Quantity q = sum();
        skip();
        if (at_ < text_.size()) fail("Unexpected \"" + std::string(1, text_[at_]) + "\"");
        if (!std::isfinite(q.value)) throw Error("\"" + std::string(text_) + "\" has no finite value.");
        return q;
    }

private:
    [[noreturn]] void fail(const std::string &what) const {
        throw Error(what + " at position " + std::to_string(at_ + 1) + " in \"" + std::string(text_) + "\".");
    }
    void skip() {
        while (at_ < text_.size() && (text_[at_] == ' ' || text_[at_] == '\t')) ++at_;
    }
    bool take(char c) {
        skip();
        if (at_ >= text_.size() || text_[at_] != c) return false;
        ++at_;
        return true;
    }
    std::string_view word() {
        const std::size_t start = at_;
        while (at_ < text_.size() && (is_letter(text_[at_]) || is_digit(text_[at_]))) ++at_;
        return text_.substr(start, at_ - start);
    }

    Quantity sum() {
        if (++depth_ > 100) fail("Too many brackets");
        Quantity a = product();
        for (;;) {
            const bool plus = take('+');
            if (!plus && !take('-')) break;
            const Quantity b = product();
            if (a.length != b.length || a.angle != b.angle)
                fail("Can't " + std::string(plus ? "add " : "subtract ") + unit_text(b) + (plus ? " to " : " from ") + unit_text(a) + "; add a unit such as mm or deg");
            a.value += plus ? b.value : -b.value;
        }
        --depth_;
        return a;
    }
    Quantity product() {
        Quantity a = sign();
        for (;;) {
            const bool times = take('*');
            if (!times && !take('/')) return a;
            const Quantity b = sign();
            if (!times && b.value == 0) fail("Division by zero");
            a.value = times ? a.value * b.value : a.value / b.value;
            a.length += times ? b.length : -b.length;
            a.angle += times ? b.angle : -b.angle;
        }
    }
    Quantity sign() {
        bool minus = false;
        for (;;) {
            if (take('-')) minus = !minus;
            else if (!take('+')) break;
        }
        Quantity q = power();
        if (minus) q.value = -q.value;
        return q;
    }
    int exponent() {
        skip();
        const std::size_t start = at_;
        while (at_ < text_.size() && is_digit(text_[at_])) ++at_;
        if (at_ == start || at_ - start > 1) fail("A power must be a whole number from 0 to 9");
        return text_[start] - '0';
    }
    Quantity power() {
        Quantity q = atom();
        if (take('^')) {
            const int n = exponent();
            q = {std::pow(q.value, n), q.length * n, q.angle * n};
        }
        return q;
    }
    Quantity number() {
        double value = 0;
        const auto [end, error] = std::from_chars(text_.data() + at_, text_.data() + text_.size(), value);
        if (error != std::errc()) fail("Not a number");
        at_ = static_cast<std::size_t>(end - text_.data());
        // "5 mm^2" means five square millimetres, not (5 mm)^2.
        const std::size_t before = at_;
        skip();
        const std::string_view name = word();
        const Unit *unit = find_unit(name);
        if (!unit) {
            if (!name.empty()) at_ = before, skip(), fail("\"" + std::string(name) + "\" is not a unit; use * to multiply");
            at_ = before;
            return {value, 0, 0};
        }
        const int n = take('^') ? exponent() : 1;
        return {value * std::pow(unit->factor, n), unit->is_length ? n : 0, unit->is_length ? 0 : n};
    }
    Quantity atom() {
        skip();
        if (at_ >= text_.size()) fail("Something is missing");
        if (take('(')) {
            const Quantity q = sum();
            if (!take(')')) fail("A closing bracket is missing");
            return q;
        }
        if (is_digit(text_[at_]) || text_[at_] == '.') return number();
        if (!is_letter(text_[at_])) fail("Unexpected \"" + std::string(1, text_[at_]) + "\"");
        const std::string name(word());
        if (std::find(kFunctions.begin(), kFunctions.end(), name) != kFunctions.end()) return function(name);
        if (find_unit(name)) fail("The unit \"" + name + "\" needs a number in front");
        if (name == "pi") return {std::numbers::pi, 0, 0};
        return lookup_(name);
    }
    Quantity function(const std::string &name) {
        if (!take('(')) fail("\"" + name + "\" needs a value in brackets");
        std::vector<Quantity> args{sum()};
        while (take(',')) args.push_back(sum());
        if (!take(')')) fail("A closing bracket is missing");
        const bool many = name == "min" || name == "max";
        const std::size_t wanted = name == "atan2" ? 2 : 1;
        if (!many && args.size() != wanted) fail("\"" + name + "\" needs " + std::to_string(wanted) + (wanted == 1 ? " value" : " values"));
        for (const Quantity &q : args)
            if (q.length != args[0].length || q.angle != args[0].angle) fail("The values for \"" + name + "\" have different units");
        Quantity q = args[0];
        if (name == "sin" || name == "cos" || name == "tan") {
            if (q.length || q.angle != 1) fail("\"" + name + "\" needs an angle, such as 30 deg");
            return {name == "sin" ? std::sin(q.value) : name == "cos" ? std::cos(q.value) : std::tan(q.value), 0, 0};
        }
        if (name == "atan2") return {std::atan2(args[0].value, args[1].value), 0, 1};
        if (name == "sqrt") {
            if (q.value < 0) fail("There is no square root of a negative number");
            if (q.length % 2 || q.angle % 2) fail("The square root of " + unit_text(q) + " has no unit");
            return {std::sqrt(q.value), q.length / 2, q.angle / 2};
        }
        if (name == "abs") q.value = std::abs(q.value);
        if (name == "round") {
            if (q.angle) fail("\"round\" works on lengths and plain numbers");
            q.value = std::round(q.value);
        }
        for (const Quantity &other : args) q.value = name == "min" ? std::min(q.value, other.value) : name == "max" ? std::max(q.value, other.value) : q.value;
        return q;
    }

    std::string_view text_;
    const ParameterLookup &lookup_;
    std::size_t at_ = 0;
    int depth_ = 0;
};

[[noreturn]] void wrong_unit(const Quantity &q, std::string_view what, const char *wanted) {
    throw Error("\"" + std::string(what) + "\" must be " + wanted + ", but the value is " + unit_text(q) + ".");
}

} // namespace

Quantity evaluate(std::string_view text, const ParameterLookup &lookup) { return Parser(text, lookup).all(); }

std::set<std::string> names_used(std::string_view text) {
    std::set<std::string> out;
    for (std::size_t i = 0; i < text.size();) {
        if (is_digit(text[i]) || text[i] == '.') { // skip numbers, including "1e5"
            while (i < text.size() && (is_digit(text[i]) || is_letter(text[i]) || text[i] == '.')) ++i;
        } else if (is_letter(text[i])) {
            const std::size_t start = i;
            while (i < text.size() && (is_letter(text[i]) || is_digit(text[i]))) ++i;
            if (const auto name = text.substr(start, i - start); is_valid_name(name)) out.emplace(name);
        } else ++i;
    }
    return out;
}

double to_length(const Quantity &q, std::string_view what) {
    if ((q.length != 1 && q.length != 0) || q.angle) wrong_unit(q, what, "a length");
    return q.value;
}
double to_angle(const Quantity &q, std::string_view what) {
    if (q.length || (q.angle != 1 && q.angle != 0)) wrong_unit(q, what, "an angle");
    return q.angle ? q.value : q.value * std::numbers::pi / 180;
}
double to_number(const Quantity &q, std::string_view what) {
    if (q.length || q.angle) wrong_unit(q, what, "a plain number");
    return q.value;
}

bool is_valid_name(std::string_view name) {
    return !name.empty() && name.size() <= 64 && is_letter(name[0]) && std::all_of(name.begin(), name.end(), [](char c) { return is_letter(c) || is_digit(c); }) &&
           !find_unit(name) && name != "pi" && std::find(kFunctions.begin(), kFunctions.end(), name) == kFunctions.end();
}

std::string format(double value) {
    std::array<char, 32> text{};
    const auto result = std::to_chars(text.data(), text.data() + text.size(), value);
    return {text.data(), result.ptr};
}

} // namespace cad
