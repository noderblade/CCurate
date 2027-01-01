# CCurate · Integrity and recovery review

This document records the accepted UX 03 integrity and recovery requirements. [Status](../Status.md) distinguishes working paths, test evidence and qualification work. Physical power loss and device-removal exercises are separate from implementation.

**Current storage.** The [catalog](../../../engine/catalog/FORMAT.md) has one checked manifest and per-page and per-frame checks. The [project](../../../engine/project/FORMAT.md) is a checksummed stream. The [archive](../Archive.md) validates its chain of records. The dual-root and checkpoint proposals below describe design alternatives. Current catalog updates use checked sibling replacement, except for unchanged folder updates that retain the original publication. On eligible filesystems, [initial scan checkpoints](../Refresh.md#resume-an-interrupted-first-scan) can recover completed reads. A checkpoint cannot replace a published catalog.

## Database self-verification

SYS-07 applies to the source catalog, project and destination provenance files. Each can check its own committed data without being able to read a source payload. Built-in verification has three levels.

| When | Checks | Meaning |
|---|---|---|
| Open | Check role, version and the applicable manifest, committed length, section ranges, integrity checks and required features. Validate root slots and sequence numbers for formats that use them. | The selected publication is structurally openable. Do not claim a full pass. |
| Read | Check each accessed block before use, including its type, expected location, checksum, decoded bound and local references. | Only validated facts may reach a caller. Fail the affected operation on bad data. |
| Explicit **Verify database** | Pin a publication and read every committed section in scope. Validate checksums, cross-references, order, counts, coverage and role-specific invariants. Show progress and cancellation in the GUI and CLI. | Report which revision was checked, what was skipped and where the first failure occurred. Include the affected section, block or record, offset where available and a safe next action. |

**Checks by role**

- **Source catalog.** Validate reachability, directory parentage, component decoding, ordering, row ranges, reciprocal group and occurrence links, logical lengths, empty entries, exclusions, evidence counts and coverage. Confirm each verified file belongs to exactly its expected group. Check the merged current state including pending committed changes. Detect malformed data even when a test fixture carries recomputed block checksums.
- **Project.** Check the source registry, short references, scope records, draft placements, approvals, jobs and workspace references. Reject invalid internal references, cycles and contradictory approval facts. Distinguish an unavailable linked catalog from an internally corrupt project. Validate available external references separately and report missing or stale dependencies.
- **Archive provenance.** Validate operation IDs and transition order, destination containment, approved facts, known origins, actual supplier or reuse, outcome and mappings. A valid unsettled operation requires reconciliation. Never count it as a complete transfer or assume it proves corruption.
- **Derived comparisons.** Validate committed inputs and dependency stamps. A corrupt disposable comparison can be discarded and regenerated from verified inputs. Stale or damaged derived data never grants a write or proves absence. This rule cannot trigger Similarity or Metadata quality.

The full check reads without modifying the selected file. Report database validity independently of external coverage and job status. A cancelled, unreadable or incomplete check cannot return a full pass. If the file advances during verification, identify the checked revision and withhold a current pass until the new revision is validated. Corruption blocks dependent positive claims and mutations. No implicit repair, silent rollback or automatic copying. Checksums detect damaged bytes. They do not prove authenticity or that an external file still exists.

**Three independent questions.** Database verification checks saved records. Source rehash reads current source contents. The archive audit in GAP-21 reads actual archive payloads. None can count as completion of another. None starts the two manual analyses.

## Three different lifetimes

| Record | Authority | What survives a change |
|---|---|---|
| Source catalog | Latest stable observation for each included path | One current fact, coverage and exclusions. No accessible earlier versions. |
| Approved placement | User's fixed decision | Desired output, full digest and length, chosen metadata, origin set at approval and eligibility decisions. A change can block execution. |
| Destination provenance | Confirmed physical events | Approval facts, actual donor or reuse, exact path, metadata outcome, verification and subsequent placement events. Must work without the laptop. |

An approval must own the relevant exact paths, names and per-occurrence metadata. A reference to a mutable source row cannot reconstruct a lost tree. Deduplicate strings, metadata and path segments inside each owning file. Charge this space separately. Invalidate affected approvals after exclusion. Purge invalidated references from active project results and never use an old approval to revive an excluded entry. Preserve already executed provenance.

## Catalog lifecycle and scale

1. **Fence the writer.** Serialize publishers across file replacement. A lock solely on the old file can be stranded after replacement. Pin readers to a checked committed manifest. Identify caches by source UUID, unique publication token and scope. Detect divergent copies of one catalog even when their counters match. Never treat a row ordinal as a persistent identity.
2. **Publish a consistent generation.** Stage bounded batches of changed blocks. Flush data before committing a checked root. Validate bounds, counts, checksums and offsets before dereferencing. Recovery may discard an incomplete publication. Corruption of committed data must surface as damage, never as a silent return to stale facts. If a changed source cannot be recorded, stop affected work and mark the catalog stale until refreshed.
3. **Choose a cost policy.** Rewriting a sorted file on every correction amplifies small updates. Prefer a compact base with a bounded current-state change index inside the file. Merge on measured read or space pressure. An alternative is full sibling rebuild for every publication, simpler but expensive on large catalogs. Both need reserved temporary space. Budget the old file, new file, sorting runs and pinned readers together.
4. **Distinguish logical removal and physical reclamation.** Block replacement can leave unreachable bytes. For an explicit purge, rebuild the surviving records and derived indexes, drain old readers, durably replace and retire scratch copies before reporting completion. Keep the exclusion rule. Removing the rule requires a scan. The proposed clean-close policy requires a compact seal after changes. Measure the time and space for that seal. No claim of secure erasure on backups or storage media. A closed file must travel alone.
5. **Compare offline.** Merge sorted streams across pinned catalogs. Group verified nonempty content by length and full SHA-512. Count a given content once per distinct source pair, regardless of repeated paths. Stream or spill long occurrence lists. Use checked totals. Preserve empty markers and directories separately. A new generation invalidates affected query results and rechecks supplier eligibility. Keep an unchanged approval usable via an eligible verified alternate. Affected exclusions and changed outputs require review. Test 170 million distinct entries and a single group spanning millions of paths.

## Truth and portability

A mount point locates a candidate. Confirm the binding before modifying a catalog or resuming a job. Keep device identifiers out of identity, metadata comparisons and change reports. A stable size and timestamp permit an incremental scan hint only. Show recorded evidence separately from live verification. Unstable reads and partial directory listings cannot establish a match or deletion.

Retain exact component sequences, precision, original metadata and per-field failures. Use reversible display escapes. Assume a case-sensitive, UTF-8 capable destination. Validate destination paths, report collisions and keep exact source spellings. Never execute an original path from an imported file unchecked.

The data key covers the main regular-file stream and its logical length. Windows alternate data streams are outside scope. A verified donor can provide the bytes while the selected original supplies the name, POSIX mode and desired timestamps. Keep original IDs and platform attributes available in the evidence. Report permissions or attributes that cannot be reproduced safely.

## Publication and restart

**Before writing**, check the whole selected destination, including unindexed paths. Block on unreadable areas, existing duplicate groups or conflicting matches. Require a quiescent destination during execution. Exclusivity between CCurate writers cannot prevent arbitrary third-party edits. Recheck affected scope after interruptions or detected interference.

**During execution**, give each approved placement a stable operation ID. Persist the local job and a destination intent with origin data before publishing. Open a private exclusive temporary file under a validated, pinned parent. Hash the stable donor read, compare against approval, flush, independently reread and verify the output. Check applied metadata separately. Persist supplier and verification evidence before publishing without replacement. Flush the containing directory, commit destination provenance, then acknowledge local progress. Previously verified outputs remain usable on cancellation.

**On restart**, revalidate the destination and reconcile each unsettled operation with the actual files and destination record. A matching name or hash alone cannot establish ownership. If publication is ambiguous, block for review. Never remove an unknown file. Guarded removal defaults to Cancel, requires a fresh verified accessible source and destination, and protects archive-only content. Recover staged removals without resuming deletion. Preserve both files on a recovery collision. Recheck uncertain outputs before counting them. Replay a committed acknowledgement once. Apply the same safeguards to restore, relocation and guarded removal.

Linux retains [confined traversal](https://man7.org/linux/man-pages/man2/openat2.2.html), [exclusive publication](https://man7.org/linux/man-pages/man2/rename.2.html) and [directory synchronization](https://man7.org/linux/man-pages/man2/fsync.2.html). Network errors can leave rename outcomes uncertain. Test [Windows flush](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-flushfilebuffers) and [move](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefileexw) semantics and [Apple synchronization](https://developer.apple.com/library/archive/documentation/System/Conceptual/ManPages_iPhoneOS/man2/fsync.2.html) independently. Escalate unsupported guarantees to the owner before accepting any reduced behavior.

## Verification and release blockers

| Injected failure | Required observation |
|---|---|
| Flip bytes, truncate a section, corrupt an offset or mix roles | Detect damaged input on access or full verification. Never turn damage into an absent key, empty folder or valid approval. |
| Supply a checksummed but inconsistent fixture | Reject broken reciprocal links, invalid type ranges, cycles and impossible transaction transitions. |
| Unplug media, race a publisher, cancel a verification or deny a read | Distinguish the last checked revision, incomplete coverage and a missing external dependency. No false success or automatic repair. |
| Start conflicting GUI and CLI operations | Exactly one authorized writer. Preserve the interlock between scanning and both manual analyses across processes, even during file replacement. |
| Kill or exhaust space at each flush, publication and acknowledgement boundary | Consistent catalog or explicit damage. No false completion, overwritten file or duplicate execution. |
| Swap targets at the same path, redirect a parent through a link, race the final name | Zero writes to a substitute or escaped location. Existing bytes survive. |
| Change A while preserving size and time, unplug B mid-copy | Refresh verified changes on A. Wait or retry against the approved digest. Record only the actual successful donor. |
| Purge offline with open tabs, restart, remove the rule | No stale result or eligible donor. Affected placements require review. Rescan required. |
| Remove all projects and sources, restore from the archive | Original aliases, empty entries, metadata outcomes and verified content remain inspectable and recoverable within recorded coverage. |

## Current binding and approval implementation

In [project revision 3](../../../engine/project/FORMAT.md) the registry stores the optional volume UUID and directory birth time once per source. Linux tries a descriptor-based UUID query and then an unambiguous canonical alias under `/dev/disk/by-uuid` on older kernels. macOS requests the UUID of the containing volume. Missing hints are allowed. A cloned filesystem may share its UUID and timestamps. The application cannot prove that two byte-identical copies are physically distinct.

1. Opening a project checks the bound directory. On Linux, [mount discovery](../../../engine/project/mounts.c) can recover an eligible missing binding by matching its volume UUID and precise directory birth time to a unique candidate. The scanner tests complete suffixes of the stored path. Ambiguous roots require review. A conflict at an existing path blocks ordinary refresh there. The offline catalog remains available. The binding review token covers the observed evidence.
2. An ordinary refresh pins the root, checks continuity again and uses fresh hashes when the binding lacks independent evidence. Existing disappearance checks still apply. The exceptional confirmation route verifies the bound directory again and records the new hints after successful publication.
3. At copy time an open directory descriptor pins each connected root. A different live directory cannot silently take its place. The pin lasts only for this execution. A device number or inode never becomes part of a persistent record.
4. A changed donor triggers a targeted reread. Without sufficient root evidence the worker samples up to 16 digest groups with a 16 MiB nominal read budget for an unchanged path. If the check is inconclusive the catalog stays intact and a refresh is requested. An alternate still needs its own complete read and verification. The sample never authorizes matching bytes.

The approval registry shares source labels, root paths and publication tokens. Approved facts point to this registry by ordinal. They retain the exact per-occurrence metadata and the selected destination. A publication change requires lookup by the original path and full key. A different file cannot inherit a decision through an old row position. New aliases are outside the approved set. The destination records the actual supplier or existing verified output separately. The project and destination ledger reject earlier format revisions.
