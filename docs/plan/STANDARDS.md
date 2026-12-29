# Technical correctness and standards

This is the project's first priority. A wrong drawing that looks right is worse than no drawing.

## 1. What we promise

| We promise | We do not promise |
|---|---|
| Released drawings follow our implemented rules for the stated standards and editions | "ISO certified" software or drawings; the ISO standards here are not product certificates |
| Every rule names its standard, edition and clause | That a tolerance or datum is the *right* choice for the part's function |
| Problems are shown and block release | That a legal or safety requirement is met |

Software can check how a design is documented. Whether the design itself is suitable remains the responsibility of a
qualified person. The program says so in every conformity report.

**Status of this document:** I confirmed editions and scopes from public catalogues and searches. I have **not** read the
standards themselves, which are paid documents. Every rule below must be checked against the official text
before it is implemented.

## 2. Main decisions

1. **ISO is the only profile in version 1.0** (decided). ASME follows later as a complete second profile. The two use many
   of the same symbols with different meanings, for example in how size limits form, so one document never mixes them.
2. **The profile and editions are stored in each document.** A drawing made under one edition keeps it until someone
   chooses to upgrade.
3. **The 3D model is the only source of dimensions and tolerances.** The drawing displays them. A dimension's value can't
   be typed over with a false one.
4. **Correct by default.** Line widths, lettering, symbols and layouts come from the standards pack, not from user styling.
5. **Release is a gate.** A drawing with open errors stays marked as a draft.
6. **Only a person can release.** AI and scripts can prepare and check drawings, never approve them.

### Why editions matter: an example from last month

Many title blocks say "ISO 2768-mK". Both parts behind that note are now withdrawn: Part 2 in 2021, replaced by ISO 22081:2021,
and Part 1 on 9 November 2026, replaced by **ISO 2768:2026**. Secondary sources say the new edition covers sizes but no longer
distances such as hole spacings. A program with the old note built in would now produce outdated drawings.

## 3. How correctness is enforced

| Level | Meaning | Examples |
|---|---|---|
| **A. Built in** | The program cannot draw it wrongly | Line types and widths, lettering, sheet frames, projection symbol, view alignment, thread representation, symbol shapes |
| **B. Checked** | Found automatically; blocks release | See below |
| **C. Confirmed by a person** | Needs engineering judgement; signed in a checklist | Functional datums, suitable fits, material, manufacturability |

**Level B checks**

| Area | Checks |
|---|---|
| Dimensions | Every feature is fully defined; none dimensioned twice; none lost after a model change; displayed rounding does not hide the real value |
| Tolerances | Every dimension has its own or a general tolerance; valid fit codes; valid symbol combinations; every datum used is defined |
| Views | Enough views to define the part; standard scale; no overlapping text or lines through text |
| Title block | Mandatory fields filled; projection symbol, scale, units and general tolerance standard stated |
| Parts list | Item numbers, quantities and parts list match the assembly |
| Model | Passes the 3D checks below and is not out of date |
| Standards | No withdrawn edition used without a warning |

"Fully defined" can be tested reliably for common machined shapes. For freeform or unusual parts the program will say it
cannot decide and ask the user to confirm, rather than guess.

### Release states

`Draft` → `Checked` (no level B errors) → `Released` (level C signed by a named person)

- Drafts are exported with a clear "DRAFT" mark.
- An exception needs a written reason. The drawing can still be released, but its report lists the exception and no longer
  states full conformity.
- A released revision is frozen. Changes create a new revision with a change record.
- The **conformity report** (PDF and JSON) lists the rules, editions, results, exceptions and people.

## 4. Correct 3D models

| Check | When |
|---|---|
| Solid is closed, correctly oriented and does not intersect itself | After every feature |
| No tiny edges, sliver faces or gaps beyond tolerance | After every feature |
| Sketches fully constrained; no broken references; nothing out of date | Before release |
| Units explicit everywhere | Always |
| Threads, clearance holes and fits match standard sizes; others are marked as special | When created |
| Part number, name, material and revision present | Before release |
| Exported file read back and compared: volume, area, centre of mass, size | On every STEP export |

- **Reference standards:** ISO 10303-42 and -242 for the geometry and exchange format, ISO 10303-59 for product data quality, ISO 16792
  for annotations on 3D models. The quality criteria and limits need the official text.
- **STEP:** write validation properties so the receiving program can also check the result. CI tests AP242 files with NIST's free
  STEP File Analyzer, which checks them against the CAx-IF recommended practices. NIST notes that it does not cover every aspect.
