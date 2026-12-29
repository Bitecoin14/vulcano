# Research notes

Checked 2026-12-28. Versions and licences came from GitHub and vcpkg unless noted. "Search only" means I read a search
summary, not the source itself.

## 1. What changed in the plan because of this research

| Finding | Effect on the plan |
|---|---|
| OCCT 8.0.2 came out on 2026-11-22 with fillet, loft and STEP fixes; vcpkg has 8.0.1 | Use 8.0.1 for now: only packages from Microsoft's registry are allowed |
| OCCT now has an official vcpkg port | The "beta vcpkg support" risk in revision 1 was out of date and is removed |
| OCCT 8 adds `BRepGraph`, with stable IDs and history | Compared in M0; does not replace our naming layer |
| OCCT 8 removed its allocation hook | Memory tracking needs our own allocator wrapper |
| `libplanegcs` was last updated in 2021 | Take PlaneGCS directly from FreeCAD |
| C++ DXF libraries found are GPL | Write our own DXF subset |
| Fusion 360 Gallery and ABC have restrictive terms | Test with NIST models and our own |
| Kernel measurements help AI more than images alone | `measure` and design checks added next to `render_view` |
| Tracy listens on the network by default | Profiling builds only |
| ISO 2768-1 was replaced on 2026-11-09 and ISO 965-1 in April 2026 | Editions stored per document; versioned standards packs |
| ISO prohibits copying its content without permission | Rules in our own words; table licence settled by M3 |
| FreeCAD's TechDraw line data uses a 1996 ISO edition | Reuse ideas and code, not that data |

## 2. Libraries

| Library | Version | Licence | Decision |
|---|---|---|---|
| OCCT | 8.0.1 (vcpkg); 8.0.2 is newest | LGPL-2.1 with exception | Use the registry version |
| Qt | 6.12.1 (vcpkg) | LGPLv3 for the modules we need (from memory) | Use, dynamically linked |
| PlaneGCS (FreeCAD) | 26.3 | LGPL-2.1-or-later | Use |
| OndselSolver | 1.0.1 | LGPL-2.1 | Use for assemblies, from FreeCAD's repository; the original one is archived |
| libharu | - | Zlib | Use for PDF, if fonts and PDF/A work |
| osifont | - | LGPL-3.0 with font exception (one of three options) | Use for drawings, after checking against ISO 3098 |
| FreeCAD TechDraw | current main | LGPL-2.1-or-later | Reference for drawing views |
| FreeCAD Fasteners | current | LGPL-2.1 | Reference for standard parts; table rights unclear |
| BOLTS | - | GPL-3.0 | Not used: licence |
| Eigen | 5.0.1 (vcpkg) | MPL-2.0 | Use; works with PlaneGCS |
| lib3mf | 2.5.0 | BSD-2 | Use |
| nlohmann/json | 3.12.0 (vcpkg) | MIT | Use |
| Catch2 / Google Benchmark | 3.16.1 / 1.10.0 | BSL-1.0 / Apache-2.0 | Use, development only |
| Tracy | 0.15.1 | BSD-3 | Use, profiling builds only |
| Manifold | 4.0.0 | Apache-2.0 | Later, for mesh editing |
| SolveSpace solver | 3.3 | GPL-3.0 | Not used: licence |
| Netgen | 6.2.2401 (vcpkg and Ubuntu); 6.2.2604 is newest | LGPL-2.1 | Proposed for M8, only in a program of its own |
| Gmsh | 4.15.2 (vcpkg) | GPL, although the registry says LGPL | Not built in: licence. We write files for it |
| CGNS | 4.5.1 (vcpkg) | Zlib | Later, if users ask; needs HDF5 |
| CalculiX, OpenFOAM, SU2 | - | GPL, GPL-3.0, LGPL-2.1 | Separate programs that the user installs (M9) |
| libdxfrw, dxflib | - | GPL-2.0-or-later; GPL (dxflib search only) | Not used: licence |
| fastmcpp, mcpp, others | - | - | Not used: community projects, some labelled beta; our needs are small |

Confirm the two still marked "from memory" or "search only" (Qt, dxflib) before M1.

## 3. Similar projects

