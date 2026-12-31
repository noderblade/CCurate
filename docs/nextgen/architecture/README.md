# CCurate · Architecture decisions and C design 02

**31 December 2026** · [Approved UX 03](../README.md) · [Requirements](../Requirements.md) · C11 · Linux first · Windows and macOS required

**Status — A through E accepted with amendments.** UX 03 remains approved. The 4 KiB aligned index is selected. All previous-program compatibility is removed from scope. Speed and size figures are tuning targets. This revision is documentation only. The existing program on this branch still contains the original build and storage code. No platform exception has been granted.

## Current review before implementation

1. [Exact comparisons and years of edits](Exactness.md) explains holes, key changes, missing evidence, the slow reference path and the finite model checks.
2. [C11 modules and contracts](Code.md) describes the source tree, header boundaries, threading, lifetimes and event sequences.
3. [Coding conventions and build](Engineering.md) proposes GNU Make as a single build definition and describes the CMake alternative, test matrix and safety rules.

## Accepted direction

| Decision | Selected direction | Cost or reason to revisit |
|---|---|---|
| A · Storage | Build a dedicated, ordered C catalog for each source and share a small checked file container with the project and archive. Use positional reads, 4 KiB digest pages and independent name blocks. | We own format evolution, interruption recovery and testing. Compare with a compact LMDB baseline before freezing it. |
| B · Updates | Immediately replace current facts through a bounded change index. Seal dirty catalogs and complete explicit purges by rebuilding clean data. | Sealing can take time and an extra catalog's worth of space. Show the estimate and progress. One closed file remains portable. |
| C · Dependencies | Keep OpenSSL EVP. Add libzstd directly for small independent blocks when useful. Exclude SQLite and all old-format support from the entire nextgen product. | A reader must understand every required codec. The alternative is a raw-only new format, estimated at about 0.27 GiB more per 17M files for the mixed-name example. |
| D · Desktop | Qualify GTK 4 with an application-owned workspace in C against Raven and approved screenshots. Keep Raven intact until the gate passes. Ship one GUI. | GTK has a larger distribution footprint. On Windows and macOS, qualifying native assistive access can add a Rust-built third-party component. All application modules stay in C. |
| E · Platform contract | Restore the entire internal workspace, floating groups and logical sizes. Let the Wayland compositor place top-level windows. Retain all Linux behavior and report unresolved platform differences individually. | Exact desktop coordinates are outside normal Wayland client control. File integrity, accessible controls and cross-window moves remain required. |

Build tooling and detailed C interfaces are still proposals. Performance figures guide trade-offs. Correctness, completeness, durability and platform commitments remain mandatory.

## Why these choices fit this application

Most time in a project is spent looking up a folder, a name, a digest or its origins, and asking how much a decision changes the result. A rebuild can sort data once to give these operations a predictable route. A path is an occurrence. Identical nonempty bytes on one disk share one digest. Across disks they share a comparison result. A placement is a separate user decision.

| Question | Proposed result | Strength of evidence |
|---|---|---|
| How large is one catalog with 17M different files? | **2.479 GiB** at 32-byte names stored raw, **2.213 GiB** with the mixed synthetic name sample. Each includes the proposed lookup tables and ordinary timestamps. | Byte model plus a measured name compression ratio. Extended metadata, exceptional records, active updates and workspace are extra. |
| What does a digest probe read? | In the tested workload, one aligned page versus 1.30 and 1.83 page touches on average. The aligned content table uses about 18.5 MiB more than packed records before routing. | Synthetic file reads with precomputed addresses. A first page of full paths requires additional reads. |
| What do ten project catalogs add? | At 170M disjoint groups, roughly **228 MiB** of membership and rank data, plus partition directories, integrity and requested views. | Formula. The comparison can be rebuilt without drives. It stores no second global copy of 170M digests. |
| Can the UI match the reference? | Own the layout, controls, chart geometry and typography. Test real docking and accessibility before moving the rest of the UI. | Review of pinned source and upstream APIs. No candidate has passed a live visual test yet. |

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
| [Desktop](Desktop.md) | Raven evidence, GTK trade-offs, multi-window behavior, visual fidelity and native tests |
| [Recovery](Recovery.md) | Source truth, approvals, writes, interruption, purging and recovery without the project |
| [Acceptance](Acceptance.md) | Requirements coverage, performance targets, platform blockers and conditions for revisiting any decision |

**Next decision.** Review the C boundaries, ownership model, exact comparison contract and build choice. Summarize the agreed direction before any application implementation. Technical validation still precedes a permanent file-format freeze.
