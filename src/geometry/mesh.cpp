// SPDX-License-Identifier: LGPL-2.1-or-later
//
// The kernel makes triangles for each face on its own. collect joins them along the edges to one closed surface, and measures how
// far they are from the real one. If that is too far, the kernel has to try again with a smaller distance.
#include "mesh.hpp"

#include "error.hpp"
#include "expression.hpp"
#include "guarded.hpp"
#include "naming.hpp"
#include "occt_types.hpp"
#include "perf.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <Geom2d_Curve.hxx>
#include <Poly_PolygonOnTriangulation.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

namespace cad::geometry {
namespace {

gp_XYZ closest_in_triangle(const gp_XYZ &p, const gp_XYZ &a, const gp_XYZ &b, const gp_XYZ &c) {
    const gp_XYZ ab = b - a, ac = c - a, ap = p - a;
    const gp_XYZ n = ab.Crossed(ac);
    const auto on_side = [&](const gp_XYZ &u, const gp_XYZ &v) {
        const gp_XYZ d = v - u;
        const double l = d.SquareModulus();
        return u + d * (l > 0 ? std::clamp((p - u).Dot(d) / l, 0.0, 1.0) : 0.0);
    };
    const double area = n.SquareModulus();
    if (area > 0) {
        const double v = ap.Crossed(ac).Dot(n) / area, w = ab.Crossed(ap).Dot(n) / area;
        if (v >= 0 && w >= 0 && v + w <= 1) return a + ab * v + ac * w;
    }
    gp_XYZ best = on_side(a, b);
    for (const gp_XYZ &q : {on_side(b, c), on_side(c, a)})
        if ((q - p).SquareModulus() < (best - p).SquareModulus()) best = q;
    return best;
}

// Joins the meshes of the faces. Neighbouring faces share the points of the edge between them, so this doesn't have to compare
// coordinates. Also measures how far the real surface is away from the triangles.
MeshResult collect(const TopoDS_Shape &shape, const naming::NamedShape &model) {
    MeshResult out;
    std::map<std::string, std::uint32_t> numbers;
    TopExp_Explorer named(model.shape, TopAbs_FACE); // "shape" is a copy, with the faces in the same order
    std::vector<bool> seam;
    ShapeMap edges, vertices;
    TopExp::MapShapes(shape, TopAbs_EDGE, edges);
    TopExp::MapShapes(shape, TopAbs_VERTEX, vertices);
    constexpr std::uint32_t none = 0xFFFFFFFF;
    std::vector<std::uint32_t> at_vertex(static_cast<std::size_t>(vertices.Extent()) + 1, none);
    std::vector<std::vector<std::uint32_t>> on_edge(static_cast<std::size_t>(edges.Extent()) + 1);
    const auto add = [&](const gp_Pnt &p) {
        out.mesh.points.push_back({p.X(), p.Y(), p.Z()});
        return static_cast<std::uint32_t>(out.mesh.points.size() - 1);
    };
    const auto corner = [&](const TopoDS_Vertex &v) {
        std::uint32_t &id = at_vertex[static_cast<std::size_t>(vertices.FindIndex(v))];
        if (id == none) id = add(BRep_Tool::Pnt(v));
        return id;
    };
    seam.resize(static_cast<std::size_t>(edges.Extent()) + 1);
    for (TopExp_Explorer it(shape, TopAbs_FACE); it.More(); it.Next(), named.Next()) {
        const TopoDS_Face face = TopoDS::Face(it.Current());
        const auto name = named.More() ? model.names.find(named.Current()) : model.names.end();
        const auto [entry, fresh] = numbers.emplace(name == model.names.end() ? std::string() : name->second, static_cast<std::uint32_t>(out.names.size()));
        if (fresh) out.names.push_back(entry->first);
        TopLoc_Location place;
        const Handle(Poly_Triangulation) mesh = BRep_Tool::Triangulation(face, place);
        if (mesh.IsNull()) throw Error("The kernel could not make triangles for one of the faces.");
        std::vector<std::uint32_t> ids(static_cast<std::size_t>(mesh->NbNodes()) + 1, none);
        std::map<int, int> tips; // points where a whole side of the surface shrinks to one place, and the coordinate that then means nothing
        for (TopExp_Explorer e(face, TopAbs_EDGE); e.More(); e.Next()) {
            const TopoDS_Edge edge = TopoDS::Edge(e.Current());
            const Handle(Poly_PolygonOnTriangulation) line = BRep_Tool::PolygonOnTriangulation(edge, mesh, place);
            if (line.IsNull()) continue;
            if (BRep_Tool::Degenerated(edge)) {
                double from = 0, to = 0;
                const Handle(Geom2d_Curve) curve = BRep_Tool::CurveOnSurface(edge, face, from, to);
                const gp_Pnt2d a = curve->Value(from), b = curve->Value(to);
                for (int k = 1; k <= line->NbNodes(); ++k) tips[line->Node(k)] = std::abs(a.X() - b.X()) > std::abs(a.Y() - b.Y()) ? 1 : 2;
            }
            const auto number = static_cast<std::size_t>(edges.FindIndex(edge));
            if (BRep_Tool::Degenerated(edge) || BRep_Tool::IsClosed(edge, face)) seam[number] = true;
            std::vector<std::uint32_t> &known = on_edge[number];
            const int n = line->NbNodes();
            if (known.empty()) {
                TopoDS_Vertex first, last;
                TopExp::Vertices(TopoDS::Edge(edge.Oriented(TopAbs_FORWARD)), first, last);
                const bool point = BRep_Tool::Degenerated(edge);
                for (int k = 1; k <= n; ++k) {
                    if (!first.IsNull() && (k == 1 || point)) known.push_back(corner(first));
                    else if (!last.IsNull() && k == n) known.push_back(corner(last));
                    else known.push_back(add(mesh->Node(line->Node(k)).Transformed(place.Transformation())));
                }
            }
            if (static_cast<int>(known.size()) != n) throw Error("Two neighbouring faces got different triangles.");
            for (int k = 1; k <= n; ++k) ids[static_cast<std::size_t>(line->Node(k))] = known[static_cast<std::size_t>(k) - 1];
        }
        for (int i = 1; i <= mesh->NbNodes(); ++i)
            if (ids[static_cast<std::size_t>(i)] == none) ids[static_cast<std::size_t>(i)] = add(mesh->Node(i).Transformed(place.Transformation()));

        const BRepAdaptor_Surface surface(face);
        const bool flat = surface.GetType() == GeomAbs_Plane;
        const auto xyz = [&](std::uint32_t id) { return gp_XYZ(out.mesh.points[id].x, out.mesh.points[id].y, out.mesh.points[id].z); };
        for (int i = 1; i <= mesh->NbTriangles(); ++i) {
            int n[3];
            mesh->Triangle(i).Get(n[0], n[1], n[2]);
            std::array<std::uint32_t, 3> t{ids[static_cast<std::size_t>(n[0])], ids[static_cast<std::size_t>(n[1])], ids[static_cast<std::size_t>(n[2])]};
            if (t[0] == t[1] || t[1] == t[2] || t[2] == t[0]) continue; // at the tip of a cone or the pole of a sphere
            if (!flat && mesh->HasUVNodes()) {
                const auto middle = [&](std::initializer_list<int> nodes) {
                    gp_XY sum;
                    for (const int coordinate : {1, 2}) { // tips have no say where their coordinate means nothing
                        double total = 0;
                        int count = 0;
                        for (const int k : nodes)
                            if (const auto tip = tips.find(n[k]); tip == tips.end() || tip->second != coordinate) total += mesh->UVNode(n[k]).Coord(coordinate), ++count;
                        sum.SetCoord(coordinate, count ? total / count : mesh->UVNode(n[*nodes.begin()]).Coord(coordinate));
                    }
                    return sum;
                };
                for (const gp_XY &uv : {middle({0, 1, 2}), middle({0, 1}), middle({1, 2}), middle({2, 0})}) {
                    const gp_XYZ p = surface.Value(uv.X(), uv.Y()).XYZ();
                    out.deviation = std::max(out.deviation, (p - closest_in_triangle(p, xyz(t[0]), xyz(t[1]), xyz(t[2]))).Modulus());
                }
            }
            if (face.Orientation() == TopAbs_REVERSED) std::swap(t[1], t[2]);
            out.mesh.triangles.push_back(t);
            out.face.push_back(entry->second);
        }
    }
    for (std::size_t i = 0; i < on_edge.size(); ++i)
        if (!seam[i] && on_edge[i].size() > 1) out.lines.push_back(std::move(on_edge[i]));
    return out;
}

} // namespace

std::vector<std::uint32_t> pieces(const Mesh &mesh) {
    std::vector<std::uint32_t> group(mesh.points.size()), number(mesh.points.size(), 0), out;
    std::iota(group.begin(), group.end(), 0u);
    const auto root = [&](std::uint32_t i) {
        while (group[i] != i) i = group[i] = group[group[i]];
        return i;
    };
    for (const auto &t : mesh.triangles)
        for (const std::uint32_t other : {t[1], t[2]}) {
            const std::uint32_t r = root(t[0]), q = root(other);
            group[std::max(r, q)] = std::min(r, q);
        }
    std::uint32_t count = 0;
    out.reserve(mesh.triangles.size());
    for (const auto &t : mesh.triangles) {
        std::uint32_t &n = number[root(t[0])];
        if (n == 0) n = ++count;
        out.push_back(n - 1);
    }
    return out;
}

MeshMeasures measure(const Mesh &mesh) {
    MeshMeasures m;
    if (mesh.triangles.empty()) return m;
    m.low = {1e300, 1e300, 1e300}, m.high = {-1e300, -1e300, -1e300};
    std::vector<std::pair<std::uint64_t, bool>> sides; // the two ends, smaller number first, and whether they were swapped
    sides.reserve(mesh.triangles.size() * 3);
    const Vec3 o = mesh.points[mesh.triangles[0][0]]; // measured from here, so that parts far from the origin stay accurate
    for (const auto &t : mesh.triangles) {
        const Vec3 &a = mesh.points[t[0]], &b = mesh.points[t[1]], &c = mesh.points[t[2]];
        const Vec3 u{b.x - a.x, b.y - a.y, b.z - a.z}, v{c.x - a.x, c.y - a.y, c.z - a.z}, n{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
        m.area += std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z) / 2;
        m.volume += ((a.x - o.x) * n.x + (a.y - o.y) * n.y + (a.z - o.z) * n.z) / 6;
        for (std::size_t k = 0; k < 3; ++k) {
            const Vec3 &p = mesh.points[t[k]];
            m.low = {std::min(m.low.x, p.x), std::min(m.low.y, p.y), std::min(m.low.z, p.z)};
            m.high = {std::max(m.high.x, p.x), std::max(m.high.y, p.y), std::max(m.high.z, p.z)};
            const std::uint32_t from = t[k], to = t[(k + 1) % 3];
            sides.emplace_back(static_cast<std::uint64_t>(std::min(from, to)) << 32 | std::max(from, to), from > to);
        }
    }
    std::sort(sides.begin(), sides.end());
    for (std::size_t i = 0; i < sides.size();) {
        std::size_t end = i, one_way = 0;
        for (; end < sides.size() && sides[end].first == sides[i].first; ++end) one_way += sides[end].second;
        const std::size_t other_way = end - i - one_way;
        m.open += std::max(one_way, other_way) - std::min(one_way, other_way);
        m.crowded += end - i > 2;
        i = end;
    }
    const auto piece = pieces(mesh);
    m.pieces = 1 + *std::max_element(piece.begin(), piece.end());
    return m;
}

MeshResult make_mesh(const Shape &shape, const MeshQuality &quality) {
    perf::Zone zone(perf::Subsystem::Meshing);
    if (!shape) throw Error("There is no geometry yet.");
    if (!(quality.tolerance >= 0.0001 && quality.tolerance <= 100)) throw Error("The tolerance must be between 0.0001 and 100 mm, but is " + format(quality.tolerance) + " mm.");
    if (!(quality.angle >= 0.01 && quality.angle <= 1.6)) throw Error("The angle must be between 1 and 90 deg.");
    return guarded("Making triangles", [&] {
        // The kernel stores triangles inside the shape, and shapes never change here, so this works on a copy.
        const TopoDS_Shape copy = BRepBuilderAPI_Copy(shape.get().shape, true, false).Shape();
        const Measures exact = measure(shape);
        double wanted = quality.tolerance;
        for (int attempt = 0;; ++attempt) {
            BRepTools::Clean(copy);
            IMeshTools_Parameters p;
            p.Deflection = wanted, p.DeflectionInterior = wanted;
            p.Angle = quality.angle, p.AngleInterior = quality.angle;
            p.MinSize = std::min(1e-3, wanted / 10);
            p.InParallel = false; // the same triangles in the same order every time
            const BRepMesh_IncrementalMesh mesher(copy, p);
            MeshResult out = collect(copy, shape.get());
            const MeshMeasures m = measure(out.mesh);
            const bool close = out.deviation <= quality.tolerance;
            // Every point is at most "tolerance" away from the surface, so the volume can't differ by more than this.
            const bool right = std::abs(m.volume - exact.volume) <= quality.tolerance * exact.area * 1.05 + 1e-6 * exact.volume;
            if (close && right && m.open + m.crowded == 0) return out;
            if (attempt < 4) {
                wanted /= 2; // the kernel doesn't always keep to the distance it was given
                continue;
            }
            if (m.open + m.crowded) throw Error("The kernel's triangles leave " + std::to_string(m.open + m.crowded) + " sides open or used twice, so they were not used.");
            if (!close) throw Error("The kernel's triangles are up to " + format(out.deviation) + " mm away from the surface instead of " + format(quality.tolerance) + " mm. Try a larger tolerance.");
            throw Error("The kernel's triangles have a volume of " + format(m.volume) + " mm3 instead of " + format(exact.volume) + " mm3, so they were not used.");
        }
    });
}

} // namespace cad::geometry
