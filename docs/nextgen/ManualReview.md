# Manual similarity and metadata review

The project-wide workflow below applies to the POSIX desktop. For the separate Windows commands, see [Preview and manual review](../../engine/windows/README.md#preview-and-manual-review). Windows supports an explicit image pair and checks one catalog entry at a time.

Open **Analysis** and select sources, folders or individual files. **Add path** includes another item from the same source. **Use marks from all open Files and Search tabs** includes marked items outside the current view. Overlapping selections count each source path once.

A tab marked with **Mark all matching results** contributes the complete applied set, even beyond 512 paths. Unchecked rows stay excluded from that tab. A folder contributes its descendants. Another tab can independently include the same path. The file type and metadata check options still apply to the combined scope. Changing the selection, its exceptions or the project requires another review.

The POSIX desktop passes the reviewed scope to the media helper through a private anonymous file descriptor. This keeps individual paths, exclusions and analysis options out of the process argument list. Linux uses an in-memory file for small inputs when available and anonymous temporary storage for larger selections. The descriptor carries 64-bit counts. The engine checks available address and scratch space and the representable argument count. A large scope can also be saved and reopened after a scan interruption.

For a selection too large for shell arguments, supply NUL-terminated fields using `--stdin0`. Use the same field order as on the command line, including an empty field for the source root. The first command only reviews the selection. After inspecting the result, set `REVIEW` to the returned token before starting the second command.

```sh
printf '%s\0' --checks dates,fields "$UUID" 'Photos' "$UUID" 'Documents' |
    ccurate scope "$PROJECT" --analysis quality --stdin0

printf '%s\0' --checks dates,fields "$UUID" 'Photos' "$UUID" 'Documents' |
    ccurate quality "$PROJECT" --review "$REVIEW" --stdin0
```

The same input format works for similarity and for an explicitly reviewed resume. Place `--resume "$CHECKPOINT"` immediately before `--stdin0`. The project and review token remain on the command line. Supply only the tool options and selections through standard input. A missing final NUL aborts the request.

The helper checks the descriptor, byte count and individual field boundaries, then verifies the review token against the project snapshot, tool, options and ordered selection. Invalid or truncated inputs stop before analysis. A scan can interrupt either tool. Returning to a project, completing a scan or changing the selection never starts or resumes analysis.

For scripts, a source and path pair can be replaced by `--matches COUNT SCOPE`. Count all arguments in the scope, including the exception prefix and any empty arguments. For example, `ccurate scope PROJECT --analysis quality --matches 5 --except 1 UUID:skip.raw search "? ext:raw"` reviews matching files except the specified occurrence. Use the same arguments with the review token when starting the analysis.

**Recorded type** can limit the selection to image, video container or PDF hints already present in the catalogs. Unknown and unobserved hints are omitted from filtered scopes. **All selected files** includes them. A type hint does not guarantee that the helper will be able to decode the input.

Choose **Review similarity scope** or **Review metadata scope**. This step reads catalog information and reports file counts, logical bytes, unverified items and offline inputs. It does not start either analysis. Inspect those totals before choosing the corresponding **Run** action.

- **Run similarity** compares image gradients and color. Choose **Similarity samples** to inspect up to 1, 3, 5 or 9 video frames or PDF pages per input. The default is three. The first page or frame supplies the initial candidate index. Later samples refine the distance. Video samples are spread across the reported duration, independently of the ten-second preview steps. An image supplies a single sample. It reports skipped inputs and omits exact digest matches from candidate pairs. A visual candidate cannot replace a verified source.
- **Run metadata quality** checks observed dates, file names and signatures. The live embedded-date check reads up to 256 KiB of JPEG, TIFF or PNG data. This limit is independent of the catalog scanner’s sample of up to 1 MiB. A malformed or incomplete date field is reported as unavailable. A missing capture date requires a readable header where that field is expected.

After a run, scroll in either direction through findings and skipped items. The desktop reuses rows and bookmarks the result stream so scrolling never reruns a check. During an active run, the current item, finding count and skipped count are sampled without blocking the helper. **Inspect current input** opens the reported path in File details. A path too long for a progress sample has no inspection shortcut. Inspect it in the final results instead. Inspection never authorizes or restarts analysis.

Open either path to inspect the evidence. **Dismiss** dims that finding. **Restore** reverses the dismissal, including when you reopen the tab and explicitly repeat the same review. The dismissal preference stores only a fingerprint in the project’s local review preferences under the user state directory. The fingerprint includes the tool, reviewed scope, current project and catalog evidence, and exact finding. A changed review can show a finding again. No dismissal edits a file, inventory, placement or approval.

## Interruptions

**Stop analysis** cancels the run. Partial results are marked incomplete. A cancelled run has no continuation. Start a new review to run again.

A competing scan takes priority. The POSIX desktop can retain one paused review per project and tool when the helper completes at least one item before yielding. The private pause file under `$XDG_STATE_HOME/ccurate/paused` contains the exact scope, a review token, completed findings and an integrity checksum. It excludes any unfinished item. Closing a tab or restarting the application does not authorize either tool to run.

1. Choose **Review paused similarity scope** or **Review paused metadata scope**. The desktop checks the saved file, shows the paths and recounts the current scope using catalog data. Scroll through the complete list of selections and excluded paths. The view reuses offscreen rows and keeps the original query and exclusions intact. An ellipsis indicates a field preview longer than 4,096 bytes. The review uses the full original values.
2. Check the selection and totals. Use **Return to selection** to edit the scope or **Discard checkpoint** to remove a saved continuation.
3. Choose **Run similarity / Resume** or **Run metadata quality / Resume**. A separate fresh-run action remains available. Resume rechecks earlier input availability and, for similarity, rebuilds previous samples so remaining items can be compared with them.

A changed publication, binding, selection or incompatible checkpoint requires a fresh review. On observing a new project snapshot the desktop expires older pending work. A damaged checkpoint cannot supply results or authorize a run. Cancelling or completing the same review clears its checkpoint. The helper emits a checkpoint on a cooperative interruption for a scan. A crash or forced process termination can lose unfinished work.

## Linux media isolation

The Linux helper closes extra inherited descriptors on startup. It keeps standard streams and the optional progress pipe. Before decoding a preview or inspecting media in a manual review, it enables `no_new_privs` and installs a [seccomp filter](https://docs.kernel.org/userspace-api/seccomp_filter.html) across its threads. If the required filter cannot be installed, the helper stops. Linux builds recognize x86, x86-64, ARM, AArch64, RISC-V 64, PowerPC 64, s390x and LoongArch 64. Support for another syscall ABI requires a matching architecture check.

The filter denies new network connections, process launches, opening named files for writing, renames and deletion. It allows writing to the output streams supplied by the caller. A manual review opens the project and source catalogs and prepares its lock files before entering the filter. It can reopen these locks read-only and use anonymous scratch storage. Preview requests retain their CPU and wall-clock limits.

When the build headers and kernel expose [Landlock](https://docs.kernel.org/userspace-api/landlock.html), the helper also restricts new file reads to system runtime resources and the selected preview file or, for analysis, the project's online source trees and private lock directory. A manual scope limits which files the tool analyzes. Its kernel read boundary covers the online trees, including unselected paths in those trees. A kernel that lacks or hides Landlock still runs the mandatory syscall filter. In that case the helper retains the user's usual read permissions. Neither policy applies to another application launched explicitly to open a file. The Linux policies do not run on macOS or Windows.

`make check-media` runs separate preview and review policy checks on Linux and reports whether Landlock was active. The tests exercise read access, denied writes, socket creation, descriptor cleanup, lock handling and anonymous scratch, followed by the normal format, interruption and resume tests.

## Command line

For similarity, put `--samples 1`, `--samples 3`, `--samples 5` or `--samples 9` after the optional type filter and before the scope. Repeat the same arguments at review and execution. A different sample count invalidates the review token and any checkpoint.

~~~sh
ccurate scope PROJECT --analysis similarity --kind video --samples 5 UUID Camera
ccurate similarity PROJECT --review TOKEN --kind video --samples 5 UUID Camera
~~~

The last field of the scope response is the review token. Use the same tool and the same ordered source and path pairs when running the check. An empty path selects the entire source.

```sh
ccurate scope project.ccp --analysis similarity "$A" Photos "$B" Pictures
ccurate similarity project.ccp --review "$TOKEN" "$A" Photos "$B" Pictures
ccurate scope project.ccp --analysis similarity --kind image "$A" Photos
ccurate similarity project.ccp --review "$IMAGE_TOKEN" --kind image "$A" Photos
ccurate scope project.ccp --analysis quality "$A" Photos
ccurate quality project.ccp --review "$QUALITY_TOKEN" "$A" Photos
```

An optional `--kind image|video|pdf` belongs before the first source pair. Use the same filter during review and execution.

A reviewed run interrupted by a scan can emit a `checkpoint` row. Its second field is the checkpoint value. Its third field gives the output byte boundary for completed items on a seekable stream. A pipe reports -1. After reviewing the scope again, pass that value explicitly.

```sh
ccurate similarity project.ccp --review "$TOKEN" --resume "$CHECKPOINT" "$A" Photos "$B" Pictures
```

The resumed CLI stream contains only new findings and a cumulative summary. Keep the completed prefix separately if you need both parts. The desktop handles this automatically after an explicit resume. Run `make check-media` separately from concurrent scans to exercise the exclusion and continuation tests.

## Separate timing of manual tools

Run `CC_BENCH_MANUAL=1 make check-media` to append an isolated timing trial. The trial creates 128 distinct grayscale PNG files, deliberately giving eight files a JPEG extension. Each of five projects gets a normal scan with full content checksums, followed by separate scope reviews and explicit launches of each manual tool. The order alternates. The elapsed time includes process startup and reading the output. Scope review is outside the timed interval. The test compares the project and source catalog byte for byte after each tool.

| Operation | Median elapsed time | Expected result |
| --- | ---: | --- |
| Ordinary scan | 21.50 ms | 128 files available for review |
| Similarity | 361.16 ms | 8,128 candidate pairs and zero skipped inputs |
| Metadata quality | 128.62 ms | Eight findings and zero skipped inputs |

These are five-run medians from a shared Linux development host with temporary storage in memory. The images are small, closely related gradients. Natural photos, video decoding, document rendering and storage latency produce different costs. Findings cannot grant approval or change a placement.

## Choosing metadata checks

Select **Modified date** or **Missing fields** to check recorded timestamps or field availability offline. **Embedded dates** and **File type** require live reads. The CLI accepts `--checks dates,fields,embedded,type` or any nonempty subset after the optional `--kind` filter, before the first source/path pair. Omit the option for all checks. The review token covers this choice, so changing checks requires reviewing the scope again. Similarity rejects this option.