- **STL has no units.** The program warns about this and recommends 3MF, now ISO/IEC 25422:2025.
- **Meshes** made for printing are approximations; the deviation used is always shown.
- **Meshes for analysis** (M8) are separate ones, with limits for their quality from a named source. Values of materials (M9) are typed in or come
  with a source. A calculated test is no approval, and says so.

## 5. Standards for version 1.0

Checked 2026-12-28. "Confirmed" is the year ISO last reviewed the edition and kept it.

### Drawing presentation

| Topic | Standard | Status |
|---|---|---|
| General principles | ISO 128-1:2020 | Confirmed 2026 |
| Lines | ISO 128-2:2022 | Listed as current |
| Views, sections, cuts | ISO 128-3:2022 | Listed as current |
| Orthographic projection | ISO 5456-2:1996 | Confirmed 2025 |
| Sheet sizes and layout | ISO 5457:1999 + Amd 1:2010 | Confirmed 2021 |
| Scales | ISO 5455:1979 | Listed as current |
| Lettering | ISO 3098-1:2015 | **To verify** |
| Title block | ISO 7200:2004 | Confirmed 2025 |
| Dimensions | ISO 129-1:2018 + Amd 1:2020 | Confirmed 2023 |
| Threads on drawings | ISO 6410-1:1993 | Confirmed 2024 |
| Item references | ISO 6433:2012 | Listed as current |
| Parts lists | ISO 7573:2008 | Confirmed 2023 |
| Weld symbols | ISO 2553:2019 | Current; revision in progress |

### Tolerances and surfaces (ISO GPS)

| Topic | Standard | Status |
|---|---|---|
| Fundamental rules | ISO 8015:2011 | Confirmed 2021 |
| Linear sizes | ISO 14405-1:2025 | New in August 2025 |
| Distances and other dimensions | ISO 14405-2 | **To verify** edition |
| Geometrical tolerances | ISO 1101:2017 | Confirmed 2022 |
| Datums | ISO 5459:2024 | New in October 2024 |
| Limits and fits | ISO 286-1:2010 | Confirmed 2026; ISO 286-2 **to verify** |
| General tolerances, sizes | ISO 2768:2026 | New in November 2026 (secondary sources) |
| General tolerances, geometry | ISO 22081:2021 | Replaced ISO 2768-2 |
| Surface texture | ISO 21920-1:2021 | Replaced ISO 1302; marked for revision |
| Undefined edges | ISO 13715:2017 | Confirmed 2024 |
| Position, profile, material conditions | ISO 5458, 1660, 2692 | **To verify** editions |

### Models, parts and exchange

| Topic | Standard | Status |
|---|---|---|
| STEP | ISO 10303-242:2025 | New in August 2025; marked for revision |
| Annotated 3D models | ISO 16792:2021 | Current; marked for revision |
| 3MF | ISO/IEC 25422:2025 | New in June 2025 |
| Thread tolerances | ISO 965-1:2026 | New in April 2026 |
| Thread sizes and profile | ISO 261, ISO 68-1 | **To verify** editions |
| Clearance holes | ISO 273:1979 | Confirmed 2024 |
| Archive PDF | ISO 19005 (PDF/A) | **To verify** which part to use |

European countries publish many of these as EN ISO standards with their own dates, such as EN ISO 13715:2019 for ISO 13715:2017.
The program shows both names.

### ASME profile, after version 1.0

Y14.5-2018 (R2024) dimensioning and tolerancing, Y14.100-2017 practices, Y14.1-2020 sheets, Y14.3-2012 views,
Y14.34-2013 lists, Y14.35-2025 revisions, Y14.36-2018 surface texture, Y14.41-2026 digital definition. Y14.2 (lines) and Y14.6 (threads) still need checking.

## 6. Standards packs

All standard-specific data lives in versioned packs, separate from the program code:

```
standards/iso/
  pack.json        pack version, date, list of standards and editions
  lines.json       types and widths        <- standard, edition, clause
  sheets.json      sizes, frames
  symbols/         drawn by us, checked against the standard
  sizes/           threads, clearance holes, fits, fasteners
  rules/           checks, each with an ID, clause and test
```

Every rule has an entry like this:

| Rule | Source | Level | Test | Checked by |
|---|---|---|---|---|
| `ISO-DIM-004` one dimension per feature | ISO 129-1:2018, clause to be filled in | B | `dim_duplicate_*` | name, date |

A rule without a clause, a test and a reviewer cannot be switched on for releases.

**Keeping current:** check all editions every three months and before each release. An edition change opens a task, produces a new
pack, and gives users an upgrade assistant that shows what would change. Existing drawings are not altered.

