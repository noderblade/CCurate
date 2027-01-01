"""Require one traceable disposition for every retained nextgen ID."""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[1]
docs = root / 'docs/nextgen'
text = (docs / 'Closeout.md').read_text(encoding='utf-8')
expected = set()
for file, prefixes, count in (('Requirements', 'PRJ|SRC|SCN|CMP|PLN|RUN|SYS|UX|GAP', 102),
                              ('Continuity', 'KEEP', 27), ('Scale', 'NFR', 10),
                              ('Actions', 'ACT', 89), ('Actions', 'AUX', 14)):
    source = (docs / (file + '.md')).read_text(encoding='utf-8')
    ids = set(re.findall(rf'\b(?:{prefixes})-\d\d\b', source))
    assert len(ids) == count, (file, len(ids), count)
    expected.update(ids)

seen = set()
cases = set()
for line in text.splitlines():
    if not line.startswith('| '):
        continue
    fields = [cell.strip() for cell in line.strip('|').split('|')]
    if fields[0] in ('Case', 'IDs'):
        continue
    evidence = re.findall(r'`((?:tests|docs)/[^\x60]+)`', fields[-1])
    assert evidence and all((root / file).is_file() for file in evidence), line
    if len(fields) == 5:
        assert fields[0] not in cases and all(fields), line
        cases.add(fields[0])
        continue
    assert len(fields) == 4 and fields[1] in {'Regression', 'Partial', 'Retired', 'Platform'}, line
    match = re.fullmatch(r'([A-Z]+)-(\d\d)(?:\.\.(\d\d))?', fields[0])
    assert match, line
    prefix, first, last = match.groups()
    assert int(first) <= int(last or first), line
    for number in range(int(first), int(last or first) + 1):
        key = f'{prefix}-{number:02}'
        assert key not in seen, key
        seen.add(key)
assert cases == {'L1', 'L2', 'L3', 'L4', 'L5', 'L6', 'L7', 'R1', 'S1', 'D1'}, cases
assert seen == expected, (expected - seen, seen - expected)
print(f'{len(cases)} closeout cases and {len(seen)} dispositions matched their source registers')
