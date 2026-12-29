// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Makes PlaneGCS fast enough for large sketches, by giving it many small problems instead of one large one.
#pragma once
#include <functional>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

#include "GCS.h"

namespace cad::sketch {

// Solves a sketch in small steps with PlaneGCS, whose time grows with the cube of the number of linked constraints.
//
// 1. Finds which constraints determine which values (matching in a graph of equations and unknowns).
// 2. Splits the sketch into groups that can be solved one after the other, each using the results of the ones before it.
// 3. Moves each group along with the geometry it depends on before solving it, so that it keeps its shape and does not
//    flip over to a mirrored solution.
// 4. Checks every equation at the end. If anything is off, solves the whole sketch at once instead.
class SplitSolver {
public:
    // Values. Pointers stay valid as long as the solver exists.
    double *fixed(double v) {
        if (values_.size() == values_.capacity()) throw std::length_error("too many values in one sketch");
        return &values_.emplace_back(v);
    }
    double *unknown(double v);
    GCS::Point point(double x, double y);
    GCS::Point fixed_point(double x, double y);

    // Any PlaneGCS constraint. It is made several times, always from the current values. The tag is the number the user sees;
    // several equations can share one.
    void add(std::function<GCS::Constraint *()> make, int tag);
    void coincident(GCS::Point p, GCS::Point q, int tag);
    void horizontal(GCS::Point p, GCS::Point q, int tag);
    void distance(GCS::Point p, GCS::Point q, double *d, int tag);
    void angle(GCS::Point from1, GCS::Point to1, GCS::Point from2, GCS::Point to2, double *a, int tag);

    struct Result {
        bool solved = false;
        bool whole = false;       // the split did not work and the whole sketch was solved at once
        std::vector<int> problem; // tags of constraints that repeat or contradict others
        std::vector<int> stuck;   // if not solved: tags in the first group without a solution
    };
    Result solve(); // changes nothing if every equation is met already
    Result solve_whole(); // the plain way, for comparison
    bool solve_not_needed() { return all_met(); }

    // Changes dimensions in small steps, so that the sketch moves to its new shape instead of jumping to another one that
    // also fits. If the change is impossible, everything stays as it was. "shifts" moves unknowns along by this much, for
    // example because they were drawn at a position that depends on the same dimension.
    Result change(const std::vector<std::pair<double *, double>> &new_values, int steps = 10, const std::vector<std::pair<double *, double>> &shifts = {});

    int freedom(); // how many values can still move; as counted by the structure

    // The same from the slopes of the equations at the current position. This also sees dependencies that come from the
    // geometry, such as a rectangle with one more right angle.
    struct Analysis {
        int freedom = 0;
        std::vector<const double *> loose; // unknowns that can still move
        std::vector<int> repeated;         // tags of constraints that say nothing new; the later one is named
    };
    Analysis analyse();
    // For each equation that says nothing new: the tags of the constraints that already say the same, and its own.
    std::vector<std::vector<int>> repeated_groups();
    void drop_repeated(); // leaves those out when solving, which is faster; they are still checked at the end
    void start_over();    // uses all equations again, and treats the current position as drawn by the user
    std::size_t groups();
    std::size_t largest_group();

    // Dragging. Only what is linked to the point and can still move is solved.
    bool start_drag(const GCS::Point &p); // false if the point cannot move
    bool drag_to(double x, double y);
    void end_drag() { drag_.reset(), drag_unknowns_.clear(); }

private:
    struct Equation {
        std::function<GCS::Constraint *()> make; // a PlaneGCS system owns its constraints, so each gets its own copy
        std::unique_ptr<GCS::Constraint> own;
        std::vector<int> unknowns, points;
        int tag;
        bool dropped = false;
    };
    struct Group {
        enum Kind { Repeated, Exact, Free } kind = Exact;
        std::vector<int> equations, unknowns;
    };
    struct PointData {
        double *x, *y;
        double old_x, old_y; // after the last solve
    };

    void plan();
    void follow(const Group &group);
    bool newton(const Group &group);
    void polish(const Group &group);
    std::vector<char> independent(const std::vector<int> &equations, const std::vector<int> &unknowns, std::vector<char> *loose) const;
    double drag_closer(double x, double y);
    bool solve_group(const Group &group, std::vector<int> &problem);
    void rescale();
    bool all_met();
    void remember();

    // PlaneGCS sorts values by address. In one block that is always the order in which they were added, so the same sketch
    // always gives the same result. The block never grows, because that would move it.
    static constexpr std::size_t kMostValues = 1 << 17;
    std::vector<double> values_ = [] {
        std::vector<double> v;
        v.reserve(kMostValues);
        return v;
    }();
    std::vector<double *> unknowns_;
    std::unordered_map<const double *, int> unknown_index_, point_index_;
    std::vector<PointData> points_;
    std::vector<Equation> equations_;
    std::vector<Group> plan_;
    std::vector<char> last_says_new_; // by equation, from the last analysis
    bool planned_ = false;
    bool solved_before_ = false; // until then the points are where the user drew them

    std::unique_ptr<GCS::System> drag_;
    GCS::VEC_pD drag_unknowns_;
    GCS::Point drag_point_{};
    std::vector<double> drag_start_, drag_reached_; // values at the start, and the last time the point was at the pointer
    double *drag_x_ = nullptr, *drag_y_ = nullptr;
};

} // namespace cad::sketch
