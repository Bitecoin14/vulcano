// SPDX-License-Identifier: LGPL-2.1-or-later
//
// Four steps: cut every shape where it meets another one; at each corner, sort the pieces that leave it by direction; walk along the
// pieces, always taking the sharpest turn to the left, which goes round exactly one area; and put areas with nothing but air between
// them and the next line around them into that one as holes.
//
// Every piece is walked twice, once in each direction, with an area on either side. If both sides belong to the same walk, the piece
// separates nothing, such as a line with an open end. It is left out.
#include "areas.hpp"

#include "error.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <set>
#include <unordered_map>

namespace cad::sketch {
namespace {

// Gives points that are in the same place the same number.
class Corners {
public:
    std::size_t number(Point2 p) {
        const std::int64_t column = cell(p.x), row = cell(p.y);
        for (std::int64_t x = column - 1; x <= column + 1; ++x)
            for (std::int64_t y = row - 1; y <= row + 1; ++y)
                if (const auto it = cells_.find(key(x, y)); it != cells_.end())
                    for (const std::size_t i : it->second)
                        if (distance(points[i], p) < kSame) return i;
        cells_[key(column, row)].push_back(points.size());
        points.push_back(p);
        return points.size() - 1;
    }
    std::vector<Point2> points;

private:
    static std::int64_t cell(double v) { return static_cast<std::int64_t>(std::floor(v / kSame)); }
    static std::uint64_t key(std::int64_t x, std::int64_t y) { return static_cast<std::uint64_t>(x) * 0x9E3779B97F4A7C15u ^ static_cast<std::uint64_t>(y); }
    std::unordered_map<std::uint64_t, std::vector<std::size_t>> cells_;
};

struct Piece {
    Edge edge;
    std::size_t from, to;
};

// Two shapes cross in "at", or touch there.
struct Cut {
    double along;
    std::size_t corner;
};

class Map {
public:
    explicit Map(const std::vector<Edge> &edges) : edges_(edges), cuts_(edges.size()) {
        find_cuts();
        for (std::size_t i = 0; i < edges_.size(); ++i) make_pieces(i);
        // Pieces that separate nothing go. What is left has an area on each side.
        walk();
        std::vector<Piece> useful;
        for (std::size_t i = 0; i < pieces_.size(); ++i)
            if (walk_of_[2 * i] != walk_of_[2 * i + 1]) useful.push_back(pieces_[i]);
        if (useful.size() < pieces_.size()) pieces_ = std::move(useful), walk();
    }

    std::vector<Patch> areas(Counted &counted) const {
        struct Outside { // of a group of lines that hang together
            Loop loop;
            double area;
            bool pinched;
            std::size_t group;
        };
        std::vector<Patch> out;
        std::vector<std::size_t> group_of; // by area
        std::vector<Outside> outsides;
        // Of all walks in a group, one goes round its outside. It runs clockwise, so its area is the only negative one.
        std::vector<double> sizes;
        std::unordered_map<std::size_t, std::size_t> outer;
        for (std::size_t w = 0; w < walks_.size(); ++w) {
            Loop loop;
            for (const std::size_t h : walks_[w]) loop.push_back(step(h));
            sizes.push_back(measure(loop).area);
            const auto [it, first] = outer.emplace(group_[start(walks_[w][0])], w);
            if (!first && sizes[w] < sizes[it->second]) it->second = w;
        }
        for (std::size_t w = 0; w < walks_.size(); ++w) {
            Loop loop;
            std::set<std::size_t> seen;
            bool pinched = false;
            for (const std::size_t h : walks_[w]) loop.push_back(step(h)), pinched |= !seen.insert(start(h)).second;
            const std::size_t group = group_[start(walks_[w][0])];
            if (outer.at(group) == w) outsides.push_back({std::move(loop), sizes[w], pinched, group});
            else out.push_back({{std::move(loop), {}}, {}, sizes[w], pinched}), group_of.push_back(group);
        }
        for (std::size_t i = 0; i < alone_.size(); ++i) {
            const std::size_t group = corners_.points.size() + i;
            Loop loop{alone_[i]};
            loop[0].left_turn = true;
            out.push_back({{loop, {}}, {}, measure(loop).area, false}), group_of.push_back(group);
            turn_around(loop);
            outsides.push_back({loop, -out.back().area, false, group});
        }
        std::set<std::size_t> corners;
        for (const Piece &p : pieces_) corners.insert(p.from), corners.insert(p.to);
        counted = {corners.size() + alone_.size(), pieces_.size() + alone_.size(), outsides.size()};

        // Each group lies in the smallest area of another group around it, or in none.
        std::vector<Box> boxes;
        std::vector<double> whole;
        for (const Patch &p : out) boxes.push_back(box_of(p.region.outer)), whole.push_back(p.area);
        for (const Outside &o : outsides) {
            const Point2 p = o.loop[0].kind == Kind::Circle ? middle(o.loop[0]) : o.loop[0].from;
            std::size_t best = out.size();
            for (std::size_t k = 0; k < out.size(); ++k) {
                if (group_of[k] == o.group || (best < out.size() && whole[k] >= whole[best])) continue;
                if (p.x < boxes[k].x0 || p.x > boxes[k].x1 || p.y < boxes[k].y0 || p.y > boxes[k].y1) continue;
                if (contains(out[k].region.outer, p)) best = k;
            }
            if (best == out.size()) continue;
            out[best].area += o.area;
            out[best].pinched |= o.pinched;
            out[best].region.holes.push_back(o.loop);
        }
        for (Patch &p : out) {
            std::set<std::string> names;
            for (const Edge &e : p.region.outer) names.insert(e.name);
            for (const Loop &hole : p.region.holes)
                for (const Edge &e : hole) names.insert(e.name);
            p.between.assign(names.begin(), names.end());
        }
        return out;
    }

private:
    static Box box_of(const Loop &loop) {
        Box out = sketch::box_of(loop[0]);
        for (const Edge &e : loop) {
            const Box b = sketch::box_of(e);
            out = {std::min(out.x0, b.x0), std::min(out.y0, b.y0), std::max(out.x1, b.x1), std::max(out.y1, b.y1)};
        }
        return out;
    }

