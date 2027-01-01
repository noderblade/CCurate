# CCurate · Approved architecture and engineering decisions

**31 December 2026** · [Approved UX 03](../README.md) · [Requirements](../Requirements.md) · C11 · Linux first · Windows and macOS required

**Decision record.** UX 03 and decisions A–H were accepted on 31 December 2026. Built-in backup (I) is outside scope. The 4 KiB aligned index is selected. Performance figures guide optimization. The [implementation plan](../Implementation.md) maps the original milestones to the code.

**Current implementation.** See [Status](../Status.md) for functionality and remaining work, [Catalog measurements](../CatalogMeasurements.md) for runs against the engine, and the [catalog](../../../engine/catalog/FORMAT.md) and [project](../../../engine/project/FORMAT.md) descriptions for the actual serialized layouts. The design documents preserve the rationale, optional accelerators, alternatives and acceptance requirements. Proposed record widths, an append-only update layer and a rank-vector index remain design options. The live catalog writer uses checked replacement files, including fast paths for identical data. The comparison engine uses direct lookups, an ordered full-key merge and bounded caches.

## Approved design references

1. [Exact comparisons and years of edits](Exactness.md) covers holes, changed keys, incomplete evidence, exact fallback and finite model checks.
2. [C11 modules and contracts](Code.md) covers dependencies, threading, lifetimes and event sequences.
3. [Engineering conventions](Engineering.md) specifies GNU Make, the `make all` entry point and kernel-style identifiers.
4. [Database verification](Recovery.md#database-self-verification) specifies fast checks at open, checks during use and an explicit full check.

## Accepted direction

| Decision | Selected direction | Cost or reason to revisit |
|---|---|---|
| A · Storage | Build a dedicated, ordered C catalog for each source and share a small checked file container with the project and archive. Use positional reads, 4 KiB digest pages and independent name blocks. | We own format evolution, interruption recovery and testing. Compare with a compact LMDB baseline before freezing it. |
| B · Updates | Immediately replace current facts through a bounded change index. Seal dirty catalogs and complete explicit purges by rebuilding clean data. | Sealing can take time and an extra catalog's worth of space. Show the estimate and progress. One closed file remains portable. |
| C · Dependencies | Keep OpenSSL EVP. Add libzstd directly for small independent blocks when useful. Exclude SQLite and all old-format support from the entire nextgen product. | A reader must understand every required codec. The alternative is a raw-only new format, estimated at about 0.27 GiB more per 17M files for the mixed-name example. |
| D · Desktop | Use GTK 4 with an application-owned workspace in C. Qualify against the approved screenshots. The earlier Raven implementation is available in Git history only. | GTK has a larger distribution footprint. On Windows and macOS, qualifying native assistive access can add a Rust-built third-party component. All application modules stay in C. |
| E · Platform contract | Restore the entire internal workspace, floating groups and logical sizes. Let the Wayland compositor place top-level windows. Retain all Linux behavior and report unresolved platform differences individually. | Exact desktop coordinates are outside normal Wayland client control. File integrity, accessible controls and cross-window moves remain required. |
| F · Build | One GNU Make graph. Plain `make` and `make all` perform the same complete native build. | Keep test, benchmark, package and install operations independently callable. |
| G · C11 | A shared modular C engine, toolkit-free workspace state, explicit ownership and narrow headers. All first-party identifiers use underscores, including type tags. | No mixed-case first-party identifiers. Keep ABI names from external libraries intact. |
| H · Comparisons | Direct exact lookups and a full ordered merge are authoritative. Membership vectors are disposable accelerators. | Never store bitmap positions in approvals. Invalidate affected ranges for all sources after changes. |
| I · Declined | Users own their backups. No built-in project backup or automatic copying of exposed content. | Preserve source exposure analysis, transaction recovery and explicit archive restore. |

**Additional requirements.** Verify every database role under SYS-07. Enforce shared writer and scan interlocks in the engine across GUI and CLI processes. Correctness, completeness, durability and platform commitments remain mandatory.

## Design estimates and original trade-offs

Most time in a project is spent looking up a folder, a name, a digest or its origins, and asking how much a decision changes the result. A rebuild can sort data once to give these operations a predictable route. A path is an occurrence. Identical nonempty bytes on one disk share one digest. Across disks they share a comparison result. A placement is a separate user decision.

| Question | Proposed result | Strength of evidence |
|---|---|---|
| How large is one catalog with 17M different files? | **2.479 GiB** at 32-byte names stored raw, **2.213 GiB** with the mixed synthetic name sample. Each includes the proposed lookup tables and ordinary timestamps. | Byte model plus a measured name compression ratio. Extended metadata, exceptional records, active updates and workspace are extra. |
| What does a digest probe read? | In the tested workload, one aligned page versus 1.30 and 1.83 page touches on average. The aligned content table uses about 18.5 MiB more than packed records before routing. | Synthetic file reads with precomputed addresses. A first page of full paths requires additional reads. |
| What do ten project catalogs add? | At 170M disjoint groups, roughly **228 MiB** of membership and rank data, plus partition directories, integrity and requested views. | Formula. The comparison can be rebuilt without drives. It stores no second global copy of 170M digests. |
| Can the UI match the reference? | Own the layout, controls, chart geometry and typography. Test real docking and accessibility before moving the rest of the UI. | The initial review compared pinned source and upstream APIs. See [desktop evidence](../Status.md) for GTK exercises. |

## Ownership and data flow

| Object | Owns | Lifetime and restrictions |
|---|---|---|
| One source catalog per selected root | UUID, label, comment, root context, exclusions, current inventory, exact names, metadata and verification coverage | User-selected path. No source marker. Closed file travels alone. Multiple projects may reference it. |
| Project | Catalog references, goals, decisions, saved searches, collections, layout, one virtual output, approval and unfinished jobs | Local and portable. Holds the intended outcome even if every drive is disconnected. |
| Derived data | Exact comparisons, accelerated filters, sort runs, chart summaries and current manual findings | Rebuildable under revision checks. Manual analysis results can become unavailable until the user runs them again. No automatic recomputation of either manual tool. |
| Destination record | Required origins, approved output, actual supplier or existing-file reuse, checks, placement events and audit results | Created under the chosen archive root only after Start copy. Sufficient for independent browsing, export, audit and restore. |

**Example.** A and B have the same photo under different names. The user picks A's name and metadata. B is connected. Planning adds one set of bytes. Approval freezes both origins. Execution rechecks B, rereads the output and records B as the supplier. If A has changed, its catalog is corrected. The existing approval can still be met by eligible B. If no eligible original remains, pause that placement. A new name, different bytes or changed output metadata needs a fresh decision.

## Reading guide

| Section | What to challenge |
|---|---|
| [Storage](Storage.md) | Byte layout, lookup routes, ten-source comparisons, missing evidence, mutation, compression and alternatives |
| [Measurements](Measurements.md) | Reproducible model, raw probes, transfer cost, compression experiment and limits of each claim |
| [Application](Application.md) | C module boundaries, dependency choices, threading, UI and CLI parity, analysis, planning, packaging and clean format boundaries |
| [Desktop](Desktop.md) | GTK workspace, historical toolkit comparison, multi-window behavior, visual fidelity and native tests |
| [Recovery](Recovery.md) | Source truth, approvals, writes, interruption, purging and recovery without the project |
| [Acceptance](Acceptance.md) | Requirements coverage, performance targets, platform blockers and conditions for revisiting any decision |

**Delivery.** The [implementation plan](../Implementation.md) groups the work into independently testable stages. Routine integration requires no stage-by-stage owner sign-off. Escalate a proposed change to scope or guarantees before adopting it.
