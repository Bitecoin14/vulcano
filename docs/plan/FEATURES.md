# Feature definitions

Each feature has a permanent ID for issues, tests and commits. Milestones are defined in [PLAN.md](../../PLAN.md).
Version 1.0 is everything from M1 to M7. M8 and M9 add analysis after it. Standards are listed with editions in [STANDARDS.md](STANDARDS.md).

[M3.1.md](M3.1.md) contains what is still missing from M3, and moved SM-11, SM-12, slot and polygon of SK-11 (all M7) and UI-09 (M4) forward.

**A feature is done when** it has: a command with schema and example; undo and redo; tests for success and failure;
clear error messages; a performance zone; user documentation; and, from M2, it works through the AI interface. From M3 it
also works in the GUI. Anything that appears on a drawing also needs its standards rules tested and reviewed.

## Sketching (SK)

| ID | Feature | Definition | Milestone |
|---|---|---|---|
| SK-01 | Sketch planes | On origin planes, flat faces or offset planes | M1 |
| SK-02 | Basic shapes | Line, circle, arc, point, rectangle | M1 |
| SK-03 | Geometric constraints | Coincident, horizontal, vertical, parallel, perpendicular, tangent, equal, concentric, symmetric, midpoint, fixed | M1 |
| SK-04 | Dimensions | Distance, angle, radius, diameter; value or expression | M1 |
| SK-05 | Constraint status | Remaining freedom shown; conflicting or redundant constraints named | M1 |
| SK-06 | Profile detection | Closed regions, including nested holes, found automatically; gaps reported with location | M1 |
| SK-07 | Interactive drawing | Snapping, automatic constraints, typing dimensions while drawing, live dragging | M3 |
| SK-08 | Sketch editing | Trim, extend, split, offset, mirror, corner fillet and chamfer | M3 |
| SK-09 | Construction geometry | Reference lines that do not form profiles | M3 |
| SK-10 | Projection | Use existing edges in a sketch, linked by stable name | M3 |
| SK-11 | More shapes | Slot and polygon (M3.1); ellipse and spline (M7) | M3.1, M7 |
| SK-12 | Text | Text outlines for engraving, with the font recorded | M7 |
| SK-13 | Sketch patterns | Linear and circular | M7 |

## Solid modelling (SM)

| ID | Feature | Definition | Milestone |
|---|---|---|---|
| SM-01 | Extrude | By distance, symmetric, two-sided, through all; new body, join, cut or intersect | M1 |
| SM-02 | Revolve | Full or partial, around a line or axis | M1 |
| SM-03 | Booleans | Join, cut and intersect between bodies | M1 |
| SM-04 | Fillet | Constant radius, several edges, tangent chains | M1 |
| SM-05 | Chamfer | Equal distance, two distances, distance and angle | M1 |
| SM-06 | Primitives | Box, cylinder, sphere, cone, torus | M1 |
| SM-07 | Extrude to object | Up to a face, plane or body | M3 |
| SM-08 | Hole | Simple, counterbore, countersink; typed sizes first; standard sizes to ISO 273 once the document is available | M3 |
| SM-09 | Reference geometry | Planes, axes and points from existing geometry | M3 |
| SM-10 | Multiple bodies | Several solids in one part, each named and coloured | M3 |
| SM-11 | Shell | Hollow a body, with open faces and wall thickness | M3.1 |
| SM-12 | Patterns and mirror | Linear, circular and mirror, for features and bodies | M3.1 |
| SM-13 | Sweep | Profile along a path | M7 |
| SM-14 | Loft | Between two or more profiles | M7 |
| SM-15 | Draft | Tapered faces for moulding | M7 |
| SM-16 | Threads | ISO metric sizes and tolerance classes; thread data from M3, cosmetic by default, modelled on request because real threads are costly | M7 |
| SM-17 | Variable fillet | Radius changing along an edge | M7 |

## Direct editing of imported parts (DE)

| ID | Feature | Definition | Milestone |
|---|---|---|---|
| DE-01 | Remove faces | Delete a hole, fillet or boss and close the gap | M7 |
| DE-02 | Move face | Push or pull a face, extending its neighbours | M7 |
| DE-03 | Resize hole or fillet | Detect and change the size | M7 |
| DE-04 | Repair | Fix gaps and small errors, listing every change | M4 |

## Document and parameters (DC)

