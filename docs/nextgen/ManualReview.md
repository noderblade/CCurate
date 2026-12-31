# Manual similarity and metadata review

Open **Analysis** and select sources, folders or individual files. **Add path** includes another item from the same source. **Use marks from all open Files and Search tabs** includes marked items on other pages. Overlapping selections count each source path once.

Choose **Review similarity scope** or **Review metadata scope**. This step reads catalog information and reports file counts, logical bytes, unverified items and offline inputs. It does not start either analysis. Inspect those totals before choosing the corresponding **Run** action.

- **Run similarity** compares image gradients and color. The helper samples up to three video frames or PDF pages. It reports skipped inputs and omits exact digest matches from candidate pairs. A visual candidate cannot replace a verified source.
- **Run metadata quality** checks observed dates, file names and signatures. Embedded date checks cover JPEG, TIFF and PNG headers within the first 256 KiB. A malformed or incomplete date field is reported as unavailable. A missing capture date requires a readable header where that field is expected.

Open either path to inspect the evidence. **Dismiss** dims that finding. **Restore** reverses the dismissal, including when you reopen the tab and explicitly repeat the same review. The desktop saves only a fingerprint in the project’s local review preferences under the user state directory. The fingerprint includes the tool, reviewed scope, current project and catalog evidence, and exact finding. A changed review can show a finding again. No dismissal edits a file, inventory, placement or approval.

## Interruptions

**Stop analysis** cancels the run. Partial results are marked incomplete. A cancelled run has no continuation. Start a new review to run again.

A competing scan takes priority. If the helper completed any items, keep the current tab open and review the same scope again. When a checkpoint still matches, the desktop offers **Run similarity / Resume** or **Run metadata quality / Resume** beside the fresh-run action. Resume keeps completed findings and discards an unfinished item. It checks earlier input availability and, for similarity, rebuilds previous samples so remaining items can be compared with them. A changed publication, binding, selection or incompatible checkpoint requires a fresh run.

Closing the tab discards its temporary findings and checkpoint. Reopening the project, connecting a drive or finishing a scan never starts or resumes either check.

## Command line

The last field of the scope response is the review token. Use the same tool and the same ordered source and path pairs when running the check. An empty path selects the entire source.

```sh
ccurate scope project.ccp --analysis similarity "$A" Photos "$B" Pictures
ccurate similarity project.ccp --review "$TOKEN" "$A" Photos "$B" Pictures
ccurate scope project.ccp --analysis quality "$A" Photos
ccurate quality project.ccp --review "$QUALITY_TOKEN" "$A" Photos
```

A reviewed run interrupted by a scan can emit a `checkpoint` row. Its second field is the checkpoint value. Its third field gives the output byte boundary for completed items on a seekable stream. A pipe reports -1. After reviewing the scope again, pass that value explicitly.

```sh
ccurate similarity project.ccp --review "$TOKEN" --resume "$CHECKPOINT" "$A" Photos "$B" Pictures
```

The resumed CLI stream contains only new findings and a cumulative summary. Keep the completed prefix separately if you need both parts. The desktop handles this automatically after an explicit resume. Run `make check-media` separately from concurrent scans to exercise the exclusion and continuation tests.
