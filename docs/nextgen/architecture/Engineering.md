# Engineering conventions and build choices

[Architecture 02](README.md) · [C boundaries](Code.md) · [Membership correctness](Exactness.md)

## Build recommendation

**GNU Make is sufficient** with the proposed compiler families and prebuilt dependencies. I recommend a single hand-written GNU Make build for nextgen, subject to owner review. Keep it small by agreeing on a supported build environment rather than attempting to auto-detect every host. No second parallel CMake definition. Application behavior, tests and package contents stay the same whichever tool wins.

| Question | GNU Make | CMake |
|---|---|---|
| What must a developer install? | GNU Make, shell, toolchain, pkg-config or pkgconf and development packages | CMake, generator backend, toolchain and development packages. Generating Makefiles still requires CMake at configure time. |
| Why it fits | Explicit C compilation, one source list per module and GCC-compatible flags on the selected targets | Strong target-level usage requirements, established CTest workflows and more generator options |
| What we own | Configuration fingerprints, dependency discovery, test runner, resource rules and convenience targets | Correct platform separation, target definitions, package assembly and clean, shared test dependencies |
| Main drawback | Toolchain and shell conventions must be explicit, particularly Windows and macOS | Existing Linux and Windows graphs duplicate target membership. Adopting it would still require redesign. |
| Revisit when | A native Visual Studio generator or a much broader compiler matrix becomes a product requirement | If retaining current CI tooling offers more value than reducing build prerequisites |

CMake is a build tool, so removing it alone saves no application runtime footprint. Replacing the packaged GUI stack has far more impact there. The proposed Make option relies on GTK and other libraries already being installed or supplied through verified build packages. Dependencies can use their own upstream build tools. A reference Raven comparison may use an existing build separately. Do not keep a second production graph for it.

### Evidence in the current tree

