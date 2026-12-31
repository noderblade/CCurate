# C11 modules and contracts

[Architecture](README.md) · [Exactness](Exactness.md) · [Conventions and build](Engineering.md)

**Scope.** These declarations illustrate the agreed module boundaries and naming conventions. Exact file boundaries may evolve inside each responsibility. The store, catalog, project and archive own their [verification rules](Recovery.md#database-self-verification). No earlier CCurate format is supported.

## Where the old design couples unrelated decisions

The current [central header](https://github.com/noderblade/CCurate/blob/c52b2fbab3d4fa7cd3d453fc1eabaeb8faae258c/include/curator.h) exposes SQL state, threads, platform details, source and destination handles, scan flags and view types together. The [desktop opens its own database reader](https://github.com/noderblade/CCurate/blob/c52b2fbab3d4fa7cd3d453fc1eabaeb8faae258c/src/gui/gui.c#L81-L88). One [shared GUI state](https://github.com/noderblade/CCurate/blob/c52b2fbab3d4fa7cd3d453fc1eabaeb8faae258c/src/gui/gui_state.h) has two browser panes. That makes a half-complete scan, an unrelated visible folder and a job on a different drive hard to operate independently.

The replacement is a **modular monolith**. One shared, toolkit-free C engine is linked into small entry targets. No DB server, daemon, plugin ABI, IPC between the GUI and the core, or per-row object framework. Use narrow, explicit interfaces. Separate helpers isolate parsing of untrusted media. The nextgen layout replaces the old product tree during implementation on the nextgen branch. There is no second runtime mode for earlier releases.

## Static dependency direction

Arrows show permitted dependencies. Execution can inspect catalogs and publish archive evidence. It must route observed source changes back through the session as data. The lower layers have no presentation dependencies.

```mermaid
flowchart TD
    G[GTK desktop] --> W[Workspace model]
    G --> A[Application API]
    C[CLI] --> A
    A --> Q[Queries and comparison]
    A --> P[Planning]
    A --> E[Execution]
    A --> S[Scan]
    Q --> R[Read interfaces]
    P --> V[Model values]
    E --> R
    E --> J[Archive writer]
    S --> K[Catalog writer]
    A --> T[Project writer]
    R --> D[Checked store]
    K --> D
    J --> D
    T --> D
    D --> O[Platform and codecs]
```

## Build targets and processes

| Target | Responsibility and link boundary |
|---|---|
| `ccurate` | Headless CLI and command dispatcher. Runs project commands through the engine. A desktop installation may launch the packaged GUI for a no-argument invocation. No GTK linkage for CLI use. Resolve sibling executables via a trusted installed path. |
| `ccurate-gui` | GTK 4 application with the same engine, workspace model and view presenters. Application name and visible launcher remain CCurate. No embedded command shell. |
| `ccurate-media` | Restricted helper for metadata or rendering. Communicate via a bounded, versioned protocol with read-only handles or controlled input. A decoder cannot change catalogs or plans. |
| `libccurate.a` | Internal archive of core objects, assembled once per target platform and configuration. No installed C ABI promise. Both front ends and tests use the same domain code. |
| Test binaries | Link selected objects from the archive and dedicated fixtures. A separate reference comparison test does not call the accelerated comparison routine as its oracle. |

The CLI and GUI can be used separately or concurrently. Each process owns its own engine context, so in-memory locks cannot coordinate them alone. A lock tied to a stable file identity protects each logical writer across replacement. The per-user manual-analysis admission mechanism spans processes. There is no resident service requirement. A headless package must offer all operations its advertised configuration requires. Expose missing media capabilities explicitly.

## Source layout and responsibilities

The names below are proposed compilation units. Each named implementation is a separate `.c` file. Group neighboring operations in one unit while they share an invariant. Create a new unit when ownership, tests or dependencies diverge. Start with one internal static archive instead of creating a library per directory.

| Directory | Representative files | Single responsibility and restrictions |
|---|---|---|
| `include/ccurate/` | `app.h`, `requests.h`, `results.h`, `types.h`, `status.h` | Small frontend-facing API. Opaque engine and result handles, typed request values and length-delimited data. No GTK, platform or storage internals. |
| `src/base/` | `checked.c`, `bytes.c`, `status.c`, `block_pool.c` | Checked arithmetic, bounded buffers, status values, page ownership. No UI, paths, policy or global app state. |
| `src/model/` | `identity.c`, `path.c`, `content.c`, `evidence.c`, `scope.c` | Exact identities, byte components, verified keys, eligibility and scope values. No disk reads or GUI types. |
| `src/platform/` | `io.h`, `root.h`, `publish.h`, `process.h`, `locks.h` | Capability contracts and opaque OS handles. No target policy. Contract tests apply to every adapter. |
| `src/platform/{linux,windows,macos}/` | `io.c`, `root.c`, `metadata.c`, `publish.c`, `process.c`, `locks.c` | Native open, positional reads, traversal, observation, flush, no-clobber publication, locks and helper confinement. Select exactly one family per target. |
| `src/codec/` | `digest.c`, `frames.c` | Checked OpenSSL EVP and bounded libzstd calls. Keep provider objects private. No home-grown cryptography or compression. |
| `src/store/` | `reader.c`, `manifest.c`, `sections.c`, `commit.c`, `seal.c` | Validated binary blocks and durable publication of one role-specific file. Unaware of file deduplication, user choices and GTK. |
| `src/catalog/` | `directories.c`, `rows.c`, `groups.c`, `occurrences.c`, `changes.c`, `builder.c` | Current observations for one root. Typed reads on an immutable publication. Only its writer can publish scan or copy-time corrections. |
| `src/scan/` | `enumerate.c`, `observe.c`, `exclude.c`, `coverage.c` | Verify bindings, enumerate within scope, collect facts, report partial observations and stream batches. No direct writes to the project or physical archive. |
| `src/compare/` | `lookup.c`, `merge.c`, `membership.c`, `invalidate.c`, `verify.c` | Exact reference path, optional bitmaps, dependency stamps and self-checks. Consumes ordered read cursors. No write permission on catalogs or archive. |
| `src/query/` | `files.c`, `search.c`, `usage.c`, `coverage.c`, `sources.c`, `export.c` | Page and aggregate queries on explicit immutable input scopes. Counts and drill-down use the same predicates. No mutable GUI state. |
| `src/project/` | `registry.c`, `decisions.c`, `collections.c`, `draft.c`, `approval.c`, `workspace_data.c` | Durable project state including one draft, review data and intent. Store logical workspace values with a schema independent of GTK objects. |
| `src/plan/` | `impact.c`, `conflicts.c`, `origins.c`, `validate.c`, `donors.c` | Deterministic calculations over supplied observations and decisions. Return a proposed edit or a conflict. Cannot open a writable target. |
| `src/archive/` | `inventory.c`, `provenance.c`, `journal.c`, `audit.c`, `restore.c` | Archive fact model, verified outcomes, intent records, reconciliation and restore descriptions. Expose read access separately from execution-only writer entry points. |
| `src/execute/` | `preflight.c`, `transfer.c`, `publish.c`, `recover.c`, `maintenance.c` | Physical publication, restore, relocation, guarded removal and recovery. Start requires validated authority and a pinned destination. No direct GUI calls or edits to approval. |
| `src/analysis/` | `admission.c`, `similarity.c`, `quality.c` | Two isolated, manually authorized analyses. Separate from normal scan metadata and exact matching. |
| `src/media/` | `protocol.c`, `client.c`, `helper_main.c`, format readers | Small protocol and client in the engine. Heavy decoder modules linked only into the helper. Bound memory, frame size, recursion, duration and outstanding requests. |
| `src/app/` | `session.c`, `commands.c`, `queries.c`, `jobs.c`, `events.c`, `shutdown.c` | Composition root, typed commands, validation, write dispatch, scheduling, invalidation and recovery. Own the application context. |
| `src/workspace/` | `model.c`, `layout.c`, `bindings.c`, `focus.c`, `restore.c` | UI-independent windows, split tree, groups, tabs, view identity, follow/pin state, layout undo and restore. Test without a display. |
| `src/desktop/gtk/` | `main.c`, `window.c`, `dock.c`, `dispatcher.c`, `list_model.c`, `theme.c`, `accessibility.c` | GTK object ownership, drag targets, virtual rows, drawing, keyboard focus, accessibility and event delivery. |
| `src/desktop/views/` | `explorer.c`, `files.c`, `usage.c`, `compare.c`, `statistics.c`, `output.c`, `preview.c`, `jobs.c` | Individual presenters. Scan, archive and advisory views use the same request contract. No SQL, raw catalog offsets or worker joins. |
| `src/cli/` | `main.c`, `parse.c`, `commands.c`, `output.c` | Parse and format. The same application commands enforce scope, approval, validation and cancellation. |
| `tests/` | `unit/`, `model/`, `format/`, `fault/`, `platform/`, `desktop/`, `scale/` | Pure decisions, differential checks, portable bytes, injected failures, native adapters, real UI and separate measurements. |

### Which headers may be included

- Entrypoints receive the public application headers. The GTK target can also include workspace headers. A view cannot include private headers from catalog, comparison, archive or execution.
- The application layer supplies immutable catalog, project and archive reads to queries. It arranges scan and copy observations through the catalog writer. A catalog never calls back into the planner, GUI or session.
- A service consumes a narrow contract from a lower layer. Planning accepts read-only data and returns a proposed edit. Project owns applying it. Execution receives approved values. If a checked donor changes, it emits a typed observation and pauses that placement until the session acknowledges publication. There is no catalog → planner → executor → catalog callback cycle.
- Role modules use store, model and platform contracts. The store understands checked sections, bytes and publication. Pure calculation units depend only on model and base. The platform and codec providers never include application headers.
- Internal headers reside in their owning directory. Share only explicitly listed interface headers across directories. A dependency check reads compiler dependency files and rejects forbidden edges or a second writer. A static archive alone does not enforce layering.

## Example C contracts

These illustrative declarations use named struct and enum tags, with forward declarations for opaque types. The engine is private to the application. No raw object layout becomes a disk format or a public plugin ABI.

```c
struct cc_app;
struct cc_result;
struct cc_catalog_read;
struct cc_catalog_writer;
struct cc_project_writer;
struct cc_approved_plan;
struct cc_target_read;
struct cc_execution_permit;

struct cc_source_id {
    uint8_t bytes[16];
};

struct cc_content_key {
    uint8_t sha512[64];
    uint64_t length;
};

struct cc_bytes {
    const uint8_t *data;
    size_t size;
};

struct cc_request_id {
    uint64_t value;
};

struct cc_placement_id {
    uint64_t value;
};
```

Distinct types prevent a placement ID from becoming a request ID by implicit integer conversion. An occurrence uses the source ID plus a borrowed or owned vector of tagged raw path components. A verified key is populated only on successful stable reads. A validity flag and typed outcome represent unavailable content. Do not overload zero bytes or an all-zero hash.

```c
/* Frontend contract. The request is borrowed only for this call. */
enum cc_status cc_app_query_files(struct cc_app *app, const struct cc_files_query *query,
                                  struct cc_request_id *out_id, struct cc_error *error);
enum cc_status cc_app_add_to_plan(struct cc_app *app, const struct cc_add_command *command,
                                  struct cc_request_id *out_id, struct cc_error *error);
void cc_app_cancel_query(struct cc_app *app, struct cc_request_id id);
bool cc_app_try_take_result(struct cc_app *app, struct cc_result **out_result);
void cc_result_free(struct cc_result *result);

/* Internal contracts. Only execution can consume a one-use permit. */
enum cc_status cc_catalog_find(const struct cc_catalog_read *read,
                               const struct cc_content_key *key,
                               struct cc_group_view *out_group, struct cc_error *error);
enum cc_status cc_plan_impact(const struct cc_plan_inputs *inputs,
                              const struct cc_selection *selection,
                              struct cc_impact **out_impact, struct cc_error *error);
enum cc_status cc_target_inspect(const struct cc_target_read *target,
                                 const struct cc_approved_plan *plan,
                                 struct cc_preflight **out_report, struct cc_error *error);
enum cc_status cc_execution_start(struct cc_execution_permit **permit,
                                  struct cc_job_id *out_job, struct cc_error *error);
```

A command returning success has been admitted. An immutable completion reports its actual outcome. A failed submission cannot leave a hidden job. A successful `cc_app_try_take_result` transfers one owned value. If the queue is empty, the call sets the output to null and returns false. `struct cc_group_view` borrows the read snapshot's storage. An owned page for a frontend contains no pointers to live page-cache entries. A permit is private, names the exact approved placements, preflight evidence, target binding and session, and is consumed and cleared on every start attempt. Passing an opaque type helps prevent accidents. The engine still validates freshness, access and preconditions.

### Knowledge and error handling

| Example outcome | What an API consumer may infer |
|---|---|
| `CC_OK` | The operation completed according to that function's contract. A successful query may still report partial coverage in its result. |
| `CC_NOT_FOUND` | No matching key in an explicitly complete indexed scope. This alone says nothing about unseen live changes. |
| `CC_INCOMPLETE` | Required coverage is missing. Return a documented partial-result type when supported. Never fabricate a zero result. |
| `CC_STALE` | Expected inputs, generation or authorization no longer match. Retry a read with new inputs. Recheck a write against the user's decision. |
| `CC_CONFLICT` or `CC_BUSY` | Identify the competing file or writer. Never overwrite or guess ownership. |
| `CC_IO`, `CC_CORRUPT`, `CC_UNSUPPORTED` | Preserve the operation, source, field or path, native error and recoverability. Never translate corruption into absence. |
| `CC_CANCELLED` | Work acknowledged cancellation. Any already committed action is reported separately. An uncertain publication requires reconciliation. |

Use an owned structured error with an explicit cleanup rule. OS adapters capture native errors before cleanup. Library code returns errors. Only the CLI renders text and exit status, or the desktop chooses presentation. The activity service records the durable outcome once. No process exit or assertion for bad user input.

## Ownership and memory

| Value | Owner | Safe lifetime |
|---|---|---|
| Engine and writable role handles | Application coordinator and assigned writer | Session lifetime or a shorter explicit transaction. Never passed by value or copied into a worker result. |
| Catalog read | Query or job | Immutable publication. Release after producing an independent result. Bound snapshot pin time and revalidate durable bookmarks when resuming an export. |
| Borrowed bytes, names and cursor views | Named owner documented by the function | Read snapshot or until the next cursor step, as specified. Copy across queues and asynchronous boundaries. |
| Query request | Caller until submission returns | Submission copies values or acquires its own immutable references. A view may disappear immediately afterward. |
| Result page | Worker until queue acceptance, queue until dequeue, consumer afterward | Exactly one owner per step. Free on rejection, stale delivery, cancellation or normal completion. |
| Row text and UI items | Bounded page or visible widget | GTK bindings copy what they retain. Unbind drops references. No permanent object per catalog path. |
| Long-running job and journal | Session and durable project or archive | Tab lifetime is irrelevant. Restart resolves unsettled operations using durable identity and disk evidence. |

Use stack values for small fixed data, heap ownership for lifetimes crossing calls, a capped scratch allocator for a query batch and contiguous buffers for returned pages. Limit both item count and total bytes, including long names and metadata. One 64-byte allocation per path would cost about 10.13 GiB at 170M paths before allocator overhead. Do not represent the inventory as individually allocated C objects. Reserve refcounting for shared immutable publications and large immutable values with explicitly tested release paths.

## Coordination and state transitions

**One coordinator per running session.** A serialized command stream admits mutations. A bounded worker pool performs blocking and expensive operations. A writer per logical file serializes publications. A writer can be a queue serviced by the pool. Never dedicate one thread to each row, tab or linked catalog. Never spend the last worker waiting synchronously for work submitted to that same pool.

| Context | Executes | Guarantees |
|---|---|---|
| UI main context | GTK calls, workspace changes, drawing, event handling | May submit work and drain results. Cannot wait for I/O, catalog locks, authorization dialogs in workers or worker joins. |
| Session coordinator | Commands, token checks, scheduling, job transitions, notifications | No widget ownership. No callback into presentation while holding a lock. Terminal events cannot be dropped. |
| I/O and compute workers | Scanning, streaming hashes, reading batches, merging, export, bounded execution steps | Immutable requests and explicit cancellation. Publish by message. Helpers and workers receive no GUI pointers. |
| File writer | Check expected revision, commit current facts, advance root, report dependencies | Notify only after the commit is durable or report uncertainty. No multi-file transaction assumption. |

Use separate bounded queues or reserved slots for terminal results, errors and recovery signals. Coalesce progress and superseded viewport requests. Never block a GUI thread on a full queue. Give active pages priority without starving a pending writer. Acquire multi-resource guards in a stable documented order, prefer one file at a time, and release guards before awaiting media, user input or another job. OS coordination must cover separate processes and replacement of a file at the same path.

### Scope and event delivery

A request includes the session incarnation, view incarnation, channel, page or range, channel serial and dependencies. Channels include rows, details, preview, statistics and chart. A second page can complete before the first. An unrelated statistics update must not cancel the user's preview. A repeated tab ID after reopen gets a new incarnation.

Attach a bounded result drain to the GTK main context. Validate every dependency relevant to that result before rebinding. A pinned inspector keeps its named subject when focus changes. A delayed response from A cannot replace B after a tab switch. Drop and release stale pages. Stale **job completions** still reach the job ledger. No worker may mutate GTK objects. See [GTK threading guidance](https://docs.gtk.org/gtk4/section-threading.html).

**Exit.** Stop admission, issue cancellation for transient queries, checkpoint durable jobs, allow the UI to keep processing completions and finish or reconcile publication boundaries. Drain and release results, stop workers, detach event sources and release GUI resources. Startup reopens views and paused jobs. It cannot authorize execution or either manual tool.

## Four code paths

### Open a folder while scanning

Files asks for one page and a separate statistics scope. Session pins a current read and issues only the columns required. Catalog resolves directory ranges, compressed names and hot rows. Queries attach source counts from validated membership, or use exact lookup while rebuilding. The GUI receives an owned page and an explicit coverage state. A confirming scan can invalidate a page before delivery. Only the relevant requests are reissued.

### F5 from a filtered comparison

Capture the active view and pinned output before opening an action palette. Resolve the selection against the matching snapshot. A filter affects candidate selection. Required provenance still includes origins outside that filter. Plan calculates distinct net cost and conflicts against the current draft. Project applies a proposed edit only against the expected revision. A stale revision yields a recomputed preview. A changed destination or materially changed selection requires confirmation. No writable archive handle is available.

### Edit on A while B remains available

Observation withdraws a suspect path, then publishes stable facts through the only catalog writer. Session invalidates dependencies and rechecks affected placements using their intended keys. If eligible B can still provide the original bytes, execution verifies B and preserves the approved name and metadata. Otherwise pause that placement for review. A file changing to a different content key cannot overwrite the user's approval.

### Compile, transfer and recovery

Compile opens a read-only target and checks even unindexed files. Start copy creates a fresh authorization bound to the reviewed target and unchanged approved result. Persist intent, read and hash the donor into private staging, flush, independently verify staged bytes and required metadata, recheck target identity, publish without replacement and persist destination evidence. Only then acknowledge the project. Cancellation or target loss between those points enters reconciliation. Never infer ownership from a name and a matching digest alone. See [recovery details](Recovery.md).

## Publication state machine

| Durable record | Guard before moving forward | Interruption behavior |
|---|---|---|
| Approved placement | Unchanged intended content, origin set, metadata and path | Stay offline until preflight. No target writes. |
| Reviewed target | Read-only coverage, matching binding and explicit Start copy | Invalidate the check after a target change. No automatic start. |
| Intent recorded | Stable operation ID and persisted origins | Inspect the target journal. No completion from an intent alone. |
| Staged | Stable donor read matches the approved full key | Retain only owned staging data. Verify again before publication. |
| Verified | Independently verified staged contents and recorded metadata outcome | Recheck binding, path and destination immediately before publication. |
| Published but unacknowledged | Confirm no-replace outcome, ownership and required durability | Reconcile evidence. An uncertain final file is never silently adopted or removed. |
| Archive committed | Destination record contains actual supplier or verified reuse and final outcome | Replay the local acknowledgement once by operation ID. |
| Done | All required evidence and metadata obligations satisfied | A subsequent audit can flag a discrepancy without rewriting the original event. |

This table describes the new-copy path. Verified reuse skips the create and publish operations. Existing-file ownership is never implied by equal content. If an operation is waiting, paused, cancelled or uncertain, retain the last durable step, exact reason and remaining work. These are job states, not proof of a later durable step.

## Workspace is data

Each logical window owns a root that is either a split with two children or a group of ordered view IDs. Each view owns scope, sort, filter, focus and scroll anchors. A group can reject automatic tab placement. Workspace layout undo, draft undo and text editing undo are separate. A validated drop moves one view exactly once. Cancel leaves the tree unchanged. Restore surviving windows and recover missing monitors without changing project contents.

Map commands by actual focus. F5 in the font picker refreshes fonts. In Files or a comparison it adds to the pinned output. Ctrl+Delete belongs only to guarded physical removal. Preserve the [complete action map](../Actions.md). A keyboard, a menu and an automated CLI command all reach the same domain preconditions.
