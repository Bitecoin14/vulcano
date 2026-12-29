// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Words used here: an equation is one condition from PlaneGCS, an unknown is a number that may move, and a group is a set of
// equations that have to be solved at the same time. plan finds the groups, solve goes through them in order, and analyse says what
// can still move.
#include "split_solver.hpp"

#include <algorithm>
#include <cmath>
#include <queue>

#include <Eigen/Dense>

namespace cad::sketch {

double *SplitSolver::unknown(double v) {
    double *p = fixed(v);
    unknown_index_[p] = static_cast<int>(unknowns_.size());
    unknowns_.push_back(p);
    planned_ = false;
    return p;
}

GCS::Point SplitSolver::point(double x, double y) {
    double *px = unknown(x), *py = unknown(y);
    point_index_[px] = point_index_[py] = static_cast<int>(points_.size());
    points_.push_back({px, py, x, y});
    return {px, py};
}

GCS::Point SplitSolver::fixed_point(double x, double y) {
    double *px = fixed(x), *py = fixed(y);
    point_index_[px] = point_index_[py] = static_cast<int>(points_.size());
    points_.push_back({px, py, x, y});
    return {px, py};
}

void SplitSolver::add(std::function<GCS::Constraint *()> make, int tag) {
    Equation e;
    e.own.reset(make());
    e.make = std::move(make);
    e.tag = tag;
    for (double *p : e.own->params()) {
        if (const auto u = unknown_index_.find(p); u != unknown_index_.end() && std::find(e.unknowns.begin(), e.unknowns.end(), u->second) == e.unknowns.end())
            e.unknowns.push_back(u->second);
        if (const auto q = point_index_.find(p); q != point_index_.end() && std::find(e.points.begin(), e.points.end(), q->second) == e.points.end())
            e.points.push_back(q->second);
    }
    equations_.push_back(std::move(e));
    planned_ = false;
}

void SplitSolver::coincident(GCS::Point p, GCS::Point q, int tag) {
    add([=] { return new GCS::ConstraintEqual(p.x, q.x); }, tag);
    add([=] { return new GCS::ConstraintEqual(p.y, q.y); }, tag);
}
void SplitSolver::horizontal(GCS::Point p, GCS::Point q, int tag) {
    add([=] { return new GCS::ConstraintEqual(p.y, q.y); }, tag);
}
void SplitSolver::distance(GCS::Point p, GCS::Point q, double *d, int tag) {
    add([=]() mutable { return new GCS::ConstraintP2PDistance(p, q, d); }, tag);
}
void SplitSolver::angle(GCS::Point from1, GCS::Point to1, GCS::Point from2, GCS::Point to2, double *a, int tag) {
    add([=]() mutable { return new GCS::ConstraintL2LAngle(from1, to1, from2, to2, a); }, tag);
}

// Dulmage-Mendelsohn decomposition: first the part with too many equations, then the part with exactly enough, split
// into its smallest groups in the order in which they depend on each other, then the part that can still move.
void SplitSolver::plan() {
    if (planned_) return;
    const int equations = static_cast<int>(equations_.size()), unknowns = static_cast<int>(unknowns_.size());
    std::vector<std::vector<int>> used_by(static_cast<std::size_t>(unknowns));
    for (int e = 0; e < equations; ++e)
        for (const int u : equations_[e].unknowns)
            if (!equations_[e].dropped) used_by[u].push_back(e);

    // Give as many equations as possible an unknown of their own (breadth first, so long chains need no deep recursion).
    std::vector<int> unknown_of(equations, -1), equation_of(unknowns, -1), seen(unknowns, -1), came_from(unknowns);
    for (int start = 0; start < equations; ++start) {
        if (equations_[start].dropped) continue;
        std::queue<int> open;
        open.push(start);
        int end = -1;
        while (!open.empty() && end < 0) {
            const int e = open.front();
            open.pop();
            for (const int u : equations_[e].unknowns) {
                if (seen[u] == start) continue;
                seen[u] = start;
                came_from[u] = e;
                if (equation_of[u] < 0) {
                    end = u;
                    break;
                }
                open.push(equation_of[u]);
            }
        }
        while (end >= 0) {
            const int e = came_from[end], next = unknown_of[e];
            unknown_of[e] = end;
            equation_of[end] = e;
            end = e == start ? -1 : next;
        }
    }

    enum Part : char { Middle, Over, Under };
    std::vector<Part> equation_part(equations, Middle), unknown_part(unknowns, Middle);
    std::vector<int> open;
    for (int e = 0; e < equations; ++e)
        if (unknown_of[e] < 0 && !equations_[e].dropped) equation_part[e] = Over, open.push_back(e);
    while (!open.empty()) {
        const int e = open.back();
        open.pop_back();
        for (const int u : equations_[e].unknowns) {
            if (unknown_part[u] == Over) continue;
            unknown_part[u] = Over;
            if (const int next = equation_of[u]; next >= 0 && equation_part[next] != Over) equation_part[next] = Over, open.push_back(next);
        }
    }
    for (int u = 0; u < unknowns; ++u)
        if (equation_of[u] < 0) unknown_part[u] = Under, open.push_back(u);
    while (!open.empty()) {
        const int u = open.back();
        open.pop_back();
        for (const int e : used_by[u]) {
            if (equation_part[e] == Under) continue;
            equation_part[e] = Under;
            if (const int next = unknown_of[e]; next >= 0 && unknown_part[next] != Under) unknown_part[next] = Under, open.push_back(next);
        }
    }

    plan_.clear();
    Group over{Group::Repeated, {}, {}}, under{Group::Free, {}, {}};
    for (int e = 0; e < equations; ++e)
        if (equation_part[e] != Middle) (equation_part[e] == Over ? over : under).equations.push_back(e);
    for (int u = 0; u < unknowns; ++u)
        if (unknown_part[u] != Middle) (unknown_part[u] == Over ? over : under).unknowns.push_back(u);
    if (!over.equations.empty()) plan_.push_back(std::move(over));

    // Tarjan's strongly connected components, without recursion. They come out with the ones needed first in front.
    std::vector<int> number(equations, -1), lowest(equations), stack;
    std::vector<char> on_stack(equations, 0);
    int counter = 0;
    struct Step {
        int equation;
        std::size_t next;
    };
    std::vector<Step> path;
    for (int start = 0; start < equations; ++start) {
        if (equation_part[start] != Middle || number[start] >= 0 || equations_[start].dropped) continue;
        path.push_back({start, 0});
        while (!path.empty()) {
            const int e = path.back().equation;
            if (path.back().next == 0) number[e] = lowest[e] = counter++, stack.push_back(e), on_stack[e] = 1;
            bool deeper = false;
            while (path.back().next < equations_[e].unknowns.size()) {
                const int u = equations_[e].unknowns[path.back().next++];
                const int other = equation_of[u];
                if (unknown_part[u] != Middle || other == e) continue;
                if (number[other] < 0) {
                    path.push_back({other, 0});
                    deeper = true;
                    break;
                }
                if (on_stack[other]) lowest[e] = std::min(lowest[e], number[other]);
            }
            if (deeper) continue;
            if (lowest[e] == number[e]) {
                Group group;
                int member;
                do {
                    member = stack.back();
                    stack.pop_back();
                    on_stack[member] = 0;
                    group.equations.push_back(member);
                    group.unknowns.push_back(unknown_of[member]);
                } while (member != e);
                plan_.push_back(std::move(group));
            }
            path.pop_back();
            if (!path.empty()) lowest[path.back().equation] = std::min(lowest[path.back().equation], lowest[e]);
        }
    }
    if (!under.unknowns.empty()) plan_.push_back(std::move(under));
    planned_ = true;
}

// Moves the group's points like the already solved points they are linked to: turned and shifted as one piece.
void SplitSolver::follow(const Group &group) {
    std::vector<int> known, moving;
    const auto in_group = [&](const double *p) {
        const auto u = unknown_index_.find(p);
        return u != unknown_index_.end() && std::find(group.unknowns.begin(), group.unknowns.end(), u->second) != group.unknowns.end();
    };
    for (const int e : group.equations)
        for (const int p : equations_[e].points) {
            auto &list = in_group(points_[p].x) || in_group(points_[p].y) ? moving : known;
            if (std::find(list.begin(), list.end(), p) == list.end()) list.push_back(p);
        }
    if (known.empty() || moving.empty()) return;
    double ox = 0, oy = 0, nx = 0, ny = 0;
    for (const int p : known) ox += points_[p].old_x, oy += points_[p].old_y, nx += *points_[p].x, ny += *points_[p].y;
    const double n = static_cast<double>(known.size());
    ox /= n, oy /= n, nx /= n, ny /= n;
    double along = 0, across = 0, size = 0;
    for (const int p : known) {
        const double ax = points_[p].old_x - ox, ay = points_[p].old_y - oy, bx = *points_[p].x - nx, by = *points_[p].y - ny;
        along += ax * bx + ay * by;
        across += ax * by - ay * bx;
        size += ax * ax + ay * ay;
    }
    const double length = std::hypot(along, across);
    const double c = size > 1e-12 && length > 1e-12 ? along / length : 1, s = size > 1e-12 && length > 1e-12 ? across / length : 0;
    for (const int p : moving) {
        const double ax = points_[p].old_x - ox, ay = points_[p].old_y - oy;
        if (in_group(points_[p].x)) *points_[p].x = nx + c * ax - s * ay;
        if (in_group(points_[p].y)) *points_[p].y = ny + s * ax + c * ay;
    }
}

// Newton's method for a small group with exactly one answer nearby. Gives up, and restores the start, unless every step is
// much shorter than the one before; PlaneGCS then takes over with its more careful method.
bool SplitSolver::newton(const Group &group) {
    const auto n = static_cast<Eigen::Index>(group.unknowns.size());
    if (n != static_cast<Eigen::Index>(group.equations.size()) || n > 150) return false;
    Eigen::VectorXd start(n), error(n);
    Eigen::MatrixXd slope = Eigen::MatrixXd::Zero(n, n);
    for (Eigen::Index i = 0; i < n; ++i) start[i] = *unknowns_[group.unknowns[i]];
    // Each equation only depends on a few unknowns: their row, column, and address.
    struct Cell {
        Eigen::Index row, column;
        double *value;
    };
    std::vector<Cell> cells;
    std::unordered_map<int, Eigen::Index> column;
    for (Eigen::Index i = 0; i < n; ++i) column[group.unknowns[i]] = i;
    for (Eigen::Index e = 0; e < n; ++e)
        for (const int u : equations_[group.equations[e]].unknowns)
            if (const auto c = column.find(u); c != column.end()) cells.push_back({e, c->second, unknowns_[u]});
    double last_step = 1e100;
    for (int round = 0; round < 12; ++round) {
        for (Eigen::Index e = 0; e < n; ++e) error[e] = equations_[group.equations[e]].own->error();
        for (const Cell &cell : cells) slope(cell.row, cell.column) = equations_[group.equations[cell.row]].own->grad(cell.value);
        const Eigen::FullPivLU<Eigen::MatrixXd> lu(slope);
        const double weakest = std::abs(lu.matrixLU()(n - 1, n - 1));
        if (!(weakest > 1e-6 * lu.maxPivot())) break; // repeated constraints, or a position without a clear answer
        const Eigen::VectorXd step = lu.solve(-error);
        const double size = step.lpNorm<Eigen::Infinity>();
        if (!(size < 0.5 * last_step) && size > 1e-12) break;
        for (Eigen::Index u = 0; u < n; ++u) *unknowns_[group.unknowns[u]] += step[u];
        last_step = size;
        if (size < 1e-11) return true;
    }
    for (Eigen::Index i = 0; i < n; ++i) *unknowns_[group.unknowns[i]] = start[i];
    return false;
}

// The shortest move that meets the equations, also if some of them repeat others or the group can still move. PlaneGCS stops a
// little earlier than wanted in such cases. Only for starting points that are nearly right.
void SplitSolver::polish(const Group &group) {
    const auto n = static_cast<Eigen::Index>(group.unknowns.size()), m = static_cast<Eigen::Index>(group.equations.size());
    if (n == 0 || m == 0) return;
    Eigen::VectorXd error(m);
    Eigen::MatrixXd slope(m, n);
    const auto worst = [&] {
        for (Eigen::Index e = 0; e < m; ++e) error[e] = equations_[group.equations[e]].own->error();
        return error.lpNorm<Eigen::Infinity>();
    };
    for (int round = 0; round < 4; ++round) {
        const double before = worst();
        if (!(before > 1e-11 && before < 1e-2)) return;
        for (Eigen::Index e = 0; e < m; ++e)
            for (Eigen::Index u = 0; u < n; ++u) slope(e, u) = equations_[group.equations[e]].own->grad(unknowns_[group.unknowns[u]]);
        Eigen::CompleteOrthogonalDecomposition<Eigen::MatrixXd> inverse;
        inverse.setThreshold(1e-8);
        inverse.compute(slope);
        const Eigen::VectorXd step = inverse.solve(-error);
        if (!step.allFinite()) return;
        for (Eigen::Index u = 0; u < n; ++u) *unknowns_[group.unknowns[u]] += step[u];
        if (worst() < before) continue;
        for (Eigen::Index u = 0; u < n; ++u) *unknowns_[group.unknowns[u]] -= step[u];
        return;
    }
}

bool SplitSolver::solve_group(const Group &group, std::vector<int> &problem) {
    if (group.equations.empty()) return true;
    if (group.kind == Group::Exact && group.equations.size() == 1 && equations_[group.equations[0]].own->getTypeId() == GCS::Equal) {
        const auto pair = equations_[group.equations[0]].own->params();
        double *target = unknowns_[group.unknowns[0]];
        *target = target == pair[0] ? *pair[1] : *pair[0];
        return true;
    }
    if (group.kind != Group::Repeated && solved_before_) follow(group);
    if (group.kind == Group::Exact && newton(group)) return true;
    GCS::System system;
    for (const int e : group.equations) {
        GCS::Constraint *constraint = equations_[e].make();
        constraint->setTag(equations_[e].tag);
        system.addConstraint(constraint);
    }
    GCS::VEC_pD unknowns;
    for (const int u : group.unknowns) unknowns.push_back(unknowns_[u]);
    system.declareUnknowns(unknowns);
    system.initSolution();
    GCS::VEC_I conflicting, redundant;
    system.getConflicting(conflicting);
    system.getRedundant(redundant);
    problem.insert(problem.end(), conflicting.begin(), conflicting.end());
    problem.insert(problem.end(), redundant.begin(), redundant.end());
    if (group.kind != Group::Repeated && conflicting.size() + redundant.size() > 0) return false; // needs a look at the whole sketch
    if (system.solve() != GCS::SolveStatus::Success) return false;
    system.applySolution();
    if (group.kind != Group::Exact || !newton(group)) polish(group); // removes the last rounding errors
    return true;
}

// Some constraints measure their error as a share of the line lengths, which they only look up here.
void SplitSolver::rescale() {
    for (Equation &e : equations_) e.own->rescale();
}

bool SplitSolver::all_met() {
    rescale();
    return std::all_of(equations_.begin(), equations_.end(), [](const Equation &e) { return std::abs(e.own->error()) < 1e-8; });
}

void SplitSolver::remember() {
    solved_before_ = true;
    for (PointData &p : points_) p.old_x = *p.x, p.old_y = *p.y;
}

// Group by group. If one group fails, or the whole doesn't fit in the end, everything goes back to the start and the sketch is
// solved at once. "stuck" keeps the group that failed, because it says where the problem is.
SplitSolver::Result SplitSolver::solve() {
    if (all_met()) {
        remember();
        return {true, false, {}, {}};
    }
    plan();
    std::vector<double> start;
    for (const double *u : unknowns_) start.push_back(*u);
    Result result;
    result.solved = true;
    for (const Group &group : plan_)
        if (!solve_group(group, result.problem)) {
            result.solved = false;
            for (const int e : group.equations) result.stuck.push_back(equations_[e].tag);
            break;
        }
    if (result.solved && all_met()) {
        remember();
        return result;
    }
    for (std::size_t i = 0; i < start.size(); ++i) *unknowns_[i] = start[i];
    std::vector<int> stuck = std::move(result.stuck);
    result = solve_whole();
    result.whole = true;
    if (!result.solved) {
        result.stuck = std::move(stuck);
        for (std::size_t i = 0; i < start.size(); ++i) *unknowns_[i] = start[i];
    }
    return result;
}

SplitSolver::Result SplitSolver::solve_whole() {
    Group all{Group::Repeated, {}, {}}; // "Repeated" also reports repeated constraints and does not move anything first
    for (int e = 0; e < static_cast<int>(equations_.size()); ++e) all.equations.push_back(e);
    for (int u = 0; u < static_cast<int>(unknowns_.size()); ++u) all.unknowns.push_back(u);
    Result result;
    result.solved = solve_group(all, result.problem) && all_met();
    if (result.solved) remember();
    return result;
}

SplitSolver::Result SplitSolver::change(const std::vector<std::pair<double *, double>> &new_values, int steps, const std::vector<std::pair<double *, double>> &shifts) {
    std::vector<double> start, from;
    for (const double *u : unknowns_) start.push_back(*u);
    for (const auto &[value, target] : new_values) from.push_back(*value);
    Result result;
    for (int step = 1; step <= steps; ++step) {
        for (std::size_t i = 0; i < new_values.size(); ++i)
            *new_values[i].first = step == steps ? new_values[i].second : from[i] + (new_values[i].second - from[i]) * step / steps;
        for (const auto &[value, by] : shifts) {
            *value += by / steps;
            // Groups are placed by where their points were after the last step, so that has to move along.
            if (const auto p = point_index_.find(value); p != point_index_.end()) (points_[p->second].x == value ? points_[p->second].old_x : points_[p->second].old_y) += by / steps;
        }
        result = solve();
        if (result.solved) continue;
        for (std::size_t i = 0; i < new_values.size(); ++i) *new_values[i].first = from[i];
        for (std::size_t i = 0; i < start.size(); ++i) *unknowns_[i] = start[i];
        remember();
        break;
    }
    return result;
}

int SplitSolver::freedom() {
    plan();
    int free = 0;
    for (const Group &g : plan_)
        if (g.kind == Group::Free) free += static_cast<int>(g.unknowns.size()) - static_cast<int>(g.equations.size());
    return free;
}

// Which equations say something that the ones before them don't (Gram-Schmidt, applied twice for accuracy). The unknowns that
// are not settled by the equations are marked in "loose".
std::vector<char> SplitSolver::independent(const std::vector<int> &equations, const std::vector<int> &unknowns, std::vector<char> *loose) const {
    const auto n = static_cast<Eigen::Index>(unknowns.size());
    Eigen::MatrixXd basis(n, std::min(n, static_cast<Eigen::Index>(equations.size())));
    Eigen::Index rank = 0;
    std::vector<char> out;
    Eigen::VectorXd row(n);
    for (const int e : equations) {
        for (Eigen::Index u = 0; u < n; ++u) row[u] = equations_[e].own->grad(unknowns_[unknowns[u]]);
        const double size = row.norm();
        bool is_new = size > 1e-9 && rank < n;
        if (is_new) {
            row /= size;
            for (int twice = 0; twice < 2; ++twice) row -= basis.leftCols(rank) * (basis.leftCols(rank).transpose() * row);
            is_new = row.norm() > 1e-7;
            if (is_new) basis.col(rank++) = row.normalized();
        }
        out.push_back(is_new);
    }
    if (loose) {
        loose->clear();
        for (Eigen::Index u = 0; u < n; ++u) loose->push_back(1 - basis.row(u).head(rank).squaredNorm() > 1e-10);
    }
    return out;
}

SplitSolver::Analysis SplitSolver::analyse() {
    plan();
    rescale();
    Analysis out;
    std::vector<char> says_new(equations_.size(), 1);
    for (std::size_t e = 0; e < equations_.size(); ++e) says_new[e] = !equations_[e].dropped;
    const auto study = [&](std::vector<int> equations, const std::vector<int> &unknowns) {
        std::sort(equations.begin(), equations.end()); // so that the later constraint is the one that repeats
        std::vector<char> loose;
        const std::vector<char> fresh = independent(equations, unknowns, &loose);
        for (std::size_t i = 0; i < equations.size(); ++i) says_new[equations[i]] = fresh[i];
        for (std::size_t u = 0; u < unknowns.size(); ++u)
            if (loose[u]) out.loose.push_back(unknowns_[unknowns[u]]);
        const int rank = static_cast<int>(std::count(fresh.begin(), fresh.end(), 1));
        out.freedom += static_cast<int>(unknowns.size()) - rank;
        return rank;
    };
    // Usually each group settles exactly its own unknowns, and can be looked at alone.
    bool alone = true;
    for (const Group &g : plan_) {
        const int rank = study(g.equations, g.unknowns);
        alone &= g.kind == Group::Free ? rank == static_cast<int>(g.equations.size()) : rank == static_cast<int>(g.unknowns.size());
    }
    if (!alone) { // otherwise look at everything that is linked together
        out = {};
        std::vector<std::vector<int>> used_by(unknowns_.size());
        for (std::size_t e = 0; e < equations_.size(); ++e)
            for (const int u : equations_[e].unknowns) used_by[u].push_back(static_cast<int>(e));
        std::vector<char> taken(unknowns_.size(), 0), used(equations_.size(), 0);
        for (std::size_t start = 0; start < unknowns_.size(); ++start) {
            if (taken[start]) continue;
            std::vector<int> unknowns{static_cast<int>(start)}, equations;
            taken[start] = 1;
            for (std::size_t i = 0; i < unknowns.size(); ++i)
                for (const int e : used_by[unknowns[i]]) {
                    if (used[e]) continue;
                    used[e] = 1;
                    if (!equations_[e].dropped) equations.push_back(e);
                    for (const int u : equations_[e].unknowns)
                        if (!taken[u]) taken[u] = 1, unknowns.push_back(u);
                }
            study(std::move(equations), unknowns);
        }
    }
    // A constraint repeats others only if all of its equations do.
    std::vector<int> tags, useful;
    for (std::size_t e = 0; e < equations_.size(); ++e) (says_new[e] ? useful : tags).push_back(equations_[e].tag);
    for (const int tag : tags)
        if (std::find(useful.begin(), useful.end(), tag) == useful.end() && std::find(out.repeated.begin(), out.repeated.end(), tag) == out.repeated.end()) out.repeated.push_back(tag);
    last_says_new_ = std::move(says_new);
    return out;
}

std::vector<std::vector<int>> SplitSolver::repeated_groups() {
    analyse();
    std::vector<std::size_t> useful;
    for (std::size_t e = 0; e < equations_.size(); ++e)
        if (last_says_new_[e]) useful.push_back(e);
    const auto n = static_cast<Eigen::Index>(unknowns_.size());
    const auto row = [&](std::size_t e) {
        Eigen::VectorXd r(n);
        for (Eigen::Index u = 0; u < n; ++u) r[u] = equations_[e].own->grad(unknowns_[u]);
        return r;
    };
    Eigen::MatrixXd rows(n, static_cast<Eigen::Index>(useful.size()));
    for (std::size_t i = 0; i < useful.size(); ++i) rows.col(static_cast<Eigen::Index>(i)) = row(useful[i]);
    const Eigen::ColPivHouseholderQR<Eigen::MatrixXd> solver(rows);
    std::vector<std::vector<int>> out;
    for (std::size_t e = 0; e < equations_.size(); ++e) {
        if (last_says_new_[e]) continue;
        const Eigen::VectorXd share = useful.empty() ? Eigen::VectorXd() : Eigen::VectorXd(solver.solve(row(e)));
        std::vector<int> &group = out.emplace_back();
        for (std::size_t i = 0; i < useful.size(); ++i)
            if (std::abs(share[static_cast<Eigen::Index>(i)]) * rows.col(static_cast<Eigen::Index>(i)).norm() > 1e-6) group.push_back(equations_[useful[i]].tag);
        group.push_back(equations_[e].tag);
    }
    return out;
}

void SplitSolver::drop_repeated() {
    analyse();
    for (std::size_t e = 0; e < equations_.size(); ++e)
        if (!last_says_new_[e]) equations_[e].dropped = true, planned_ = false;
}

void SplitSolver::start_over() {
    for (Equation &e : equations_)
        if (e.dropped) e.dropped = false, planned_ = false;
    remember();
    solved_before_ = false;
}

std::size_t SplitSolver::groups() {
    plan();
    return plan_.size();
}

std::size_t SplitSolver::largest_group() {
    plan();
    std::size_t most = 0;
    for (const Group &g : plan_) most = std::max(most, g.unknowns.size());
    return most;
}

// Collects what can move together with the point, so that only this part has to be solved while the mouse moves.
bool SplitSolver::start_drag(const GCS::Point &p) {
    plan();
    end_drag();
    const auto x = unknown_index_.find(p.x), y = unknown_index_.find(p.y);
    if (plan_.empty() || plan_.back().kind != Group::Free) return false;
    const Group &free = plan_.back();
    // Everything that can move and is linked to the point through other things that can move.
    std::vector<char> movable(unknowns_.size(), 0), taken(unknowns_.size(), 0), used(equations_.size(), 0);
    for (const int u : free.unknowns) movable[u] = 1;
    std::vector<int> open;
    for (const auto &it : {x, y})
        if (it != unknown_index_.end() && movable[it->second] && !taken[it->second]) taken[it->second] = 1, open.push_back(it->second);
    if (open.empty()) return false;
    std::vector<std::vector<int>> used_by(unknowns_.size());
    for (const int e : free.equations)
        for (const int u : equations_[e].unknowns) used_by[u].push_back(e);
    drag_ = std::make_unique<GCS::System>();
    while (!open.empty()) {
        const int u = open.back();
        open.pop_back();
        drag_unknowns_.push_back(unknowns_[u]);
        for (const int e : used_by[u]) {
            if (used[e]) continue;
            used[e] = 1;
            GCS::Constraint *constraint = equations_[e].make();
            constraint->setTag(equations_[e].tag);
            drag_->addConstraint(constraint);
            for (const int next : equations_[e].unknowns)
                if (movable[next] && !taken[next]) taken[next] = 1, open.push_back(next);
        }
    }
    drag_x_ = fixed(*p.x), drag_y_ = fixed(*p.y);
    drag_point_ = p;
    drag_start_.clear();
    GCS::Point grip = p;
    drag_->addConstraintCoordinateX(grip, drag_x_, GCS::DefaultTemporaryConstraint);
    drag_->addConstraintCoordinateY(grip, drag_y_, GCS::DefaultTemporaryConstraint);
    drag_->declareUnknowns(drag_unknowns_);
    drag_->initSolution();
    return true;
}

// Returns how far the point stays from the pointer. PlaneGCS sometimes stops before the point gets there. Starting again
// from the new position gets it closer, until nothing changes any more.
double SplitSolver::drag_closer(double x, double y) {
    double miss = std::hypot(*drag_point_.x - x, *drag_point_.y - y);
    for (int round = 0; round < 20 && miss > 1e-6; ++round) {
        drag_->initSolution(); // start from the current position
        const auto status = drag_->solve();
        if (status != GCS::SolveStatus::Success && status != GCS::SolveStatus::Converged) break;
        drag_->applySolution();
        const double now = std::hypot(*drag_point_.x - x, *drag_point_.y - y);
        if (now > 0.999 * miss) break;
        miss = now;
    }
    return miss;
}

bool SplitSolver::drag_to(double x, double y) {
    if (!drag_) return false;
    const auto values = [&] {
        std::vector<double> out;
        for (const double *u : drag_unknowns_) out.push_back(*u);
        return out;
    };
    const auto restore = [&](const std::vector<double> &from) {
        for (std::size_t i = 0; i < from.size(); ++i) *drag_unknowns_[i] = from[i];
    };
    if (drag_start_.empty()) drag_start_ = drag_reached_ = values();
    *drag_x_ = x, *drag_y_ = y;
    double miss = drag_closer(x, y);
    // If that did not reach the pointer, it is out of reach, or everything is stuck because an earlier pointer position out
    // of reach pulled it straight. Bent positions from earlier in the drag help in the second case.
    for (const std::vector<double> *other : {&drag_reached_, &drag_start_}) {
        if (miss <= 1e-6) break;
        const std::vector<double> best = values();
        restore(*other);
        if (const double now = drag_closer(x, y); now < miss - 1e-6) miss = now;
        else restore(best);
    }
    if (std::hypot(*drag_point_.x - x, *drag_point_.y - y) <= 1e-6) drag_reached_ = values();
    remember();
    return true;
}

} // namespace cad::sketch