| Project | Kernel | Licence | Lesson |
|---|---|---|---|
| FreeCAD (26.3, December 2026) | OCCT | LGPL | Broad and capable. Naming added late was painful, so we start with it. Code can be reused with attribution |
| SolveSpace (3.3, October 2026) | Own | GPL-3.0 | Proof that CAD can be tiny and fast; narrower modelling features |
| Dune 3D (1.4, January 2026) | OCCT, with SolveSpace's solver | GPL-3.0 | Closest to our approach. Its author found adding these ideas to FreeCAD or SolveSpace too large a change for an outsider |

**Where this project would differ:** one command layer shared by people, scripts and AI; built-in resource heatmaps; stable naming
from the first version; small size as a tested requirement. If these stop mattering, contributing to FreeCAD or Dune 3D would
be the better use of effort.

## 4. Stable naming

- **Reviews to read before M0:** Farjana and Han (2018), and Marcheix and Pierra (2002).
- **Kripac (1997)** is credited as the first proposed mechanism.
- **Bidarra et al. (TU Delft)** argue that naming schemes solve only part of the problem and suggest referring to lasting
  *parametric* elements instead. Our names based on sketch lines and features follow that idea.
- **FreeCAD / realthunder** separates two parts: a general map from elements to names, and per-operation rules that produce the
  names. Long names are compressed by hash, and the map has a version. We copy that structure.
- **OCCT `BRepGraph`** documentation says to store its UIDs, not its node IDs. Rebuilding a graph starts a new generation.

All papers here are search only so far.

## 5. AI and CAD

I read the abstracts, not the full papers. Results come from the authors' own tests.

| Paper (2026) | Finding | Use for us |
|---|---|---|
| CADSmith | Kernel measurements plus visual review raised median IoU from 0.81 to 0.96 on 100 prompts | Measure and render together |
| CADTests | Executable tests can judge and guide generated CAD | Design checks (DC-09) |
| BenchCAD | Models recover outer shape but often replace sweeps and lofts with plain extrudes | Good examples in command schemas |
| CADBench | Quality falls as geometry gets more complex | Small steps, inspected as they go |
| P3D-Bench | Exact parameters and multi-part models remain weak | Single parts first; checks for dimensions |
| CAD agents with FEA feedback | No agent strictly passed on the first attempt; multi-view images helped | Several views; user approval |

**Existing FreeCAD MCP servers** (search only) commonly offer screenshots and arbitrary Python execution. Screenshots are worth
keeping; for safety, we use typed commands instead of code execution.

## 6. Test models

| Source | Terms | Use |
|---|---|---|
| NIST PMI models (STEP AP203 and AP242) | No restrictions; acknowledgement requested (search only) | In the repository |
| Our own models | Ours | In the repository |
| Fusion 360 Gallery | Non-commercial research only; limits on redistribution | Not used |
| ABC dataset | Copyright stays with each creator | Not used |

## 7. Not yet answered

Answered by the prototypes: size and start time, cancelling, exact drawing views, and both solvers outside FreeCAD. See
[M0-RESULTS.md](../M0-RESULTS.md). These are still open:

- how well `BRepGraph` history survives booleans and fillets;
- whether OCCT's viewer works directly on Wayland;
- whether standard tables may be published.

**Automatic drawing checks:** one search found patents, commercial tools and a 2026 paper on AI-assisted auditing, but no published method
for proving that a drawing is completely dimensioned. The patents need a legal look before M5.

## Sources

