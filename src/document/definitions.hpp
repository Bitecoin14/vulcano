// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The machine-readable definition of every command (feature AI-01). Checking, documentation and the JSON schema that AI
// tools read all come from this one table, so they can't drift apart.
#pragma once
#include "expression.hpp"
#include "text.hpp"

#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace cad {

using Json = nlohmann::ordered_json; // keeps the order in which things were written

enum class ParamType { Length, Angle, Number, Text, Name, Value, Flag, Choice, Direction, Point, Points, Edges, Object, Point2, Names, Shapes, Constraints, Content, Commands };

struct Param {
    std::string name;
    ParamType type;
    bool required;
    std::string help;
    std::vector<std::string> choices = {};
};

struct Definition {
    std::string name, help;
    bool is_feature; // adds a step to the feature tree
    std::vector<Param> params;
};

// A command that works on a box called "plate" (100 x 60 x 20 mm) with the sketch "outline". The tests run every one of them.
Json example(const std::string &command);

const std::vector<Definition> &definitions();
const Definition *find_definition(const std::string &name);

// What a sketch is made of: {"shape": "line", ...} and {"constraint": "parallel", ...}.
const std::vector<Definition> &shape_definitions();
const std::vector<Definition> &constraint_definitions();

// Throws Error if something is missing, unknown or of the wrong kind. Expressions are not evaluated yet.
void validate(const Definition &definition, const Json &args);

// Replaces expressions by numbers: mm, radians, and directions as [x, y, z].
Json resolve(const Definition &definition, const Json &args, const ParameterLookup &lookup);

// Calls "use" for every expression in the values, but not for names and texts.
void each_expression(const Definition &definition, const Json &args, const std::function<void(const std::string &)> &use);

Json schema(); // all commands as JSON Schema
Json schema_of(const Definition &definition); // the values of one definition

} // namespace cad
