// SPDX-License-Identifier: LGPL-2.1-or-later
// S8: does FreeCAD's assembly solver work outside FreeCAD?
// Solves known mechanisms and compares them with formulas worked out by hand, solves and drags 100 parts, and checks what
// happens when an assembly is difficult or has no solution. Lengths are in mm, angles in radians.
#include <ASMTAssembly.h>
#include <ASMTCylindricalJoint.h>
#include <ASMTFixedJoint.h>
#include <ASMTGearJoint.h>
#include <ASMTMarker.h>
#include <ASMTPart.h>
#include <ASMTPointInLineJoint.h>
#include <ASMTPrincipalMassMarker.h>
#include <ASMTRackPinionJoint.h>
#include <ASMTRevoluteJoint.h>
#include <ASMTRotationalMotion.h>
#include <ASMTScrewJoint.h>
#include <ASMTSphericalJoint.h>
#include <ASMTTranslationalJoint.h>
#include <ASMTTranslationalMotion.h>
#include <ASMTUniversalJoint.h>
#include <CREATE.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <iostream>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kTolerance = 1e-5; // mm, and the same number for the entries of a rotation matrix

using Vec = std::array<double, 3>;
using Mat = std::array<Vec, 3>; // rows

constexpr Mat kUpright{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};

Mat times(const Mat &a, const Mat &b) {
    Mat r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) r[i][j] += a[i][k] * b[k][j];
    return r;
}
Vec rotated(const Mat &m, const Vec &v) {
    Vec r{};
    for (int i = 0; i < 3; ++i) r[i] = m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2];
    return r;
}
Vec plus(const Vec &a, const Vec &b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Mat rot_x(double a) { return {{{1, 0, 0}, {0, std::cos(a), -std::sin(a)}, {0, std::sin(a), std::cos(a)}}}; }
Mat rot_y(double a) { return {{{std::cos(a), 0, std::sin(a)}, {0, 1, 0}, {-std::sin(a), 0, std::cos(a)}}}; }
Mat rot_z(double a) { return {{{std::cos(a), -std::sin(a), 0}, {std::sin(a), std::cos(a), 0}, {0, 0, 1}}}; }
const Mat kZAlongX = rot_y(kPi / 2); // a marker whose z axis points along x, used for sliding joints

int failures = 0;

void check(bool ok, const std::string &what, double error = -1) {
    if (error >= 0) std::printf("  %s %-58s error %.1e\n", ok ? "ok  " : "FAIL", what.c_str(), error);
    else std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}

double now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

// The solver writes progress to std::cout. This keeps it out of the results.
struct Quiet {
    std::ostringstream sink;
    std::streambuf *old = std::cout.rdbuf(sink.rdbuf());
    ~Quiet() { std::cout.rdbuf(old); }
};

using PartPtr = std::shared_ptr<MbD::ASMTPart>;

Vec minus(const Vec &a, const Vec &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Mat transposed(const Mat &m) { return {{{m[0][0], m[1][0], m[2][0]}, {m[0][1], m[1][1], m[2][1]}, {m[0][2], m[1][2], m[2][2]}}}; }

struct Frame { // a position and an orientation
    Vec p{};
    Mat m = kUpright;
};
Frame operator*(const Frame &a, const Frame &b) { return {plus(a.p, rotated(a.m, b.p)), times(a.m, b.m)}; }
Frame inverse(const Frame &f) {
    const Mat back = transposed(f.m);
    return {rotated(back, minus({0, 0, 0}, f.p)), back};
}

double distance(const Vec &a, const Vec &b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }
double difference(const Mat &a, const Mat &b) {
    double worst = 0;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) worst = std::max(worst, std::abs(a[i][j] - b[i][j]));
    return worst;
}
Vec position(const PartPtr &p) {
    Vec v{};
    p->getPosition3D(v[0], v[1], v[2]);
    return v;
}
Mat rotation(const PartPtr &p) {
    Mat m{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) m[i][j] = p->rotationMatrix->at(i)->at(j);
    return m;
}
Frame placement(const PartPtr &p) { return p ? Frame{position(p), rotation(p)} : Frame{}; } // no part means the ground
double error(const PartPtr &p, const Vec &at, const Mat &turned) {
    return std::max(distance(position(p), at), difference(rotation(p), turned));
}
Vec on_part(const PartPtr &p, const Vec &local) { return plus(position(p), rotated(rotation(p), local)); }

template <class Item> void place(Item &item, const Vec &p, const Mat &m) {
    item.setPosition3D(p[0], p[1], p[2]);
    item.setRotationMatrix(m[0][0], m[0][1], m[0][2], m[1][0], m[1][1], m[1][2], m[2][0], m[2][1], m[2][2]);
}

enum class Kind { Fixed, Revolute, Slider, Cylindrical, Ball, PointOnLine, Universal, Coupling };
template <class Joint> constexpr Kind kKind = Kind::Coupling; // gears, screws and racks, which only link two motions
template <> constexpr Kind kKind<MbD::ASMTFixedJoint> = Kind::Fixed;
template <> constexpr Kind kKind<MbD::ASMTRevoluteJoint> = Kind::Revolute;
template <> constexpr Kind kKind<MbD::ASMTTranslationalJoint> = Kind::Slider;
template <> constexpr Kind kKind<MbD::ASMTCylindricalJoint> = Kind::Cylindrical;
template <> constexpr Kind kKind<MbD::ASMTSphericalJoint> = Kind::Ball;
template <> constexpr Kind kKind<MbD::ASMTPointInLineJoint> = Kind::PointOnLine;
template <> constexpr Kind kKind<MbD::ASMTUniversalJoint> = Kind::Universal;

struct Marker { // a named coordinate system on a part, or on the ground when there is no part
    PartPtr part;
    Frame local;
    std::string name;
};

// Our own record of a joint, used to check the solver's answer without relying on the solver.
struct JointRecord {
    Kind kind;
    Marker i, j;
    std::string name;
    std::optional<double> angle, travel; // set when the joint is driven

    Frame relative() const { return inverse(placement(i.part) * i.local) * (placement(j.part) * j.local); }

    // How far the joint is from being satisfied: mm, or sine of an angle.
    double open() const {
        const Frame r = relative();
        const double all = distance(r.p, {0, 0, 0}), sideways = std::hypot(r.p[0], r.p[1]), turned = difference(r.m, kUpright);
        const double tilt = r.m[2][2] > 0 ? std::hypot(r.m[0][2], r.m[1][2]) : 2; // 2: the axes point in opposite directions
        double worst = 0;
        switch (kind) {
        case Kind::Fixed: worst = std::max(all, turned); break;
        case Kind::Revolute: worst = std::max(all, tilt); break;
        case Kind::Slider: worst = std::max(sideways, turned); break;
        case Kind::Cylindrical: worst = std::max(sideways, tilt); break;
        case Kind::Ball: worst = all; break;
        case Kind::PointOnLine: worst = sideways; break;
        case Kind::Universal: worst = std::max(all, std::abs(r.m[2][2])); break;
        case Kind::Coupling: break; // not checked here yet; the tests compare couplings with formulas
        }
        if (angle) worst = std::max(worst, std::abs(std::remainder(std::atan2(r.m[1][0], r.m[0][0]) - *angle, 2 * kPi)));
        if (travel) worst = std::max(worst, std::abs(r.p[2] - *travel));
        return worst;
    }

    // The relative placement nearest to the present one that satisfies this joint on its own.
    Frame closed() const {
        const Frame r = relative();
        const Mat spin = rot_z(angle ? *angle : r.m[2][2] > 0 ? std::atan2(r.m[1][0], r.m[0][0]) : 0);
        const Vec along{0, 0, travel ? *travel : r.p[2]};
        switch (kind) {
        case Kind::Fixed: return {};
        case Kind::Revolute: return {{}, spin};
        case Kind::Slider: return {along, kUpright};
        case Kind::Cylindrical: return {along, spin};
        case Kind::Ball:
        case Kind::Universal: return {{}, r.m};
        case Kind::PointOnLine: return {along, r.m};
        case Kind::Coupling: break;
        }
        return r;
    }
};

struct Assembly {
    std::shared_ptr<MbD::ASMTAssembly> asmt = MbD::ASMTAssembly::With();
    std::vector<PartPtr> parts;
    std::deque<JointRecord> joints; // a deque, so that references to joints stay valid
    int names = 0;

    Assembly() {
        asmt->setName("A");
        const auto mass = MbD::ASMTPrincipalMassMarker::With();
        mass->setMass(0);
        mass->setDensity(0);
        mass->setMomentOfInertias(0, 0, 0);
        asmt->setPrincipalMassMarker(mass);
    }
    PartPtr part(const Vec &p, const Mat &m = kUpright) {
        const auto part = MbD::ASMTPart::With();
        part->setName("P" + std::to_string(parts.size()));
        const auto mass = MbD::ASMTPrincipalMassMarker::With();
        mass->setMass(1);
        mass->setDensity(1);
        mass->setMomentOfInertias(1, 1, 1);
        part->setPrincipalMassMarker(mass);
        place(*part, p, m);
        asmt->addPart(part);
        parts.push_back(part); // the solver sorts its own list by name
        return part;
    }
    Marker marker(const PartPtr &part, const Vec &p, const Mat &m = kUpright) {
        const auto marker = MbD::ASMTMarker::With();
        const std::string name = "M" + std::to_string(names++);
        marker->setName(name);
        place(*marker, p, m);
        if (part) part->addMarker(marker);
        else asmt->addMarker(marker);
        return {part, {p, m}, part ? "/A/" + part->name + "/" + name : "/A/" + name};
    }
    template <class Joint> std::shared_ptr<Joint> raw_joint(const Marker &i, const Marker &j) {
        const auto joint = std::make_shared<Joint>();
        joint->initialize();
        joint->setName("J" + std::to_string(names++));
        joint->setMarkerI(i.name);
        joint->setMarkerJ(j.name);
        asmt->addJoint(joint);
        joints.push_back({kKind<Joint>, i, j, joint->name, {}, {}});
        return joint;
    }
    template <class Joint> JointRecord &joint(const Marker &i, const Marker &j) {
        raw_joint<Joint>(i, j);
        return joints.back();
    }
    // Every motion gets markers of its own. Two motions on the same marker overwrite each other inside the solver.
    template <class Motion> std::shared_ptr<Motion> motion(const JointRecord &joint) {
        const auto motion = std::make_shared<Motion>();
        motion->initialize();
        motion->setName("T" + std::to_string(names++));
        motion->setMarkerI(marker(joint.i.part, joint.i.local.p, joint.i.local.m).name);
        motion->setMarkerJ(marker(joint.j.part, joint.j.local.p, joint.j.local.m).name);
        return motion;
    }
    void turn(JointRecord &joint, double angle) {
        const auto m = motion<MbD::ASMTRotationalMotion>(joint);
        m->setRotationZ(text(angle));
        asmt->addMotion(m);
        joint.angle = angle;
    }
    void slide(JointRecord &joint, double travel) {
        const auto m = motion<MbD::ASMTTranslationalMotion>(joint);
        m->setTranslationZ(text(travel));
        asmt->addMotion(m);
        joint.travel = travel;
    }
    static std::string text(double v) {
        char s[40];
        std::snprintf(s, sizeof s, "%.15f", v);
        return s;
    }

    const JointRecord *worst_joint() const {
        const JointRecord *worst = nullptr;
        for (const JointRecord &j : joints)
            if (!worst || j.open() > worst->open()) worst = &j;
        return worst;
    }

    // Starts from the ground and moves each part to where its first joint wants it.
    void line_up() {
        std::set<PartPtr> placed{nullptr};
        for (bool again = true; again;) {
            again = false;
            for (const JointRecord &joint : joints) {
                if (joint.kind == Kind::Coupling || placed.count(joint.i.part) == placed.count(joint.j.part)) continue;
                const bool move_j = placed.count(joint.i.part) != 0;
                const Marker &still = move_j ? joint.i : joint.j, &moving = move_j ? joint.j : joint.i;
                const Frame wanted = move_j ? joint.closed() : inverse(joint.closed());
                const Frame at = placement(still.part) * still.local * wanted * inverse(moving.local);
                place(*moving.part, at.p, at.m);
                placed.insert(moving.part);
                again = true;
            }
        }
    }

    int attempts = 0;
    // Finds the positions. Returns nothing on success, or what is wrong. The solver's own word is never enough:
    // it can return normally with joints that are still open.
    std::string solve() {
        std::vector<Frame> before;
        for (const PartPtr &p : parts) before.push_back(placement(p));
        std::string problem;
        for (attempts = 1; attempts <= 2; ++attempts) {
            if (attempts == 2) {
                restore(before);
                line_up();
            }
            problem.clear();
            try {
                const Quiet quiet;
                asmt->runPreDrag();
            } catch (const std::exception &e) {
                problem = std::string("solver error: ") + e.what();
            }
            const JointRecord *worst = worst_joint();
            if (problem.empty() && (!worst || worst->open() < kTolerance)) return {};
            if (problem.empty()) problem = "joint " + worst->name + " stays open by " + std::to_string(worst->open());
        }
        restore(before);
        return problem;
    }
    void restore(const std::vector<Frame> &placements) {
        for (std::size_t i = 0; i < parts.size(); ++i) place(*parts[i], placements[i].p, placements[i].m);
    }

    // Dragging. The solver changes heavy parts least, and looks at the position of each part's mass point. So the held part
    // gets all the mass, at the point where the user took hold of it. Mass plays no other role in finding positions.
    std::shared_ptr<std::vector<PartPtr>> held;
    Vec grip{};
    std::string grab(const PartPtr &part, const Vec &local) {
        held = std::make_shared<std::vector<PartPtr>>(1, part);
        grip = local;
        for (const PartPtr &p : parts) {
            p->principalMassMarker->setMass(p == part ? 1 : 0);
            p->principalMassMarker->setMomentOfInertias(0, 0, 0);
        }
        part->principalMassMarker->setPosition3D(local[0], local[1], local[2]);
        return solve();
    }
    void drag_to(const Vec &target) {
        const PartPtr &part = held->front();
        const Mat turned = rotation(part);
        place(*part, minus(target, rotated(turned, grip)), turned);
        const Quiet quiet;
        asmt->runDragStep(held);
    }
};

void report(Assembly &a, const std::string &name, const std::function<double()> &measure) {
    const std::string problem = a.solve();
    if (!problem.empty()) return check(false, name + ": " + problem);
    const double e = measure();
    check(e < kTolerance, name + (a.attempts > 1 ? " (second attempt)" : ""), e);
}

void mechanisms() {
    std::puts("Known mechanisms");
    {
        Assembly a;
        const auto p = a.part({5, -3, 2}, times(rot_z(0.6), rot_x(0.2)));
        a.joint<MbD::ASMTFixedJoint>(a.marker({}, {10, 20, 30}, rot_z(kPi / 2)), a.marker(p, {1, 0, 0}));
        report(a, "fixed joint", [&] { return error(p, {10, 19, 30}, rot_z(kPi / 2)); });
    }
    {
        Assembly a;
        const auto p = a.part({1, 2, 0}, rot_z(0.4));
        a.turn(a.joint<MbD::ASMTRevoluteJoint>(a.marker({}, {0, 0, 0}), a.marker(p, {0, 0, 0})), 0.7);
        report(a, "hinge turned by 0.7 rad", [&] { return error(p, {0, 0, 0}, rot_z(0.7)); });
    }
    {
        Assembly a;
        const auto p = a.part({20, 2, 1});
        a.slide(a.joint<MbD::ASMTTranslationalJoint>(a.marker({}, {0, 0, 0}, kZAlongX), a.marker(p, {0, 0, 0}, kZAlongX)), 35);
        report(a, "slider moved by 35 mm", [&] { return error(p, {35, 0, 0}, kUpright); });
    }
    {
        Assembly a;
        const auto p = a.part({1, 1, 8}, rot_z(0.3));
        JointRecord &j = a.joint<MbD::ASMTCylindricalJoint>(a.marker({}, {0, 0, 0}), a.marker(p, {0, 0, 0}));
        a.turn(j, 0.9);
        a.slide(j, 12);
        report(a, "cylindrical joint, turned and moved", [&] { return error(p, {0, 0, 12}, rot_z(0.9)); });
    }
    { // A 100 mm rod with one end on a ball joint and the other on a vertical line 60 mm away: the end is at height 80.
        Assembly a;
        const auto rod = a.part({2, 1, 1}, rot_y(-0.8));
        a.joint<MbD::ASMTSphericalJoint>(a.marker({}, {0, 0, 0}), a.marker(rod, {0, 0, 0}));
        a.joint<MbD::ASMTPointInLineJoint>(a.marker({}, {60, 0, 0}), a.marker(rod, {100, 0, 0}));
        report(a, "ball joint and point on a line (free to spin)", [&] { return distance(on_part(rod, {100, 0, 0}), {60, 0, 80}); });
    }
    { // Slider at r cos t + sqrt(l^2 - r^2 sin^2 t)
        const double r = 30, l = 100, t = 50 * kPi / 180;
        const double x = r * std::cos(t) + std::sqrt(l * l - r * r * std::sin(t) * std::sin(t));
        Assembly a;
        const auto crank = a.part({0, 0, 0}, rot_z(0.6)), rod = a.part({22, 20, 0}, rot_z(-0.2)), piston = a.part({115, 1, 0});
        a.turn(a.joint<MbD::ASMTRevoluteJoint>(a.marker({}, {0, 0, 0}), a.marker(crank, {0, 0, 0})), t);
        a.joint<MbD::ASMTRevoluteJoint>(a.marker(crank, {r, 0, 0}), a.marker(rod, {0, 0, 0}));
        a.joint<MbD::ASMTRevoluteJoint>(a.marker(rod, {l, 0, 0}), a.marker(piston, {0, 0, 0}));
        a.joint<MbD::ASMTTranslationalJoint>(a.marker({}, {0, 0, 0}, kZAlongX), a.marker(piston, {0, 0, 0}, kZAlongX));
        report(a, "crank and slider at 50 degrees", [&] { return error(piston, {x, 0, 0}, kUpright); });
    }
    { // Four-bar linkage: the joint between coupler and rocker is where two circles meet.
        const double ground = 100, crank_l = 40, coupler_l = 110, rocker_l = 80, t = kPi / 3;
        const double bx = crank_l * std::cos(t), by = crank_l * std::sin(t);
        const double dx = ground - bx, dy = -by, d = std::hypot(dx, dy);
        const double along = (coupler_l * coupler_l - rocker_l * rocker_l + d * d) / (2 * d);
        const double across = std::sqrt(coupler_l * coupler_l - along * along);
        const double cx = bx + (along * dx - across * dy) / d, cy = by + (along * dy + across * dx) / d;
        Assembly a;
        const auto crank = a.part({0, 0, 0}, rot_z(0.9)), coupler = a.part({22, 33, 0}, rot_z(0.4));
        const auto rocker = a.part({ground, 0, 0}, rot_z(1.5));
        a.turn(a.joint<MbD::ASMTRevoluteJoint>(a.marker({}, {0, 0, 0}), a.marker(crank, {0, 0, 0})), t);
        a.joint<MbD::ASMTRevoluteJoint>(a.marker(crank, {crank_l, 0, 0}), a.marker(coupler, {0, 0, 0}));
        a.joint<MbD::ASMTRevoluteJoint>(a.marker(coupler, {coupler_l, 0, 0}), a.marker(rocker, {rocker_l, 0, 0}));
        a.joint<MbD::ASMTRevoluteJoint>(a.marker({}, {ground, 0, 0}), a.marker(rocker, {0, 0, 0}));
        report(a, "four-bar linkage at 60 degrees", [&] {
            return std::max(distance(on_part(coupler, {coupler_l, 0, 0}), {cx, cy, 0}), distance(on_part(rocker, {rocker_l, 0, 0}), {cx, cy, 0}));
        });
    }
    { // Table on three equal parallel links: one more link than needed, as is common in real assemblies.
        const double l = 50, t = 1.1;
        Assembly a;
        const auto table = a.part({20, 46, 0}, rot_z(0.05));
        for (int i = 0; i < 3; ++i) {
            const auto link = a.part({i * 40.0, 0, 0}, rot_z(1.2));
            JointRecord &foot = a.joint<MbD::ASMTRevoluteJoint>(a.marker({}, {i * 40.0, 0, 0}), a.marker(link, {0, 0, 0}));
            if (i == 0) a.turn(foot, t);
            a.joint<MbD::ASMTRevoluteJoint>(a.marker(link, {l, 0, 0}), a.marker(table, {i * 40.0, 0, 0}));
        }
        report(a, "table on three links (one is redundant)", [&] { return error(table, {l * std::cos(t), l * std::sin(t), 0}, kUpright); });
    }
    { // Universal joint between shafts 30 degrees apart. The two fork axes stay perpendicular, which gives
      // tan(out) = tan(in) * cos(30) with the fork axes used here.
        const double bend = kPi / 6, in = 40 * kPi / 180;
        const Mat bent = rot_x(bend); // the second shaft's bearing; its axis is z of this frame
        // The fork axes are the z axes of the joint's markers: x on the first shaft, y on the second.
        const Mat fork1 = rot_y(kPi / 2), fork2 = rot_x(-kPi / 2);
        const double out = std::atan2(std::sin(in) * std::cos(bend), std::cos(in));
        Assembly a;
        const auto s1 = a.part({0, 0, 0}, rot_z(0.5)), s2 = a.part({0, 0, 0}, times(bent, rot_z(0.5)));
        a.turn(a.joint<MbD::ASMTRevoluteJoint>(a.marker({}, {0, 0, 0}), a.marker(s1, {0, 0, 0})), in);
        a.joint<MbD::ASMTCylindricalJoint>(a.marker({}, {0, 0, 0}, bent), a.marker(s2, {0, 0, 0}));
        a.joint<MbD::ASMTUniversalJoint>(a.marker(s1, {0, 0, 0}, fork1), a.marker(s2, {0, 0, 0}, fork2));
        report(a, "universal joint, shafts 30 degrees apart", [&] { return error(s2, {0, 0, 0}, times(bent, rot_z(out))); });
    }
    { // Gears with radii 20 and 60 turn in opposite directions, three to one.
        Assembly a;
        const auto g1 = a.part({0, 0, 0}), g2 = a.part({80, 0, 0});
        a.turn(a.joint<MbD::ASMTRevoluteJoint>(a.marker({}, {0, 0, 0}), a.marker(g1, {0, 0, 0})), 1.2);
        a.joint<MbD::ASMTRevoluteJoint>(a.marker({}, {80, 0, 0}), a.marker(g2, {0, 0, 0}));
        const auto gear = a.raw_joint<MbD::ASMTGearJoint>(a.marker(g1, {0, 0, 0}), a.marker(g2, {0, 0, 0}));
        gear->radiusI = 20;
        gear->radiusJ = 60;
        report(a, "gears, three to one", [&] { return std::max(error(g1, {0, 0, 0}, rot_z(1.2)), error(g2, {80, 0, 0}, rot_z(-0.4))); });
    }
    { // Right-hand screw, 5 mm per turn.
        Assembly a;
        const auto nut = a.part({0, 0, 0});
        const Marker ground = a.marker({}, {0, 0, 0}), on_nut = a.marker(nut, {0, 0, 0});
        a.turn(a.joint<MbD::ASMTCylindricalJoint>(ground, on_nut), 1.5);
        a.raw_joint<MbD::ASMTScrewJoint>(ground, on_nut)->pitch = 5;
        report(a, "screw with 5 mm pitch", [&] { return error(nut, {0, 0, 5 * 1.5 / (2 * kPi)}, rot_z(1.5)); });
    }
    { // A pinion of radius 12 turning left on the ground moves the rack below it to the right by 12 mm per radian.
        Assembly a;
        const auto pinion = a.part({0, 0, 0}), rack = a.part({0, -12, 0});
        a.turn(a.joint<MbD::ASMTRevoluteJoint>(a.marker({}, {0, 0, 0}), a.marker(pinion, {0, 0, 0})), 0.9);
        a.joint<MbD::ASMTTranslationalJoint>(a.marker({}, {0, -12, 0}, kZAlongX), a.marker(rack, {0, 0, 0}, kZAlongX));
        a.raw_joint<MbD::ASMTRackPinionJoint>(a.marker(rack, {0, 12, 0}), a.marker(pinion, {0, 0, 0}))->pitchRadius = 12;
        report(a, "rack and pinion", [&] { return error(rack, {10.8, -12, 0}, kUpright); });
    }
}

double between(std::mt19937 &random, double lo, double hi) { return lo + (hi - lo) * (random() / 4294967295.0); }

void hundred_parts() {
    std::puts("100 parts");
    { // Parts bolted to each other in ten stacks, each one placed roughly at first.
        std::mt19937 random(7);
        Assembly a;
        std::vector<PartPtr> parts;
        std::vector<Vec> expected;
        for (int stack = 0; stack < 10; ++stack)
            for (int level = 0; level < 10; ++level) {
                const Vec at{stack * 60.0, 0, level * 20.0};
                const Mat rough = times(rot_x(between(random, -0.3, 0.3)), rot_z(between(random, -0.3, 0.3)));
                const auto p = a.part(plus(at, {between(random, -8, 8), between(random, -8, 8), between(random, -8, 8)}), rough);
                a.joint<MbD::ASMTFixedJoint>(level ? a.marker(parts.back(), {0, 0, 20}) : a.marker({}, at), a.marker(p, {0, 0, 0}));
                parts.push_back(p);
                expected.push_back(at);
            }
        const double t = now_ms();
        const std::string problem = a.solve();
        const double ms = now_ms() - t;
        double worst = 0;
        for (std::size_t i = 0; i < parts.size(); ++i) worst = std::max(worst, error(parts[i], expected[i], kUpright));
        std::printf("  solved in %.0f ms %s\n", ms, problem.c_str());
        check(problem.empty() && worst < kTolerance, "100 bolted parts end up in place", worst);
    }
    { // A chain of 100 hinged links, each turned by 1 degree from the one before.
        Assembly a;
        std::vector<PartPtr> links;
        std::vector<Vec> expected;
        std::vector<Mat> turned;
        Vec at{0, 0, 0};
        for (int i = 0; i < 100; ++i) {
            const double heading = (i + 1) * kPi / 180;
            const auto p = a.part({i * 20.0, 0, 0});
            JointRecord &j = a.joint<MbD::ASMTRevoluteJoint>(i ? a.marker(links.back(), {20, 0, 0}) : a.marker({}, {0, 0, 0}), a.marker(p, {0, 0, 0}));
            a.turn(j, kPi / 180);
            links.push_back(p);
            expected.push_back(at);
            turned.push_back(rot_z(heading));
            at = plus(at, {20 * std::cos(heading), 20 * std::sin(heading), 0});
        }
        const double t = now_ms();
        const std::string problem = a.solve();
        const double ms = now_ms() - t;
        double worst = 0;
        for (std::size_t i = 0; i < links.size(); ++i) worst = std::max(worst, error(links[i], expected[i], turned[i]));
        std::printf("  solved in %.0f ms %s\n", ms, problem.c_str());
        check(problem.empty() && worst < kTolerance, "chain of 100 hinged links", worst);
    }
}

// Four-bar linkages on fixed plates, each with three moving parts. One crank is pulled around by its end.
void dragging(int linkages) {
    std::printf("Dragging one of %d linkages (%d parts)\n", linkages, linkages * 4);
    Assembly a;
    std::vector<PartPtr> cranks;
    for (int i = 0; i < linkages; ++i) {
        const Vec base{0, 0, i * 30.0};
        const auto plate = a.part(base);
        a.joint<MbD::ASMTFixedJoint>(a.marker({}, base), a.marker(plate, {0, 0, 0}));
        const auto crank = a.part(base, rot_z(1.0)), coupler = a.part(plus(base, {21.6, 33.7, 0}), rot_z(0.4));
        const auto rocker = a.part(plus(base, {100, 0, 0}), rot_z(1.5));
        a.joint<MbD::ASMTRevoluteJoint>(a.marker(plate, {0, 0, 0}), a.marker(crank, {0, 0, 0}));
        a.joint<MbD::ASMTRevoluteJoint>(a.marker(crank, {40, 0, 0}), a.marker(coupler, {0, 0, 0}));
        a.joint<MbD::ASMTRevoluteJoint>(a.marker(coupler, {110, 0, 0}), a.marker(rocker, {80, 0, 0}));
        a.joint<MbD::ASMTRevoluteJoint>(a.marker(plate, {100, 0, 0}), a.marker(rocker, {0, 0, 0}));
        cranks.push_back(crank);
    }
    const int chosen = linkages / 2;
    std::string problem = a.solve();
    if (problem.empty()) problem = a.grab(cranks[chosen], {40, 0, 0});
    check(problem.empty(), "linkages assemble " + problem);
    if (!problem.empty()) return;
    const Vec from = on_part(cranks[chosen], {40, 0, 0});
    const double start = std::atan2(from[1], from[0]);
    std::vector<double> ms;
    double open = 0, miss = 0;
    for (int frame = 1; frame <= 60; ++frame) {
        const double angle = start + frame * 0.01;
        const Vec pointer{40 * std::cos(angle), 40 * std::sin(angle), chosen * 30.0};
        const double t = now_ms();
        a.drag_to(pointer);
        ms.push_back(now_ms() - t);
        open = std::max(open, a.worst_joint()->open());
        miss = std::max(miss, distance(on_part(cranks[chosen], {40, 0, 0}), pointer));
    }
    std::sort(ms.begin(), ms.end());
    std::printf("  median %.1f ms, slowest %.1f ms per step (one frame at 60 per second is 16.7 ms)\n", ms[ms.size() / 2], ms.back());
    check(open < kTolerance, "all joints stay closed", open);
    check(miss < 0.05, "the crank follows the pointer", miss);
}

void difficult() {
    std::puts("Difficult and impossible assemblies");
    { // The solver alone gets stuck here and still reports success.
        Assembly a;
        const auto p = a.part({5, -3, 2}, rot_x(0.2));
        a.joint<MbD::ASMTFixedJoint>(a.marker({}, {10, 20, 30}, rot_z(kPi / 2)), a.marker(p, {1, 0, 0}));
        report(a, "part that starts exactly a quarter turn off", [&] { return error(p, {10, 19, 30}, rot_z(kPi / 2)); });
    }
    for (int i = 0; i < 2; ++i) { // upside down, about two different axes
        Assembly a;
        const auto p = a.part({3, 4, 5}, i ? rot_y(kPi) : rot_x(kPi));
        a.joint<MbD::ASMTFixedJoint>(a.marker({}, {0, 0, 0}), a.marker(p, {0, 0, 0}));
        report(a, "part that starts upside down", [&] { return error(p, {0, 0, 0}, kUpright); });
    }
    { // A 100 mm rod held at two points that are 150 mm apart.
        Assembly a;
        const auto rod = a.part({0, 0, 0});
        a.joint<MbD::ASMTSphericalJoint>(a.marker({}, {0, 0, 0}), a.marker(rod, {0, 0, 0}));
        a.joint<MbD::ASMTSphericalJoint>(a.marker({}, {150, 0, 0}), a.marker(rod, {100, 0, 0}));
        const std::string problem = a.solve();
        check(!problem.empty() && distance(position(rod), {0, 0, 0}) == 0, "impossible rod is reported and left in place: " + problem);
    }
    { // The same joint asked for two different angles.
        Assembly a;
        const auto p = a.part({0, 0, 0});
        JointRecord &one = a.joint<MbD::ASMTRevoluteJoint>(a.marker({}, {0, 0, 0}), a.marker(p, {0, 0, 0}));
        a.turn(one, 0.5);
        JointRecord &two = a.joint<MbD::ASMTRevoluteJoint>(a.marker({}, {0, 0, 0}), a.marker(p, {0, 0, 0}));
        a.turn(two, 0.8);
        const std::string problem = a.solve();
        check(!problem.empty(), "contradicting angles are reported: " + problem);
    }
}

} // namespace

int main() {
    mechanisms();
    hundred_parts();
    dragging(25);
    dragging(1);
    difficult();
    std::printf("S8 %s\n", failures ? "FAILED" : "passed");
    return failures ? 1 : 0;
}
