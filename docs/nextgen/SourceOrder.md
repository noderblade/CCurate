# Choosing which source to connect

Use **Suggest source order** when planning and **Order remaining reads** after starting a copy. Set **Source slots** to the number of sources you can use at once, excluding the destination. Select a disk to see which output paths depend on it. Each row distinguishes the chosen metadata source from the drives eligible to supply the bytes.

For example, A has a photo. B has the same photo under a different name and the only copy of a video. D has another unique file. With all three disks offline and one slot available, CCurate suggests B and D. A is optional because B can supply both the photo and the video. The photo keeps the approved output name and metadata. With two slots B and D fit in the same round. If A is already available, it can supply the photo first, reducing the work later requested from B.

The suggested order never restricts execution. Reconnect any useful disk and run or resume the approved job. Rerun the report after a connection, disconnection, failure, refresh or copy attempt. It reads a point-in-time view. There is no background mount watcher in the CLI.

**No reads needed** means no remaining reads in the reported scope currently depend on that source. An optional source can still replace another supplier. A pending transfer or verification can still be using a drive. Wait for all active operations to stop and use the operating system's eject procedure before disconnecting anything.

## Commands

~~~sh
ccurate source-order PROJECT 1
ccurate source-order PROJECT 2 - 0 100
ccurate source-order PROJECT 1 TARGET
ccurate source-order PROJECT 1 TARGET 0 100 SOURCE_UUID
~~~

- Omit the target or pass a single hyphen to consider the whole draft or approved plan, even if a disconnected archive already contains some of it.
- Pass the bound destination root to subtract recorded completions and staged or reused files. The project must be approved. The checked ledger must match its archive UUID and each recorded approval. A damaged or different archive, conflicting approval or active writer stops this query.
- Keep the linked catalogs accessible in either mode. Source disks can stay offline. The query checks bindings and reads catalog evidence without hashing the live files. It writes no project, source or destination data.
- The default detail page starts at zero and includes up to 100 remaining reads. Use a zero limit for totals and donor rows only. A source UUID filters the detail list to files that source could supply. The global ranking and totals remain unchanged.

## Reading the result

File totals include each planned regular file once. Empty markers need their original occurrence and contribute one read with zero bytes. Explicit directories use saved metadata and require no source reads. The older `donors` report covers nonempty content only.

| Row | Count and logical bytes |
| --- | --- |
| `planned` | All planned regular files |
| `recorded` | Committed in the matching ledger |
| `ready` | Awaiting publication from a synchronized stage or recorded reuse |
| `remaining` | Still needing a possible source read |
| `available` | At least one eligible supplier currently bound |
| `offline` | Eligible suppliers known but none currently bound |
| `unavailable` | No eligible occurrence in the current catalogs |
| `sole` | Exactly one eligible source, regardless of aliases |
| `replaceable` | At least two eligible sources |

The planned total equals recorded plus ready plus remaining. Remaining equals available plus offline plus unavailable. It also equals sole plus replaceable plus unavailable. Recorded and ready are ledger observations. Use `verify-migration` to check physical outputs. A stable read, full SHA-512 and byte count are still required before accepting any donor.

The tab-separated `archive` row contains the checked archive UUID or `unknown` when no target was supplied. The `order` row gives source slots, suggested rounds and the number of detail rows before pagination, after any source filter.

Each `donor` row gives source UUID, bound flag, sole file count and bytes, replaceable count and bytes, suggested rank, additional count and bytes, round and slot. Positive ranks, rounds and slots start at one. Zero rank means earlier suggested sources can cover the work if all reads succeed, or the disk contributes nothing. Per-source replaceable totals can overlap. Sum only additional amounts to avoid counting the same file twice.

Each `dependency` row gives the percent-escaped output path, bytes, selected metadata source UUID, classification and comma-separated eligible source UUIDs. An unavailable file has an empty final field. Paths are ordered by destination.

## How the suggestion works

The planner groups files with the same eligible source set. It prefers currently available suppliers, then those with indispensable reads, then the greatest remaining bytes and file count. UUID breaks ties. After selecting a source it removes its contribution from every alternative before ranking the next source. Consecutive ranks fill the available slots in each round. This heuristic does not guarantee a minimum number of swaps.

A draft uses exact catalog keys and excludes rejected paths. A frozen decision uses the approved occurrence list and rechecks eligible names against changed catalogs. A later alias with identical bytes cannot silently enter the decision. A missing, rejected or changed supplier can leave an uncovered read. A catalog match is a prediction until the actual copy is verified.