    void find_cuts() {
        std::vector<Box> boxes;
        for (const Edge &e : edges_) boxes.push_back(sketch::box_of(e));
        for (std::size_t i = 0; i < edges_.size(); ++i)
            if (edges_[i].kind != Kind::Circle) add(i, 0, edges_[i].from), add(i, length(edges_[i]), edges_[i].to);
        std::vector<std::size_t> order(edges_.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return boxes[a].x0 < boxes[b].x0; });
        for (std::size_t i = 0; i < order.size(); ++i)
            for (std::size_t k = i + 1; k < order.size() && boxes[order[k]].x0 <= boxes[order[i]].x1 + kSame; ++k)
                if (!apart(boxes[order[i]], boxes[order[k]])) cut(std::min(order[i], order[k]), std::max(order[i], order[k]));
    }

    void add(std::size_t edge, double along, Point2 p) { cuts_[edge].push_back({along, corners_.number(p)}); }

    void cut(std::size_t a, std::size_t b) {
        const Edge &ea = edges_[a], &eb = edges_[b];
        // Ends that lie on the other shape. They count as they are, because the calculated crossing is less exact.
        std::vector<Point2> ends;
        const auto ends_on = [&](const Edge &from, const Edge &other, std::size_t number) {
            if (from.kind == Kind::Circle) return;
            for (const Point2 p : {from.from, from.to})
                if (distance(other, p) < kSame) ends.push_back(p), add(number, along(other, p), p);
        };
        ends_on(ea, eb, b), ends_on(eb, ea, a);
        bool overlap = false;
        std::vector<Point2> points = meet(ea, eb, overlap);
        if (overlap) throw Error(ea.name + " and " + eb.name + " lie on top of each other near " + place(points[0]) + ". Delete one of them.");
        if (points.size() == 2 && distance(points[0], points[1]) < kNearEnd) // they only touch
            points = {{(points[0].x + points[1].x) / 2, (points[0].y + points[1].y) / 2}};
        for (const Point2 p : points)
            if (std::none_of(ends.begin(), ends.end(), [&](Point2 q) { return distance(p, q) < kNearEnd; })) add(a, along(ea, p), p), add(b, along(eb, p), p);
    }

    void make_pieces(std::size_t number) {
        const Edge &e = edges_[number];
        std::vector<Cut> cuts = cuts_[number];
        std::stable_sort(cuts.begin(), cuts.end(), [](const Cut &a, const Cut &b) { return a.along < b.along; });
        cuts.erase(std::unique(cuts.begin(), cuts.end(), [](const Cut &a, const Cut &b) { return a.corner == b.corner; }), cuts.end());
        if (e.kind == Kind::Circle) {
            if (cuts.size() > 1 && cuts.front().corner == cuts.back().corner) cuts.pop_back(); // on both sides of angle 0
            if (cuts.empty()) {
                alone_.push_back(e);
                return;
            }
            if (cuts.size() == 1) { // an arc can't end where it starts, so the circle is cut again on the other side
                const Point2 p = corners_.points[cuts[0].corner];
                cuts.push_back({0, corners_.number({2 * e.centre.x - p.x, 2 * e.centre.y - p.y})});
            }
            cuts.push_back(cuts[0]);
        }
        for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
            Edge piece = e;
            if (e.kind == Kind::Circle) piece.kind = Kind::Arc;
            piece.from = corners_.points[cuts[i].corner], piece.to = corners_.points[cuts[i + 1].corner];
            pieces_.push_back({piece, cuts[i].corner, cuts[i + 1].corner});
        }
    }