## 7. Copyright

ISO's terms prohibit copying its content, in whole or part, without written permission, and an open-source licence does not change that.

- We write rules in our own words and cite clause numbers. No text or figures from the standards go in the repository.
- **Tables of values** (fits, threads, fasteners) are the open question. FreeCAD's Fasteners add-on distributes ISO
  dimensions under the LGPL, but that is a precedent, not permission.
- **Action before any table is published:** ask ISO or the national standards body in writing, and take legal advice if the answer is unclear.
- **Fallback:** ship the program without the disputed tables and let users enter values from their own copy.
- Values are never approximated. Fit tables are rounded and the current edition reportedly dropped the formulas, so calculated values
  could differ from the official ones.

## 8. Proof that it works

1. **Rule tests:** each rule has at least one correct example and one that must fail.
2. **Reference drawings:** about 20 parts and 5 assemblies, reviewed line by line by a qualified drafting professional, then
   compared automatically in CI.
3. **Independent geometry check:** drawing views are compared with measurements taken directly from the 3D model.
4. **Print check:** exported PDFs are measured to confirm true scale and line widths.
5. **Outside review** before version 1.0, ideally by a technical school, a workshop and a standards committee member.
6. **Error policy:** a bug that can produce a wrong dimension, tolerance or symbol is a release blocker. Affected versions are
   announced so users can recheck their drawings.

## 9. What this needs from people

- **The standards themselves: available later.** Until then, rules stay "unverified" and no drawing can be marked checked or released
  (see PLAN.md section 11). About 25 documents. One is listed at CHF 204, so the full set probably costs thousands of francs. **The
  project doesn't buy them.** Libraries, universities and national bodies may offer free reading. Without that, drawings stay "experimental".
- **A qualified reviewer: available.** Still to agree: experience with ISO GPS tolerancing, how much time they can give, and whether their name
  may appear in rule records. Their review cannot be replaced by software or AI.

## Sources

ISO catalogue details came from search results, because ISO's site blocks automated reading. Links are for manual checking.

[ISO 128-1](https://www.iso.org/standard/65296.html) · [ISO 128-2](https://www.iso.org/standard/83355.html) ·
[ISO 128-3](https://www.iso.org/standard/83356.html) · [ISO 5456-2](https://www.iso.org/standard/11502.html) ·
[ISO 5457](https://www.iso.org/standard/29017.html) · [ISO 5455](https://www.iso.org/standard/11500.html) ·
[ISO 7200](https://www.iso.org/standard/35446.html) · [ISO 129-1](https://www.iso.org/standard/64007.html) ·
[ISO 6410-1](https://www.iso.org/standard/12750.html) · [ISO 6433](https://www.iso.org/standard/51527.html) ·
[ISO 7573](https://www.iso.org/standard/43883.html) · [ISO 2553](https://www.iso.org/standard/72740.html) ·
[ISO 8015](https://www.iso.org/standard/55979.html) · [ISO 14405-1](https://www.iso.org/standard/80703.html) ·
[ISO 1101](https://www.iso.org/standard/66777.html) · [ISO 5459](https://www.iso.org/standard/87855.html) ·
[ISO 286-1](https://www.iso.org/standard/45975.html) · [ISO 21920-1](https://www.iso.org/standard/72196.html) ·
[ISO 13715](https://www.iso.org/standard/61328.html) · [ISO 10303-242](https://www.iso.org/standard/84300.html) ·
[ISO 16792](https://www.iso.org/standard/73871.html) · [ISO/IEC 25422](https://www.iso.org/standard/90283.html) ·
[ISO 965-1](https://www.iso.org/standard/87889.html) · [ISO 273](https://www.iso.org/standard/4183.html)

ISO 2768:2026: [catalogue entry](https://standards.iteh.ai/catalog/standards/iso/0c8e062e-4aa9-48d5-a245-94ade8dfd018/iso-2768-2026) ·
[explanation of the change](https://rhenar.com/blog/iso-2768-2026-general-tolerances-iso-22081)

ASME: [Y14.5](https://webstore.ansi.org/standards/asme/asmey142018r2024) · [Y14.41](https://webstore.ansi.org/standards/asme/asmey14412026) ·
[Y14.100](https://webstore.ansi.org/standards/asme/asmey141002017)

[ISO copyright](https://www.iso.org/copyright.html) · [NIST STEP File Analyzer](https://github.com/usnistgov/SFA) ·
[ISO 10303-59 background](https://www.iso.org/standard/43436.html)