| ID | Feature | Definition | Milestone |
|---|---|---|---|
| DC-01 | Feature tree | Ordered features with status | M1 |
| DC-02 | Edit any feature | Change earlier steps and rebuild only what depends on them | M1 |
| DC-03 | Parameters | Named expressions with units | M1 |
| DC-04 | Undo and redo | Unlimited within a session, bounded by a memory limit | M1 |
| DC-05 | Journal and recovery | Restore unsaved work after a crash | M1 |
| DC-06 | Stable references | See PLAN.md section 4 | M1 |
| DC-07 | Reorder, suppress, roll back | Move, disable or step back through features | M3 |
| DC-08 | Repair references | Show a lost reference with suggested replacements | M3 |
| DC-09 | Design checks | Rules stored in the model, such as size, volume, distance or number of solids; wall thickness follows IN-05 | M2 |
| DC-10 | Folder format | Unzipped form for git | M4 |
| DC-12 | Part data | Number, name, material, revision, author; fills the title block and parts list | M1 |
| DC-13 | Named areas | A name for faces or bodies, such as "inlet" or "bolt holes", found again after changes. Used for colours, files, AI and later analysis | M4 |
| DC-11 | Configurations | Named parameter sets, such as small, medium and large | M7 |

## Viewing and interface (UI)

| ID | Feature | Definition | Milestone |
|---|---|---|---|
| UI-01 | 3D view | Orbit, pan, zoom, standard views, perspective or parallel | M3 |
| UI-02 | Selection | Faces, edges, vertices, bodies; filters; box select | M3 |
| UI-03 | Display modes | Shaded, shaded with edges, wireframe, transparent | M3 |
| UI-04 | Navigation presets | Mouse controls matching Fusion, SOLIDWORKS and FreeCAD | M3 |
| UI-05 | Command search | Find any command by typing | M3 |
| UI-06 | Live preview | See the result before confirming | M3 |
| UI-07 | Error display | Failed feature highlighted, with cause and suggested fix | M3 |
| UI-08 | Shortcuts and themes | Editable shortcuts; light and dark | M3 |
| UI-09 | Section view | Cut the view with a plane without changing the model | M3.1 |
| UI-10 | Accessibility and translation | Keyboard use, scaling and colour-blind-safe palettes from M3; translations in M4 | M4 |
| UI-11 | Start page | New, open, recent files with pictures, examples, and one question about mouse controls | M3 |
| UI-12 | Suggested tools | Up to 5 tools that fit the selection, next to it; can be switched off | M3 |
| UI-13 | First-part guide | 6 steps in the status line, without pop-ups | M3 |
| UI-14 | Adaptive drawing | Draw only on change and only what is in view; simplify while turning if the computer is slow | M3 |
| UI-15 | Old graphics | Start and explain what is missing if OpenGL 3.3 is not available; draw with the processor if possible | M3 |
| UI-16 | Memory limit | Keep coarse triangles of all parts, load fine ones only for parts in view | M6 |

## Inspection (IN)

| ID | Feature | Definition | Milestone |
|---|---|---|---|
| IN-01 | Measure | Distance, angle, radius, length, area | M1 |
| IN-02 | Mass properties | Volume, area, centre of mass, mass from material density | M1 |
| IN-03 | Validity check | Is the solid closed and valid | M1 |
| IN-04 | Interference | Overlap between bodies | M2 |
| IN-05 | Wall thickness | Thin areas shown in colour | M7 |
| IN-06 | Printability check | Overhangs, thin walls and size limits | M7 |

## Files (IO)

| ID | Feature | Definition | Milestone |
|---|---|---|---|
| IO-01 | Native file | Save and open, with version migration | M1 |
| IO-02 | STEP | Import and export geometry | M1 |
| IO-03 | STL | Import as mesh; export with quality control | M1 |
| IO-04 | STEP extras | Names (also of faces and areas), colours and structure | M4 |
| IO-05 | 3MF | Import and export with units and colours | M4 |
| IO-06 | DXF and SVG | Import into sketches; export sketches and flat faces | M4 |
| IO-07 | IGES, BREP, OBJ, glTF | Import and export | M4 |
| IO-08 | FreeCAD import | Final shapes from `.FCStd` | M4 |
| IO-09 | Import report | What was read, repaired, skipped or lost | M4 |
| IO-10 | Batch conversion | Convert many files from the command line | M4 |

| IO-14 | Names in triangle files | STL and OBJ with one block for each named area; read back with their names | M4 |
| IO-15 | Units on export | For files that can't say their unit: mm, m or inch, converted and shown again after saving | M4 |
| IO-11 | PDF | Drawings as vector PDF at true scale with fonts included; archive version (PDF/A) | M5 |
| IO-12 | Assemblies in STEP | Import and export with structure, positions and names | M6 |
| IO-13 | Tolerances in STEP | Machine-readable tolerances and datums (AP242) | M7 |

## Tolerances and annotations on the model (TO)