- The [root configuration](https://github.com/noderblade/CCurate/blob/c52b2fbab3d4fa7cd3d453fc1eabaeb8faae258c/CMakeLists.txt) selects Windows separately and otherwise pulls in Linux-specific files. A macOS build needs real Darwin adapters. Repeated compilation lists for tests can diverge from the application.
- The [Windows build](https://github.com/noderblade/CCurate/blob/c52b2fbab3d4fa7cd3d453fc1eabaeb8faae258c/cmake/Windows.cmake) uses MinGW and resources. The [CI file](https://github.com/noderblade/CCurate/blob/c52b2fbab3d4fa7cd3d453fc1eabaeb8faae258c/.github/workflows/build.yml) uses Ninja and CMake. Current [Linux tests](https://github.com/noderblade/CCurate/blob/c52b2fbab3d4fa7cd3d453fc1eabaeb8faae258c/tests/run_linux.py) call CTest. A Make-only decision includes retiring those invocations in nextgen.
- [Windows packaging](https://github.com/noderblade/CCurate/blob/c52b2fbab3d4fa7cd3d453fc1eabaeb8faae258c/scripts/package_windows.py) currently stages Vulkan resources. Qualify GTK themes, font resources, schemas, renderers, loaders and DLLs actually used. Do not blindly retain old runtime bundles.
- A case-sensitive literal search for `sqlite3` in the tracked program baseline found 16 C translation units in `src` and 32 Python tests in `tests`. A shared header also exposes the dependency. Replacing one data file or linker flag is insufficient. None of those old-format test dependencies belong in nextgen.

### One graph with three platform descriptions

| Build host | Proposed tools | Native verification |
|---|---|---|
| Linux, primary | GNU Make, GCC and Clang, POSIX shell, pkg-config or pkgconf | Real Wayland and X11, packaged GUI including software rendering, headless CLI and Linux-specific storage tests |
| macOS | Apple Clang and SDK, GNU Make via `gmake` when needed, pkgconf | Native arm64 build, application bundle, paths, shortcuts, signing workflow, helper location, VoiceOver and durability. Check x86-64 where supported. |
| Windows | MSYS2 UCRT64 shell, GNU Make, native UCRT64 GCC, ar, pkgconf, windres | Native executables and resources. Test launches on a clean Windows installation without MSYS2 or developer tools. Check Unicode paths and process containment. |

Use one root `Makefile` for public targets, a single explicit list of sources grouped by module, common rules and short `linux.mk`, `windows.mk` and `macos.mk` fragments under `build-aux/`. Supply a target OS and architecture when cross-compiling. Never infer target behavior solely from the machine running Make. Do not fetch code in a recipe. Do not silently disable features when a prerequisite is missing.

- Place artifacts under `out/<target>/<arch>/<compiler>/<profile>/<features>/`. Mirror source subdirectories so different files named `main.c` or `metadata.c` cannot collide. Distinguish debug, release and sanitizer objects.
- Generate compiler dependency files alongside objects with `-MMD -MP`. Regenerate on changes to compiler, sysroot, flags, feature set, dependency versions or link options. A configuration stamp changes only when its content changes. Emit per-configuration headers and asset prerequisites before parallel compilation.
- Resolve package flags for requested targets only. Core checks do not require a display or GTK headers. Apply system feature macros only in the owning adapters. Keep static library ordering explicit. Avoid passing GUI flags into core code.
- Suggested commands are `make`, `make cli`, `make gui`, `make check`, `make check-gui`, `make check-fault`, `make bench`, `make package`, `make install DESTDIR=…` and `make clean`. These are proposed interfaces. There is no Make implementation in this revision.
- CI builds fresh and incremental trees, changes a header, toggles features and exercises parallel compilation. Compiler tools, Python test-only utilities and packaging tools stay out of runtime unless needed by a separately disclosed feature.

Upstream references include the [CMake target model](https://cmake.org/cmake/help/latest/manual/cmake-buildsystem.7.html), [Unix Makefiles generator](https://cmake.org/cmake/help/latest/generator/Unix%20Makefiles.html), [GCC dependency flags](https://gcc.gnu.org/onlinedocs/gcc/Preprocessor-Options.html), [GNU Make on macOS](https://formulae.brew.sh/formula/make), [MSYS2 environments](https://www.msys2.org/docs/environments/) and [MSYS2 Make](https://packages.msys2.org/packages/make).

## C11 conventions

### Files, symbols and formatting

| Topic | Proposed rule |
|---|---|
| Source | C11 for all first-party application code. Compile the portable portion with `-std=c11`. Limit platform extensions to specific implementation units. No C++ glue, hidden build-time source concatenation or inclusion of implementation files. |
| Headers | Include guards and direct prerequisites. Each header compiles on its own. Include the matching header first in its implementation. Keep private details in the owning module. No catch-all header. |
| Names | `cc_<area>_<verb>` for exported functions, e.g. `cc_catalog_find`. `CcContentKey` for types, `CC_STALE` for enumerators, `source_id` for values. Use ordinary descriptive `static` names locally. No macros for ordinary functions or generic objects. |
| Formatting | Retain the repository's [formatter](https://github.com/noderblade/CCurate/blob/c52b2fbab3d4fa7cd3d453fc1eabaeb8faae258c/.clang-format). Four spaces, 100 columns, Linux brace style, multiline conditionals and loops. Require braces on control flow even for a single statement. Group includes with the owning header first. |
| Data | Structs represent values. Opaque structs represent owners. No global mutable singleton, universal context argument, public database handle, platform pointer in the model or per-entry object hierarchy. |
| Comments | Document ownership, thread affinity, preconditions, interruption points, coverage and why an invariant exists. Explain the non-obvious choice in English. Preserve source names and bytes without translation. |
| Indirection | Plain functions first. Use a small function table only at a real substitution boundary, such as a failure-injecting I/O adapter. No service locator or callbacks hidden in data records. |
| Function scope | A function handles one decision or one resource lifetime. Split on a change of responsibility. Avoid arbitrary line-count quotas and repetitive wrappers. |

### Contracts and cleanup

1. **Ownership is explicit.** `_new` or `_open` transfers ownership on success. Pair with `_free` or `_close`. A `_view` borrows until the documented boundary. A `_take` transfers responsibility under a stated success rule. Reading a borrowed value after its owner or cursor advances is an error. File publication has explicit commit semantics, not an implicit success on close.
2. **Results are typed.** Use a returned `CcStatus` with typed output parameters. Zero or null outputs on failure unless an explicit partial-result contract says otherwise. Do not use a negative length, an empty string, a missing pointer or an all-zero digest to mean both absence and error.
3. **Failure paths are ordinary behavior.** Validate cheap inputs first. Initialize owned resources before cleanup can run. A single forward `goto cleanup` is appropriate for releasing multiple resources in reverse acquisition order. Preserve the first failure and record secondary cleanup failures. Propagate final flush and close errors. Never abort on damaged external input.
4. **No unchecked narrowing.** Use `size_t` for in-process buffer sizes, `uint64_t` for logical counts and offsets, tagged short indexes on disk and checked conversion at every boundary. Guard addition and multiplication before allocation or I/O. Report overflow and uncertainty. Avoid large stack arrays, VLAs and recursion proportional to directory depth.
5. **Explicit representation.** Encode wire values in documented order with checked accessors. No persisted pointers, struct dumps, alignment casts, native `long`, `time_t`, padding or compiler bit fields. Preserve exact components and distinguish original names from escaped display text.
6. **Threading.** Share immutable read values. Use queues for ownership transfer and mutexes for compound invariants. Use atomics only for isolated values such as cancellation and telemetry with documented synchronization. `volatile` is never a thread protocol. Establish a lock order, bound queues and never call user, GUI or heavy I/O callbacks while holding a coordinator mutex.
7. **No partial success by accident.** Loop on short transfers where legal. Surface a terminal error with context. Check allocations, EVP operations, block decodes, validation, metadata, journal operations, publication and final synchronization. Logging cannot turn a failed write into a completed operation.

### Reviewable style example

The example is intentionally a set of API declarations, with no executable behavior. Platform-neutral headers use standard C types. No caller receives a native file descriptor from a content query.

```c
#ifndef CC_CATALOG_READ_H
#define CC_CATALOG_READ_H

#include <stdint.h>

#include "ccurate/status.h"
#include "ccurate/types.h"

typedef struct CcCatalogRead CcCatalogRead;
typedef struct CcGroupCursor CcGroupCursor;

/* The caller owns the cursor. Keep read alive until the cursor closes.
 * Failure clears out_cursor. Only a complete lookup may report CC_NOT_FOUND.
 */
CcStatus cc_catalog_open_group(const CcCatalogRead *read, const CcContentKey *key,
                               CcGroupCursor **out_cursor, CcError *error);

/* Each returned view is borrowed until the next cursor step or close. */
CcStatus cc_group_next(CcGroupCursor *cursor, CcOccurrenceView *out_view,
                       CcError *error);

void cc_group_close(CcGroupCursor *cursor);

#endif
```

An explicit end-of-cursor result such as `CC_END` is separate from failure, incomplete coverage and a successful lookup of an empty page. The corresponding internal header stays private to catalog consumers. The [larger contract examples](Code.md) describe frontend ownership.

## Testing hierarchy

| Level | Examples and success criteria |
|---|---|
| Build isolation | Compile each interface in isolation. Check forbidden include edges, duplicate symbols, hidden platform assumptions and runtime library closure. Verify that every product build, test and package excludes SQLite and old readers. |
| Pure C model | Check exact path identity, eligibility, empty records, selection union, conflicting names, approval invalidation, layout undo, tab reuse and projection consistency. |
| Reference comparisons | Independent exact enumeration versus merge and optional acceleration for random and adversarial edits. Verify every returned occurrence and full key, not only the totals. Wipe the cache and repeat. |
| Storage | Golden wire fixtures across operating systems. Malformed lengths, corrupted offsets, wrong roles, missing pages, oversized frames, short reads and interrupted compaction. Ensure partial state is explicit. |
| Failure injection | Fail each allocation, read, write, synchronization, publish and acknowledgement boundary in representative workflows. Kill and reopen, swap roots and replace a donor during verification. Never overwrite, silently drop evidence or report an unverified success. |
| Threading and UI | Stress simultaneous widgets, two processes, stale views, cancellation at every phase, per-user scan exclusion, concurrent writers, real native docking, display changes and clean shutdown. |
| Native CI | Linux GCC and Clang, distinct ASan/UBSan and supported TSan jobs, Windows UCRT64 and macOS Apple Clang. Use deterministic core tests even without a GUI. Check native UI and packaging separately. |
| Scale | Run 17M and 170M fixtures separately. Publish median, p95, p99, durable and temporary sizes, memory, CPU and cache state. Record target misses as optimization work. A missed performance number alone cannot block release. |

Start with `-Wall -Wextra -Wpedantic -Wformat=2 -Wshadow -Wstrict-prototypes -Wmissing-prototypes` for first-party code. Evaluate `-Wconversion` and `-Wsign-conversion` in a dedicated strict profile. Treat diagnostics as errors only for a pinned, qualified configuration. Do not pass an unconditional `-Werror` to dependencies or every downstream compiler. Static analysis and runtime sanitizers complement executable invariants. Neither substitutes for recovery tests on native platforms.

## Additional decisions and remaining risks

- **Long-lived project recovery.** Keep a compact consistent project checkpoint and support an explicit verified backup of the current project and selected closed catalogs to an independent location. Do not create a mutable source timeline. A backup may contain previously recorded facts. Make its age, manual ownership and exclusion implications explicit. This is a proposal for review, not an added automatic workflow.
- **Incidental SQLite.** Exclude all first-party support, builds, compatibility tools, dependencies and shipped copies. Inspect transitive libraries and optional loaders on each packaged target. If a necessary dependency pulls SQLite in, find a compatible build or return the exact conflict. Do not infer the contents of arbitrary OS installations or promise an untested transitive closure.
- **Disk identity across years.** A copied catalog can have the same UUID as another copy but different facts. A perfect clone and the original may be indistinguishable by observations. On ambiguous binding require a conscious choice. No device-ID history, source markers or silent merges.
- **Interrupted replacement.** If the old source was the last known copy and its bytes are gone, metadata cannot recover them. Preserve the approved intent and expose the gap. A destructive operation, unlike an analytical estimate, needs fresh positive evidence.
- **Scope of guarantees.** A mounted share can be read even when the location chosen for a writable catalog cannot safely provide locking or durability. Treat these as separate capabilities. Require an explicit decision before weakening a guarantee on any OS.

**Review boundary.** Confirm or revise the single Make build, module and ownership rules, and the optional backup proposal. The existing operating system and integrity decisions stand. Application implementation remains deferred until the design review and summary.
