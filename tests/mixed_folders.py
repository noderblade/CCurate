"""Verify and time the optional mixed-sibling benchmark. See docs/nextgen/MixedFolders.md."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile


def median(values):
    ordered = sorted(values)
    middle = len(ordered) // 2
    return (ordered[middle] + ordered[-middle - 1]) / 2


def expected_row(i, count):
    directory = i % 50 == 0
    verified = not directory and i % 200 != 1
    payload = b'' if directory or i % 500 == 2 else f'same-{i % 16384:05d}'.encode()
    digest = hashlib.sha512(payload).hexdigest() if verified else ''
    paths = int(verified)
    if verified and payload:
        # Count only indexed nonempty occurrences with the same synthetic bytes.
        paths = sum(j % 50 != 0 and j % 200 != 1 and j % 500 != 2
                    for j in range(i % 16384, count, 16384))
    fields = ('row', 'dir' if directory else 'file', f'item-{i:09d}', len(payload),
              int(verified), paths, int(verified), 0, 1750000000000000000 + 81937 * i,
              digest, 'complete', 0, '0755' if directory else '0644', 1000, 1000)
    return '\t'.join(map(str, fields))


def expected_pages(count):
    folders = count // 50
    for reverse in (False, True):
        for offset in (0, folders - 50, count // 2, count - 100):
            yield f'page\t{count}\t{count}\t{offset}'
            for rank in range(offset, offset + 100):
                if rank < folders:
                    i = (folders - rank - 1 if reverse else rank) * 50
                else:
                    # Each block starts with a folder followed by 49 file names.
                    file_rank = count - rank - 1 if reverse else rank - folders
                    i = 1 + file_rank + file_rank // 49
                yield expected_row(i, count)


def measure(exe, work, count, expected):
    run = subprocess.run([exe, 'pages', str(count)], cwd=work, capture_output=True)
    if run.returncode:
        raise RuntimeError(f'{exe} failed. {run.stderr.decode()}')
    if run.stdout != expected:
        for i, (actual, wanted) in enumerate(zip(run.stdout.splitlines(), expected.splitlines())):
            if actual != wanted:
                raise ValueError(f'{exe} line {i + 1} returned {actual!r}, expected {wanted!r}')
        raise ValueError(f'{exe} returned a different number of rows or line endings')
    values = list(map(float, run.stderr.split()))
    if len(values) != 9:
        raise ValueError(f'{exe} returned invalid timing data {run.stderr!r}')
    return values


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('--reference', type=Path)
    parser.add_argument('--siblings', type=int, default=20000)
    parser.add_argument('--rounds', type=int, default=7)
    args = parser.parse_args()
    count = args.siblings
    if not 5000 <= count <= 1000000 or count % 1000 or args.rounds < 1:
        parser.error('Use 5000..1000000 siblings in multiples of 1000 and at least one round')
    engines = [args.binary.resolve()]
    if args.reference:
        engines.insert(0, args.reference.resolve())
        if engines[0] == engines[1]:
            parser.error('Choose separate binaries for the reference and candidate')
    expected = ('\n'.join(expected_pages(count)) + '\n').encode()
    samples = {exe: [] for exe in engines}
    with tempfile.TemporaryDirectory(prefix='cc-mixed-') as work:
        subprocess.run([engines[0], 'build', str(count)], cwd=work, check=True)
        size = (Path(work) / 'fixture' / 'catalog.cci').stat().st_size
        print(f'{count} siblings, {count // 50} folders, {size} catalog bytes')
        for r in range(args.rounds):
            for exe in reversed(engines) if r % 2 else engines:
                samples[exe].append(measure(exe, work, count, expected))
    print(f'All 800 rows matched in every round. SHA-256 {hashlib.sha256(expected).hexdigest()}')
    for exe, results in samples.items():
        first = [row[0] for row in results]
        cached = median(value for row in results for value in row[1:8])
        last = median(row[3] for row in results)
        peak = median(row[-1] for row in results)
        memory = f'{peak:g} KiB' if peak else 'unavailable'
        print(f'{exe} (rounds={len(results)})\n'
              f'  First page median {median(first):.2f} ms, '
              f'range {min(first):.2f}–{max(first):.2f} ms\n'
              f'  Cached median {cached:.2f} ms, last ascending median {last:.2f} ms\n'
              f'  Median peak RSS {memory}')


if __name__ == '__main__':
    main()