**OCCT:** [8.0.0](https://dev.opencascade.org/content/open-cascade-technology-800-release) ·
[8.0.2](https://github.com/Open-Cascade-SAS/OCCT/releases/tag/V8_0_2) ·
[BRepGraph](https://dev.opencascade.org/content/brepgraph-new-topology-geometry-graph-coming-occt-80) ·
[BRepGraph UIDs](https://dev.opencascade.org/doc/refman/html/class_b_rep_graph_1_1_u_i_ds_view.html) ·
[vcpkg port](https://github.com/microsoft/vcpkg/tree/master/ports/opencascade)

**Libraries:** [PlaneGCS source](https://github.com/FreeCAD/FreeCAD/tree/main/src/Mod/Sketcher/App/planegcs) ·
[planegcs on PyPI](https://pypi.org/project/planegcs/) · [libplanegcs](https://github.com/marcuswu/libplanegcs) ·
[lib3mf](https://github.com/3MFConsortium/lib3mf) · [Manifold](https://github.com/elalish/manifold) ·
[libdxfrw](https://github.com/codelibs/libdxfrw) · [dxflib](https://sourceforge.net/projects/dxflib/)

**Projects:** [FreeCAD](https://github.com/FreeCAD/FreeCAD) · [SolveSpace](https://github.com/solvespace/solvespace) ·
[Dune 3D](https://github.com/dune3d/dune3d) · [Why Dune 3D](https://docs.dune3d.org/en/latest/why-another-3d-cad.html)

**Naming:** [Farjana and Han review](https://researchers.mq.edu.au/en/publications/mechanisms-of-persistent-identification-of-topological-entities-i/) ·
[Marcheix 2006](https://www.lias-lab.fr/publications/7550/2006-CAD-CAM-Marcheix.pdf) ·
[realthunder's design](https://github.com/realthunder/FreeCAD_assembly3/wiki/Topological-Naming) ·
[FreeCAD wiki](https://wiki.freecad.org/Topological_naming_problem)

**AI:** [CADSmith](https://arxiv.org/abs/2603.26512) · [CADTests](https://arxiv.org/abs/2605.07807) ·
[BenchCAD](https://arxiv.org/abs/2605.10865) · [CADBench](https://arxiv.org/abs/2605.10873) ·
[P3D-Bench](https://arxiv.org/abs/2606.11152) · [FEA feedback](https://arxiv.org/abs/2605.17448) ·
[MCP transports](https://modelcontextprotocol.io/specification/2025-11-25/basic/transports) ·
[fastmcpp](https://github.com/0xeb/fastmcpp) · [mcpp](https://github.com/KotDath/mcpp) ·
[FreeCAD MCP example](https://github.com/proximile/FreeCAD-MCP)

**Assemblies and drawings:** [OndselSolver](https://github.com/FreeCAD/OndselSolver) · [libharu](https://github.com/libharu/libharu) ·
[osifont](https://github.com/hikikomori82/osifont) · [TechDraw](https://github.com/FreeCAD/FreeCAD/tree/main/src/Mod/TechDraw) ·
[Fasteners](https://github.com/shaise/FreeCAD_FastenersWB) · [OCCT hidden line removal](https://dev.opencascade.org/doc/refman/html/class_h_l_r_b_rep___poly_algo.html) ·
[drawing validation patent](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/8087004) · [2026 drawing audit paper](https://bura.brunel.ac.uk/bitstream/2438/33835/2/FullText.pdf)

Standards sources are in [STANDARDS.md](STANDARDS.md).

**Analysis:** the sources are in [M8.md](M8.md) and [M9.md](M9.md).

**Performance tools:** [Tracy](https://github.com/wolfpld/tracy) · [samply](https://github.com/mstange/samply) ·
[Hotspot and heaptrack](https://www.kdab.com/c-cpp-profiling-tools/) · [RenderDoc](https://github.com/baldurk/renderdoc) ·
[SizeBench](https://github.com/microsoft/SizeBench) · [Bloaty](https://github.com/google/bloaty) ·
[vcperf](https://github.com/microsoft/vcperf) · [ClangBuildAnalyzer](https://github.com/aras-p/ClangBuildAnalyzer) ·
[Windows heap analysis](https://learn.microsoft.com/en-us/windows-hardware/test/wpt/enabling-heap-data-capture) ·
[github-action-benchmark](https://github.com/benchmark-action/github-action-benchmark) ·
[Bencher](https://bencher.dev/learn/track-in-ci/cpp/google-benchmark/) · [CodSpeed](https://codspeed.io/docs/benchmarks/cpp)

**Test models:** [NIST](https://www.nist.gov/el/systems-integration-division-73400/mbe-pmi-validation-and-conformance-testing/download-free-cad) ·
[Fusion 360 Gallery licence](https://github.com/AutodeskAILab/Fusion360GalleryDataset/blob/master/LICENSE.md) ·
[ABC](https://deep-geometry.github.io/abc-dataset/)