| ID | Feature | Definition | Milestone |
|---|---|---|---|
| TO-01 | Size tolerances | Plus/minus, limits, and fit codes such as H7/g6 (ISO 286, ISO 14405) | M5 |
| TO-02 | Geometrical tolerances | Form, orientation, location and run-out (ISO 1101), limited to valid combinations | M5 |
| TO-03 | Datums | Single, common and ordered datum systems (ISO 5459) | M5 |
| TO-04 | Surface texture | Current symbols and parameters (ISO 21920-1) | M5 |
| TO-05 | Edge conditions | Undefined edges (ISO 13715) | M5 |
| TO-06 | General tolerances | Sizes to ISO 2768:2026, geometry to ISO 22081; old notes recognised and flagged | M5 |
| TO-07 | Annotated 3D model | Tolerances shown on the model itself (ISO 16792) | M7 |

## Drawings (DR)

| ID | Feature | Definition | Milestone |
|---|---|---|---|
| DR-01 | Sheets | A0 to A4 with frame, zones and marks (ISO 5457) | M5 |
| DR-02 | Title block | Required fields filled from part data (ISO 7200); company logo and extra fields allowed | M5 |
| DR-03 | Standard views | First-angle by default, third-angle available, always with the correct symbol (ISO 5456-2) | M5 |
| DR-04 | Scales | Standard scales only, shown in the title block and on differing views (ISO 5455) | M5 |
| DR-05 | Lines and lettering | Types, widths and text heights set by the standard (ISO 128-2, ISO 3098) | M5 |
| DR-06 | Sections and cuts | Full, half, offset, local and removed, with correct hatching and exceptions for ribs, shafts and fasteners (ISO 128-3) | M5 |
| DR-07 | Other views | Detail, auxiliary, partial and broken views | M5 |
| DR-08 | Dimensions | Linear, angular, radius, diameter, chamfer, repeated features (ISO 129-1); measured from the model, value can't be overwritten | M5 |
| DR-09 | Threads and holes | Conventional representation and callouts (ISO 6410) | M5 |
| DR-10 | Centre lines and marks | Automatic for round and symmetric features | M5 |
| DR-11 | Tolerance display | All TO features placed on the sheet | M5 |
| DR-12 | Live update | Follows the model; lost dimensions flagged, never dropped | M5 |
| DR-13 | Automatic proposal | Suggested views and dimensions for a person to review | M5 |
| DR-14 | Revisions | Change table; released revisions frozen | M5 |
| DR-15 | Templates and languages | Company templates within what the standard allows; multilingual title blocks | M5 |
| DR-16 | Assembly drawings | Views, sections and item numbers (ISO 6433) | M6 |
| DR-17 | Parts list | Generated from the assembly (ISO 7573); export to CSV | M6 |
| DR-18 | Exploded views | With assembly paths | M6 |
| DR-19 | Weld symbols | ISO 2553 | M7 |
| DR-20 | Simplified parts | Conventional drawing of gears, springs and bearings | M7 |

## Assemblies (AS)

| ID | Feature | Definition | Milestone |
|---|---|---|---|
| AS-01 | Structure | Parts and subassemblies, reused and nested | M6 |
| AS-02 | Joints | Fixed, revolute, sliding, cylindrical, planar, spherical, screw, gear, rack | M6 |
| AS-03 | Quick alignment | Pick two faces, edges or holes; suitable joints are suggested | M6 |
| AS-04 | Joint status | Remaining freedom shown; conflicting joints named | M6 |
| AS-05 | Motion | Drag parts within joint limits | M6 |
| AS-06 | Interference | Overlaps and minimum clearances, on exact geometry | M6 |
| AS-07 | Standard parts | Bolts, nuts, washers and pins with full ISO designation, subject to the table licence question | M6 |
| AS-08 | File links | Missing, moved or changed parts reported, with repair | M6 |
| AS-09 | Large assemblies | Shared geometry, simplified display, load on demand | M6 |
| AS-10 | Edit in place | Change a part while seeing the assembly | M7 |
| AS-11 | Assembly patterns | Repeat or mirror components | M7 |

## Standards and correctness (ST)

| ID | Feature | Definition | Milestone |
|---|---|---|---|
| ST-01 | Standards profile | Stored in every document, with editions | M1 |
| ST-02 | Model checker | Closed, valid, no slivers or gaps, units clear | M1 |
| ST-03 | Standard sizes | Thread and clearance hole data; non-standard sizes marked. Needs the documents; may move to M5 | M3 |
| ST-04 | Export verification | STEP read back and compared after every export | M4 |
| ST-05 | Standards packs | Versioned data and rules, separate from the code | M5 |
| ST-06 | Drawing checker | Live list of problems, each with rule, clause, location and fix | M5 |
| ST-07 | Release states | Draft, checked, released; a named person signs | M5 |
| ST-08 | Human checklist | Points only a person can judge | M5 |
| ST-09 | Conformity report | Rules, editions, results and exceptions, as PDF and JSON | M5 |
| ST-10 | Edition upgrade | Shows what a new edition would change; nothing altered automatically | M5 |

