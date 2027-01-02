# Linux desktop implementation checklist

This checklist tracks the January follow-up on `nextgen`. The [acceptance
register](Closeout.md) still governs the full product. A check here covers
the named route. It does not certify every action, device or platform in a
larger requirement. Hardware qualification is separate.

## Desktop defects

| # | Result | Regression evidence |
| --- | --- | --- |
| 1 | Keep visible only uses the viewport, including a partially visible row. Buffered rows outside it are excluded. | `tests/selection_ui.h` |
| 2 | Recompute hidden marks on scroll and distinguish exceptions to a whole selection. | `tests/selection_ui.h`, `tests/review_reply.h` |
| 3 | Resolve menu, Space and command actions on the current visible row. Following inspectors update, pinned ones stay put. | `tests/actions_ui.h` |
| 4 | Reset widths in place while preserving draft text, focus and table identity. | `tests/actions_ui.h` |
| 5 | Display escaped native names unambiguously in manual findings, plans, simulations and previews. Links retain raw bytes. | `tests/review_paths_ui.h` |
| 6 | Review conflicting placements with their full old and new names, then correct the destination without writing a source. | `tests/review_reply.h`, `tests/review_paths_ui.h` |
| 7 | Release restore handles when closing an archive. Undo restores the view without reviving the permission to write. | `tests/archive_lifecycle.h` |
| 8 | Keep archive reads independent and retain new-content paths in indexed comparisons. | `tests/archive_lifecycle.py`, `tests/maintenance_reply.h` |
| 9 | Count empty files in the scoped Usage report preview. | `tests/review_paths_ui.h`, `tests/report.py` |
| 10 | Edit eight original ranking priorities, reject duplicates and restore the chosen order. | `tests/origins_ui.h`, `tests/preferred.py` |
| 11 | Show verified copy distributions above 128 catalogs, preserve the scope of each new matrix and disclose missing catalogs. | `tests/wide_comparison.h`, `tests/session.c` |

## Desktop verification

| # | Automated coverage | Remaining qualification |
| --- | --- | --- |
| 12 | Resolve every registered keyboard default and saved remap, including commands initially without bindings. | Exercise every action in every applicable editor and transient menu. |
| 13 | Match F2 and F9 entries and exact command names. Check the five removal scopes and route row actions by mouse and keyboard. | Complete a pointer and keyboard walkthrough of the remaining context combinations. |
| 14 | Test Escape, focus return, keyboard navigation, stale rows and pinned inspectors. | Verify assistive input and platform focus policies. |
| 15 | Restore independent groups, move and lock tabs, split, merge and undo. Use `tests/wayland.sh` for native backend docking. | Multi-monitor, mixed DPI and display removal. |
| 16 | Exercise the file pane at 100%, 150%, 200% and 400% on 1280 × 800 and 1920 × 1200 virtual displays. | Inspect all dialogs across real display configurations. |
| 17 | Check theme contrast, control descriptions, focus and the GTK test accessibility backend. | Screen reader and non-color usability with real users. |
| 18 | Check source and plan scopes, groups, drill-down, history, depth, both chart forms, menus, cancellation by button and Escape, and scrolling across 460 rows. | [Paired timings](CatalogMeasurements.md) cover one virtual display. Real display latency remains unmeasured. |
| 19 | Exercise JPEG, PNG and PDF paths including missing optional loaders, isolated helpers and failure diagnostics. | Verify installed codecs and viewers on each target distribution. |
| 20 | Exercise virtual lists, large mark sets, stale results and scrolling in both directions. | Check physical high-resolution scrolling under load. |
| 21 | Exercise rejected destination checks, copy interruption, resume, pending supplier reasons and ledger reconciliation. | Physical remount, media removal and loss of power. |
| 22 | Compare shared-engine values with public CLI rows, reports, typed records and archive evidence. | Cross-check every remaining GUI and CLI refusal message in context. |
| 23 | Script exploration, marking, planning, review, copy and verification in temporary projects. | An unassisted operator walkthrough is still required for usability evidence. |

The primary suites are `tests/desktop_jobs.py`, `tests/next_gui_e2e.py`,
`tests/wide_comparison.py`, `tests/media.py` and `tests/session.c`. Test
projects are disposable. Do not aim them at an existing collection.

## Engine, scale and delivery

| # | Implementation | Evidence and limits |
| --- | --- | --- |
| 24 | Use typed GTK results and owned indexes for internal data. Keep the public CLI wire format. | `tests/session.c`, `tests/usage_index.h`. The separate reader and media processes still have defined wire protocols. |
| 25 | Preserve raw paths, counts, conflict sides and revision in batch, placement, edit, replacement and target reviews. | `tests/review_reply.h`, `tests/placements_reply.h`. A successful preflight still requires the same pinned directory to start. |
| 26 | Bind progress pages to the project revision and checkpoint or ledger identity. | `tests/job_history.h`, `tests/interruption.py`. Local progress remains advisory. |
| 27 | Use typed archive review, restore, verification, schedule, inventory and comparison results. | `tests/maintenance_reply.h`, `tests/archive_lifecycle.h`. A read or failed review grants no write permission. |
| 28 | Use typed report samples, manual scopes and loss summaries. Keep the full loss result in a private stream and validate helper findings without changing saved offsets. | `tests/review_paths.py`, `tests/manual_resume.h`, `tests/exposure.py`. |
| 29 | Use temporary storage for deep original rankings. Keep the nearer end of the ranking, and order only the requested window plus tie neighbors. | `tests/rank_window.py` checks 10,311 aliases. More varied large metadata and repeated-open workloads remain useful. |
| 30 | Extend structural extraction to additional image and audio fields within the existing sampling budget. | [Field coverage](Refresh.md), `tests/formats.py`. A new observation requires a new read of previously indexed files. |
| 31 | Separate first activation, repeat tab switches, chart preparation, redraw, Stop acknowledgement and worker completion. | [Measurements](CatalogMeasurements.md). Synthetic timings depend on scheduling and filesystem cache state. |
| 32 | Stage an installation in a prefix containing a space. Verify runtime dependencies, launcher, font, desktop entry and MIME registration. Test the relocated bundle separately. | `make check-install`, `tests/linux_bundle.sh`. Native distribution and ABI coverage remains separate. |

## Repeat the additional Linux checks

Run the [ordinary suites](Closeout.md#running-the-checks) first. Use a single
test process at a time for scan and manual admission tests. A real scan has
priority over manual work, including a manual test launched by a different
process under the same user.

~~~sh
make -j4 all out/desktop-jobs out/catalog-scale
xvfb-run -a -s '-screen 0 1600x900x24' make check-desktop
CC_WORKSPACE_ROWS=4097 CC_WORKSPACE_PROBES=1 CC_TEST_ACCESSIBILITY=1 \
    xvfb-run -a -s '-screen 0 1600x900x24' python3 tests/desktop_jobs.py out --workspace-only
make package
xvfb-run -a bash tests/linux_bundle.sh dist/ccurate-Linux-*.tar.gz
~~~

For the opt-in paired timing test, use a temporary filesystem that supports
a 256 GiB sparse file. The scan is stopped after the chart and switch samples.
The test checks the approved plan and complete comparison again afterward.

~~~sh
CC_WORKSPACE_ROWS=1700000 CC_WORKSPACE_PROBES=1 CC_WORKSPACE_METER=1 \
    CC_WORKSPACE_PROFILE=1 CC_DESKTOP_TIMEOUT=600 \
    xvfb-run -a -s '-screen 0 1600x900x24' python3 tests/desktop_jobs.py out --workspace-only
~~~
