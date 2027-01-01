# Compare indexed folders offline

Select a folder in Files and open its comparison view. Ranking uses all other linked catalogs. Open a candidate to inspect both selected trees. These operations need the catalog files only and never update the source, plan or archive.

~~~sh
ccurate folder-rank PROJECT UUID FOLDER 0 100
ccurate folder-diff PROJECT UUID_A FOLDER_A UUID_B FOLDER_B 0 100
~~~

Use an empty string for a source root. The final arguments are zero-based offset and page size. A zero page size requests the summary only. Names use the same byte-preserving percent escapes as the directory command.

## Reading the results

Discovery ranks folders with at least one shared verified nonempty content group. The order favors shared bytes, then shared groups, then smaller candidate totals. Roots and nested folders can overlap. Their totals cannot be added. Discovery requires every linked catalog. An explicit comparison of A and B can run when C is unavailable.

Both counts and bytes use distinct content. Each shared group must match in length and all 64 digest bytes. For example, nine shared groups in a reference with ten groups and a candidate with eleven cover 9/10 of the reference and 9/11 of the candidate. Another source cannot fill a gap in either tree.

The comparison reports path agreement independently, including directories and empty markers. Identical relative paths are matched first. A conflict at one name remains visible even when the bytes occur elsewhere. Remaining nonempty files with the same verified key are paired in bytewise path order. This deterministic one-to-one pairing describes possible renames without claiming that a rename occurred. Excess aliases remain missing or extra. Empty files never pair across different names.

The unknown count includes unverified entries, special objects and declared exclusions within the scope. A single exclusion can represent an unknown number of files. The metadata indicator compares mode, owner, group, modification and birth times, metadata flags and captured attributes. The CLI shows the recorded modification times in nanoseconds. No similarity check or metadata quality analysis runs.

## Resource use

The reference uses one membership bit per local group. Discovery streams each candidate catalog's digest postings and uses a four-byte directory owner per row of the catalog being inspected. A group's aliases contribute at most once to each ancestor. Pair comparison visits the selected breadth-first ranges, retains relative names and compact row information for both trees, and translates local group references only after exact key comparison. A desktop tab retains the last ranking and the last pair separately. Scrolling loads additional rankings or differences automatically. Subsequent requests reuse counts and local row references while source identifiers, root paths and the project snapshot match. Only displayed rows need fresh metadata reads. The session returns typed counts, exact names and per-row facts in a bounded page. The desktop escapes control bytes and invalid UTF-8 only for display. Comparing a candidate uses its original name. A changed scope or snapshot rebuilds the affected order. A new CLI command always starts from the catalogs.

Linux uses private temporary mappings for large relative names, tree rows, candidate lists, ownership and translation tables, and paired row references. The initial comparison still depends on the selected trees and the two group counts. Closing the tab releases both cached orders.