## Analysis (AN)

After version 1.0. **Nothing of it is loaded or calculated until the user asks.** Details in [M8.md](M8.md) and [M9.md](M9.md).

| ID | Feature | Definition | Milestone |
|---|---|---|---|
| AN-01 | Only on request | Separate programs, optional part of the installation; a test proves that the rest stays as fast and as small | M8 |
| AN-02 | Analysis model | Leave out small features, use symmetry, without changing the part | M8 |
| AN-03 | Space for a flow | Inside or around the part, with named openings and sides | M8 |
| AN-04 | Readiness check | Small edges, thin walls, gaps and leaks, each with place and solution | M8 |
| AN-05 | Volume mesh | Tetrahedra with 4 or 10 points, on the real surface | M8 |
| AN-06 | Local sizes | By itself at small radii and thin walls; own sizes for named areas | M8 |
| AN-07 | Wall layers | Flat prisms along walls, for flow | M8 |
| AN-08 | Several bodies | Touching bodies share their points | M8 |
| AN-09 | Mesh quality | Own measures with limits for the purpose, shown on the part | M8 |
| AN-10 | Mesh files | CalculiX and Abaqus, Gmsh, SU2, OpenFOAM, VTK, Nastran; with names and units, read back after saving | M8 |
| AN-11 | Materials | Values with units and source | M9 |
| AN-12 | Holding and loads | Fixed, sliding, force, pressure, weight, torque, temperature, inlet, outlet | M9 |
| AN-13 | Strength | Stress, bending and safety for small bending | M9 |
| AN-14 | Vibration and buckling | Frequencies, and the load at which a part folds | M9 |
| AN-15 | Heat | Temperatures, and the bending they cause | M9 |
| AN-16 | Flow | Pressure lost inside; force of the flow around a part | M9 |
| AN-17 | Results | One sentence first, then colours, highest values, section, table | M9 |
| AN-18 | Uncertainty | Three meshes; sharp corners without a true value are recognised | M9 |
| AN-19 | Results as design checks | "Highest stress below 100 MPa". Says "not tested" instead of starting a test | M9 |
| AN-20 | Report | Settings, mesh, checks, uncertainty and limits, as page and JSON | M9 |
| AN-21 | More kinds | Contact, permanent bending, impact, fatigue, flow with heat | Later |

## AI and automation (AI)

| ID | Feature | Definition | Milestone |
|---|---|---|---|
| AI-01 | Command schemas | Machine-readable definition of every command | M1 |
| AI-02 | Command line | Run scripts, convert, measure, profile, without a window | M1 |
| AI-03 | MCP server | Tools listed in PLAN.md section 7 | M2 |
| AI-04 | Geometry queries | Find faces and edges by conditions, returning stable names | M2 |
| AI-05 | Offscreen rendering | Images from chosen angles, with optional labels and dimensions | M2 |
| AI-06 | Dry run | Validate and preview a batch without applying it | M2 |
| AI-07 | Permissions | Allowed folders; read-only, ask-first or automatic mode | M2 |
| AI-08 | AI evaluation set | Fixed prompts judged by design checks | M2 |
| AI-09 | Live connection | AI works on the model open in the GUI, with changes highlighted | M3 |
| AI-12 | Standards check for AI | `check_standards` tool; AI can fix problems but not release | M5 |
| AI-10 | Chat panel | Optional download; any provider, and complete with a free local model | M7 |
| AI-11 | Python API | Optional download; generated from the schemas | M7 |

## Performance visibility (PF)

Details in [PERFORMANCE.md](PERFORMANCE.md).

| ID | Feature | Definition | Milestone |
|---|---|---|---|
| PF-01 | Always-on recorder | Timings and memory from every subsystem, in all builds | M1 |
| PF-02 | Performance report | `vulcano profile` writes a self-contained HTML heatmap and a trace file | M1 |
| PF-03 | CI heatmaps | Speed, memory and size across recent commits | M1 |
| PF-04 | AI access | `get_performance` tool | M2 |
| PF-05 | Feature heatmap | Feature tree coloured by time or memory | M3.1 |
| PF-06 | Activity heatmap | Subsystems against time, live | M3.1 |
| PF-07 | Model heatmap | Faces of the 3D model coloured by cost | M3.1 |
| PF-08 | Advice | Plain-language hints, such as "modelled threads use 70% of rebuild time" | M7 |
| PF-09 | Reaction | How long the window took to answer each kind of action, and how often | M3.1 |

## After version 1.0

In rough order: ASME drawing profile, sheet metal, tolerance stack-up analysis, plugin API, more kinds of analysis (AN-21), CAM, surfacing, mesh editing,
macOS and ARM64.