    // Steps: number 2 i is piece i in its own direction, 2 i + 1 against it.
    std::size_t start(std::size_t h) const { return h % 2 ? pieces_[h / 2].to : pieces_[h / 2].from; }
    Edge step(std::size_t h) const {
        Edge e = pieces_[h / 2].edge;
        if (h % 2) std::swap(e.from, e.to), e.left_turn = !e.left_turn;
        return e;
    }
    // The direction in which a step has gone after "far" mm, measured straight. Lines that touch smoothly have the same direction at the
    // corner itself, but not a little further on. No two pieces cross before the nearest end of one of them.
    double direction(std::size_t h, double far) const {
        const Edge e = step(h);
        if (e.kind == Kind::Line) return std::atan2(e.to.y - e.from.y, e.to.x - e.from.x);
        const double out = std::atan2(e.from.y - e.centre.y, e.from.x - e.centre.x), turn = std::numbers::pi / 2 + std::asin(std::min(1.0, far / (2 * e.radius)));
        return std::remainder(e.left_turn ? out + turn : out - turn, 2 * std::numbers::pi);
    }

    void walk() {
        const std::size_t steps = 2 * pieces_.size();
        std::vector<std::vector<std::size_t>> leaving(corners_.points.size());
        for (std::size_t h = 0; h < steps; ++h) leaving[start(h)].push_back(h);
        std::vector<std::size_t> next(steps);
        std::vector<std::pair<double, std::size_t>> sorted;
        for (const std::vector<std::size_t> &list : leaving) {
            double nearest = 1e300;
            for (const std::size_t h : list) nearest = std::min(nearest, distance(pieces_[h / 2].edge.from, pieces_[h / 2].edge.to));
            sorted.clear();
            for (const std::size_t h : list) sorted.emplace_back(direction(h, nearest / 2), h);
            std::sort(sorted.begin(), sorted.end());
            // Whoever arrives along a piece leaves along the one before it, counter-clockwise. That is the sharpest turn to the left.
            for (std::size_t i = 0; i < sorted.size(); ++i) next[sorted[i].second ^ 1] = sorted[(i + sorted.size() - 1) % sorted.size()].second;
        }
        walk_of_.assign(steps, steps);
        walks_.clear();
        for (std::size_t first = 0; first < steps; ++first) {
            if (walk_of_[first] != steps) continue;
            std::vector<std::size_t> list;
            for (std::size_t h = first; walk_of_[h] == steps; h = next[h]) walk_of_[h] = walks_.size(), list.push_back(h);
            walks_.push_back(std::move(list));
        }
        // Corners that are linked by pieces belong to one group, called by its first corner.
        group_.resize(corners_.points.size());
        for (std::size_t i = 0; i < group_.size(); ++i) group_[i] = i;
        const auto root = [&](std::size_t i) {
            while (group_[i] != i) i = group_[i] = group_[group_[i]];
            return i;
        };
        for (const Piece &p : pieces_) {
            const std::size_t a = root(p.from), b = root(p.to);
            group_[std::max(a, b)] = std::min(a, b);
        }
        for (std::size_t i = 0; i < group_.size(); ++i) group_[i] = root(i);
    }

    const std::vector<Edge> &edges_;
    std::vector<std::vector<Cut>> cuts_; // by shape
    Corners corners_;
    std::vector<Piece> pieces_;
    std::vector<Edge> alone_;            // circles that touch nothing
    std::vector<std::vector<std::size_t>> walks_;
    std::vector<std::size_t> walk_of_;   // by step
    std::vector<std::size_t> group_;     // by corner
};

} // namespace

std::vector<Patch> find_areas(const std::vector<Shape> &shapes, Counted &counted) {
    const std::vector<Edge> edges = edges_of(shapes);
    return Map(edges).areas(counted);
}

std::vector<Patch> find_areas(const std::vector<Shape> &shapes) {
    Counted unused;
    return find_areas(shapes, unused);
}

} // namespace cad::sketch
