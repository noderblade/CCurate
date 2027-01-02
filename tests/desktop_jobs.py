"""Desktop tests run exclusively in a temporary project and private state directory."""
import base64
import concurrent.futures
from collections import Counter
from contextlib import ExitStack
from itertools import combinations
import hashlib
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
import time

from retry_stream import retry_stream_case
from origins import origins_case
from review_paths import review_paths_case
from decision_pages import decision_pages
from remove_source import remove_source_case
from exclusion_review import exclusion_review_case
from archive_lifecycle import archive_lifecycle_case


def desktop_timeout(default):
    value = int(os.environ.get('CC_DESKTOP_TIMEOUT', '255'))
    if not 1 <= value <= 3600:
        raise ValueError('CC_DESKTOP_TIMEOUT must be between 1 and 3600 seconds')
    return max(default, value + 20) if 'CC_DESKTOP_TIMEOUT' in os.environ else default


def manual_scope_case(folder, binaries):
    """Drive both native Run callbacks beyond the host's exec argument limit."""
    if not sys.platform.startswith('linux'):
        return
    source = folder / 'inputs'
    source.mkdir()
    raw = os.fsdecode(b'keep-%\t\xff.txt')
    (source / raw).write_bytes(b'plain text')
    limit = os.sysconf('SC_ARG_MAX')
    count = 1 + limit // 256
    for i in range(count):
        (source / (f'item-{i:06}-' + 'x' * 214)).touch()
    env = dict(os.environ, XDG_CONFIG_HOME=str(folder / 'config'), GTK_A11Y='none',
               XDG_STATE_HOME=str(folder / 'state'), G_DEBUG='fatal-criticals',
               GSK_RENDERER='cairo', CC_TEST_MANUAL_SCOPE='1')

    def command(*args):
        return subprocess.check_output((binaries / 'ccurate', *args), cwd=folder, env=env,
                                       timeout=100).strip(b'\n')

    project = folder / 'project.ccp'
    command('init', project, 'Large manual selections')
    uid = command('scan', project, folder / 'scope.cci', source, 'Inputs', '').decode()
    before = project.read_bytes()
    subprocess.run((binaries / 'desktop-jobs', project), cwd=folder, env=env,
                   check=True, timeout=desktop_timeout(150))
    for helper in ('quality', 'similarity'):
        for whole, path in enumerate(('', raw)):
            review = command('scope', project, '--analysis', helper, uid, path)
            token = review.split(b'\t')[-1]
            compact = command(helper, project, '--review', token, uid, path).splitlines()
            result = (folder / f'{helper}-{whole}.tsv').read_bytes().splitlines()
            assert result[-1] == compact[-1], (helper, whole, result[-1], compact[-1])
            assert sorted(result[:-1]) == sorted(compact[:-1]), (helper, whole, result[0], compact[0])
            assert int(result[-1].split(b'\t')[1]) == (1 if whole else count + 1)
    assert project.read_bytes() == before
    print(f'GTK explicit and all-except scopes above {limit} bytes matched compact scopes '
          f'for both tools across {count + 1} inputs.')


def placement_case(folder, binaries):
    project = folder / 'placements.ccp'
    env = dict(os.environ, XDG_CONFIG_HOME=str(folder / 'config'), GTK_A11Y='none',
               XDG_STATE_HOME=str(folder / 'state'), G_DEBUG='fatal-criticals',
               GSK_RENDERER='cairo', CC_TEST_PLACEMENTS='1')

    def command(*args, data=None):
        return subprocess.check_output((binaries / 'ccurate', *args), cwd=folder, env=env,
                                       input=data, timeout=30, text=True).strip()

    source = folder / 'source'
    source.mkdir()
    (source / 'marker').touch()
    target = folder / 'out'
    target.mkdir()
    command('init', project, 'Repeated empty marker')
    uid = command('scan', project, folder / 'marker.cci', source, 'A', '')
    command('add', project, uid, *(v for i in range(103) for v in ('marker', f'marker-{i:03d}')))
    command('approve', project)
    command('execute', project, target, '--interactive', data='COPY\n')
    subprocess.run((binaries / 'desktop-jobs', project), cwd=folder, env=env,
                   check=True, timeout=desktop_timeout(60))
    print('GTK 103 empty-file placements in File Details and Statistics passed.')


def contributor_case(folder, binaries):
    import json

    project = folder / 'project.ccp'
    env = dict(os.environ, XDG_CONFIG_HOME=str(folder / 'config'), GTK_A11Y='none',
               XDG_STATE_HOME=str(folder / 'state'), G_DEBUG='fatal-criticals',
               GSK_RENDERER='cairo', CC_TEST_CONTRIBUTORS='1')

    def command(*args):
        return subprocess.check_output((binaries / 'ccurate', *args), cwd=folder, env=env,
                                       timeout=30, text=True).strip()

    command('init', project, 'Complete contributor list')
    names = {f'name-{i:03d}' for i in range(130)}
    uuids = []
    for label in ('A', 'B', 'C'):
        source = folder / label
        source.mkdir()
        (source / 'same').write_bytes(b'one')
        if label == 'A':
            (source / 'unrelated').write_bytes(b'private')
            for name in names:
                (source / name).write_bytes(b'one')
        uuids.append(command('scan', project, folder / f'{label}.cci', source, label, ''))
        source.rename(folder / f'{label}-offline')
    subprocess.run((binaries / 'desktop-jobs', project), cwd=folder, env=env,
                   check=True, timeout=desktop_timeout(60))
    for key in ('new-names', 'new-paths'):
        entries = [json.loads(line) for line in (folder / f'{key}.jsonl').read_text().splitlines()]
        files = [(r['uuid'], r['path']) for r in entries if r['type'] == 'selection']
        assert len(files) == len(names) and set(files) == {(uuids[0], n) for n in names}
        assert entries[-1]['groups'] == 1 and entries[-1]['bytes'] == 3
        for format_name in ('csv', 'html'):
            text = (folder / f'{key}.{format_name}').read_text()
            assert all(text.count(name) == 1 for name in names)
            assert 'unrelated' not in text and key in text
    print('GTK 130 contributors with continuous scrolling, pinning and all three report formats passed.')


def large_folder_case(folder, binaries):
    """Exercise the full scrollbar separately from the multi-volume benchmark."""
    rows = int(os.environ.get('CC_WORKSPACE_ROWS', '1000000'))
    if not 1000000 <= rows <= 99999999:
        raise ValueError('Use 1,000,000 to 99,999,999 rows for large folder checks')
    (folder / 'input').mkdir()
    subprocess.run((binaries / 'catalog-scale', '--volume', str(rows), '0'),
                   cwd=folder, check=True, timeout=1800)
    project = folder / 'scroll.ccp'
    for args in [('init', project, 'Large folder'), ('attach', project, folder / '0.cci')]:
        subprocess.run((binaries / 'ccurate', *args), cwd=folder, check=True, timeout=600)
    for scale in (100, 200, 400):
        env = dict(os.environ, XDG_CONFIG_HOME=str(folder / f'config-{scale}'), GTK_A11Y='none',
                   XDG_STATE_HOME=str(folder / f'state-{scale}'), G_DEBUG='fatal-criticals',
                   GSK_RENDERER='cairo', CC_TEST_FOLDER_ROWS=str(rows), CC_TEST_FOLDER_SCALE=str(scale))
        subprocess.run((binaries / 'desktop-jobs', project), cwd=folder, env=env,
                       check=True, timeout=desktop_timeout(275))


def browsing_case(folder, binaries):
    source = folder / 'source'
    source.mkdir()
    env = dict(os.environ, XDG_CONFIG_HOME=str(folder / 'config'), GTK_A11Y='none',
               XDG_STATE_HOME=str(folder / 'state'), G_DEBUG='fatal-criticals',
               GSK_RENDERER='cairo', CC_TEST_BROWSE_FOLDERS='1')

    def command(*args):
        return subprocess.check_output((binaries / 'ccurate', *args), cwd=folder, env=env,
                                       text=True, timeout=30).strip()

    for i in range(230):
        (source / f'child-{i:03d}').mkdir()
        (source / f'item-{i:03d}').write_text(str(i))
    project = folder / 'folders.ccp'
    command('init', project, 'Browsing')
    uid = command('scan', project, folder / 'folders.cci', source, 'Folders', '')
    command('add', project, uid, *(f'item-{i:03d}' for i in range(230) for _ in range(2)))
    before = command('plan', project)
    source.rename(folder / 'unplugged')
    subprocess.run((binaries / 'desktop-jobs', project), cwd=folder, check=True,
                   env=env, timeout=desktop_timeout(60))
    assert before == command('plan', project)


def inspector_case(folder, binaries):
    import fcntl

    project = folder / 'inspect.ccp'
    source = folder / 'source'
    source.mkdir()
    for i in range(731):
        (source / f'same-{i:03d}').write_bytes(b'shared')
    with (source / 'bytes').open('wb') as file:
        file.write(b'abc')
        file.seek(0x4000f1)
        file.write(b'd')
        file.seek(0x800000)
        file.write(b'xyz')
    env = dict(os.environ, XDG_CONFIG_HOME=str(folder / 'config'), GTK_A11Y='none',
               XDG_STATE_HOME=str(folder / 'state'), G_DEBUG='fatal-criticals',
               GSK_RENDERER='cairo', CC_TEST_INSPECTOR='1')
    for args in [('init', project, 'Inspector'), ('scan', project, folder / 'source.cci',
                                                  source, 'A', '')]:
        subprocess.run((binaries / 'ccurate', *args), cwd=folder, env=env, check=True, timeout=30)
    offline = folder / 'checks'
    offline.mkdir()
    (offline / 'payload').write_bytes(b'abc')
    (offline / 'empty').touch()
    (offline / 'link').symlink_to('payload')
    with (offline / 'locked').open('wb') as writer:
        writer.write(b'busy')
        writer.flush()
        fcntl.flock(writer, fcntl.LOCK_EX)
        subprocess.run((binaries / 'ccurate', 'scan', project, folder / 'checks.cci',
                        offline, 'B', ''), cwd=folder, env=env, check=True, timeout=30)
    offline.rename(folder / 'unplugged')
    subprocess.run((binaries / 'desktop-jobs', project), cwd=folder, env=env,
                   check=True, timeout=desktop_timeout(60))


def issue_case(folder, binaries):
    from shutil import copy2

    source, target = folder / 'source', folder / 'target'
    source.mkdir()
    target.mkdir()
    raw = os.fsdecode(b'\xff') if sys.platform.startswith('linux') else ''
    names = [f'file-{i:03d}' for i in range(129)] + ['file-129%\t' + raw]
    env = dict(os.environ, XDG_CONFIG_HOME=str(folder / 'config'), GTK_A11Y='none',
               XDG_STATE_HOME=str(folder / 'state'), G_DEBUG='fatal-criticals',
               GSK_RENDERER='cairo', CC_TEST_ORIGINAL=names[-1], CC_TEST_PORTABLE="1")

    def command(*args):
        return subprocess.check_output((binaries / 'ccurate', *args), cwd=folder, env=env,
                                       text=True, timeout=30).strip()

    for i, name in enumerate(names):
        (source / name).write_bytes(f'file-{i}'.encode())
        copy2(source / name, target / ('found-' + name))
    project = folder / 'project.ccp'
    command('init', project, 'Continuous lists')
    uid = command('scan', project, folder / 'source.cci', source, 'Source', '')
    command('add', project, uid, *(path for n in names for path in (n, 'plan-' + n)))
    command('approve', project)
    for mode in ('preflight', 'validation'):
        if mode == 'validation':
            for name in names:
                (source / name).write_bytes(('changed-' + name[:8]).encode())
            command('refresh', project, uid)
        before = command('plan', project)
        subprocess.run((binaries / 'desktop-jobs', project), cwd=folder, check=True,
                       env=dict(env, CC_TEST_ISSUES=mode), timeout=desktop_timeout(60))
        assert before == command('plan', project)
        assert not (target / '.ccurate').exists()
    print('GTK filtered validation, raw proposals, stale review and complete export passed.')


def exercise(project_root, binaries):
    project = project_root / 'collection.ccp'
    first = project_root / 'one'
    second = project_root / 'two'
    target = project_root / 'target'
    for folder in (first, second, target):
        folder.mkdir()
    (first / 'original').write_bytes(b'shared' + bytes(520))
    (second / 'alias').write_bytes(b'shared' + bytes(520))
    (second / 'skip').mkdir()
    (second / 'skip' / 'nested').write_bytes(b'leave on source')
    for i in range(101):
        (first / f'private-{i:03d}').write_text(f'file-{i}', encoding='utf-8')
        (second / f'future-{i:03d}').write_text(f'future-{i}', encoding='utf-8')
    engine = binaries / 'ccurate'

    def command(*args):
        return subprocess.check_output((engine, *args), cwd=project_root, text=True,
                                       timeout=20).strip()

    command('init', project, 'Field collection')
    source = command('scan', project, project_root / 'first.cci', first, 'Primary', '')
    command('unbind', project, source)
    command('add', project, source, *[path for i in range(101)
                                     for path in (f'private-{i:03d}', f'Sorted/result-{i:03d}')])
    env = dict(os.environ, XDG_CONFIG_HOME=str(project_root / 'config'),
               XDG_STATE_HOME=str(project_root / 'state'), GTK_A11Y='none',
               GSK_RENDERER='cairo', G_DEBUG='fatal-criticals')
    subprocess.run((binaries / 'desktop-jobs', project), cwd=project_root, env=env,
                   check=True, timeout=desktop_timeout(275))
    for i in range(101):
        assert ((target / 'Sorted' / f'result-{i:03d}').read_bytes() ==
                (first / f'private-{i:03d}').read_bytes())
    command('verify-migration', project, target)
    secondary = command('status', project).splitlines()[2].split('\t')[1]
    assert command('exclusions', project, secondary) == 'exclude\tskip'
    assert (second / 'skip' / 'nested').read_bytes() == b'leave on source'
    logs = list((project_root / 'state' / 'ccurate').glob('*.log'))
    expected = [project, project_root / 'catalog-project.ccp', project_root / 'scan-project.ccp']
    log_names = [hashlib.sha256(os.fsencode(path)).hexdigest() + '.log' for path in expected]
    assert sorted(log.name for log in logs) == sorted(log_names)
    assert all(log.stat().st_mode & 0o777 == 0o600 for log in logs)
    activity = (logs[0].parent / log_names[0]).read_text(encoding='utf-8')
    assert '\tWARN\tMigration incomplete' in activity
    assert '\tINFO\tAll approved placements verified' in activity
    print('GTK scan, compound search, full selection export, supplier rounds, scoped graph, '
          'grouped usage, folder comparison, decisions, originals, '
          'virtual tree, '
          'job isolation, validation, waiting, paging, resume, migration check, audit schedule '
          'and offline archive comparison passed.')


def check_synthetic(count, ids, comparison):
    # The generator uses the same first half on each volume. Its first
    # value is a 16 GiB payload, the others are the lengths of their names.
    assert len(set(ids)) == len(ids) == 10
    size = len('DSC_000000000.ARW')
    shared = count // 2
    private = len(ids) * (count - shared)
    common_bytes = (shared - 1) * size + (1 << 34)
    groups = shared + private
    expected = [('total', groups, common_bytes + private * size),
                ('outside', groups - 1, (groups - 1) * size),
                ('single-outside', private, private * size), ('unverified', 0),
                ('paths', 1, private, private * size),
                ('paths', len(ids), shared, common_bytes)]
    for index, uid in enumerate(ids, 1):
        files = {1: private, len(ids): shared}.get(index, 0)
        length = common_bytes if index == len(ids) else files * size
        expected.extend([('bucket', index, files, length), ('shared', uid, shared, common_bytes)])
    expected.extend(('pair', left, right, shared, common_bytes)
                    for left, right in combinations(ids, 2))
    wanted = Counter('\t'.join(map(str, row)) for row in expected)
    actual = Counter(comparison.splitlines())
    assert actual == wanted, (actual - wanted, wanted - actual)
    print(f'Checked {groups} distinct payloads, {private} exclusive and all 45 pairs.', flush=True)


def check_navigation(run, project, ids, count, common):
    # The last ten serial numbers belong only to their own volume.
    if count < 20:
        return
    pages, locations = [], []
    expected = Counter(('match', source, common, str(1 << 34)) for source in ids)
    for index, source in enumerate(ids):
        started = time.monotonic()
        result = run('directory', project, source, '', 'name', '', str(count - 10), '10')
        pages.append(time.monotonic() - started)
        header, *rows = [line.split('\t') for line in result.splitlines()]
        assert header == ['page', str(count), str(count), str(count - 10)], header
        end = (index + 1) * count
        assert [row[:3] for row in rows] == [
            ['row', 'file', f'DSC_{i:09d}.ARW'] for i in range(end - 10, end)]
        started = time.monotonic()
        result = run('locations', project, source, common, '0', '15')
        locations.append(time.monotonic() - started)
        assert Counter(tuple(row.split('\t')) for row in result.splitlines()) == expected, result
    print(f'Last pages {min(pages):.3f}–{max(pages):.3f} s, '
          f'all shared locations {min(locations):.3f}–{max(locations):.3f} s.', flush=True)


def scratch_bytes(descriptors):
    """Count open scratch files once per inode, including unlinked tmpfile streams."""
    sizes = {}
    try:
        entries = list(descriptors.iterdir())
    except (FileNotFoundError, PermissionError):
        return None
    for fd in entries:
        try:
            target = os.readlink(fd)
            if not target.startswith('/') or target.startswith('/memfd:'):
                continue
            if not (target.endswith(' (deleted)') or '.cci.new.' in Path(target).name):
                continue
            info = fd.stat()
            if stat.S_ISREG(info.st_mode):
                sizes[(info.st_dev, info.st_ino)] = info.st_blocks * 512
        except PermissionError:
            return None
        except FileNotFoundError:
            # The worker may close its stream between enumeration and stat.
            continue
    return sum(sizes.values())


def workspace_program(args, folder, timeout, label, env=None):
    if not os.environ.get('CC_WORKSPACE_METER'):
        subprocess.run(args, cwd=folder, env=env, check=True, timeout=timeout)
        return
    if not sys.platform.startswith('linux') or not Path('/proc/self/fd').is_dir():
        raise RuntimeError('Workspace resource measurement needs Linux procfs')
    # wait4 accounts for this worker alone, even when two catalogs build in parallel.
    # Only inspect file descriptors of the benchmark child that we started.
    end = time.monotonic() + timeout
    peak = samples = 0
    with subprocess.Popen(args, cwd=folder, env=env) as child:
        try:
            while True:
                pid, status, usage = os.wait4(child.pid, os.WNOHANG)
                if pid:
                    child.returncode = os.waitstatus_to_exitcode(status)
                    break
                sample = scratch_bytes(Path('/proc') / str(child.pid) / 'fd')
                if sample is not None:
                    peak = max(peak, sample)
                    samples += 1
                if time.monotonic() >= end:
                    raise subprocess.TimeoutExpired(args, timeout)
                time.sleep(0.025)
        finally:
            if child.returncode is None:
                child.kill()
        if child.returncode:
            raise subprocess.CalledProcessError(child.returncode, args)
    scratch = f'{peak} bytes' if samples else 'unavailable'
    print(f'{label}, peak RSS {usage.ru_maxrss} KiB, sampled scratch {scratch} '
          f'({samples} samples).', flush=True)


def make_catalogs(count, folder, binaries, scratch):
    # A prepared set can be reused after a long or interrupted benchmark.
    # Only the temporary project and private desktop state are writable.
    inputs = os.environ.get('CC_WORKSPACE_INPUTS')
    if inputs:
        paths = [Path(name).resolve(strict=True) for name in inputs.split(os.pathsep)]
        if len(set(paths)) != 10 or len(paths) != 10 or any(not p.is_file() for p in paths):
            raise ValueError('CC_WORKSPACE_INPUTS needs ten distinct catalog files in volume order')
        return paths
    # Allow large runs to span scratch filesystems. Each generator owns
    # a private directory even if several entries use the same parent.
    parents = os.environ.get('CC_WORKSPACE_DIRS', '').split(os.pathsep)
    if len(parents) == 1:
        parents *= 10
    if len(parents) != 10:
        raise ValueError('CC_WORKSPACE_DIRS needs one directory or ten separated by the path separator')
    directories = [Path(scratch.enter_context(tempfile.TemporaryDirectory(
                   prefix='cc-volume-', dir=parent or folder))).resolve() for parent in parents]

    def generate(index):
        directory = directories[index]
        (directory / 'input').mkdir()
        started = time.monotonic()
        workspace_program((binaries / 'catalog-scale', '--volume', str(count), str(index)),
                          directory, 1800, f'Build {index}')
        path = directory / f'{index}.cci'
        print(f'Volume {index}, {path.stat().st_size} bytes, {time.monotonic() - started:.2f} s',
              flush=True)
        return path

    workers = int(os.environ.get('CC_WORKSPACE_WORKERS', '2'))
    with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
        return list(pool.map(generate, range(10)))


def workspace_case(folder, binaries, scratch):
    project = folder / 'large.ccp'
    engine = binaries / 'ccurate'

    def run(*args):
        return subprocess.check_output((engine, *args), cwd=folder, text=True, timeout=600 if count else 30).strip()

    count = int(os.environ.get('CC_WORKSPACE_ROWS', '0'))
    if os.environ.get('CC_WORKSPACE_INPUTS') and not count:
        raise ValueError('Specify CC_WORKSPACE_ROWS for the prepared catalogs')
    run('init', project, 'Ten offline sources')
    ids = []
    common = 'DSC_000000000.ARW' if count else 'shared'
    if count:
        paths = make_catalogs(count, folder, binaries, scratch)
        size = sum(path.stat().st_size for path in paths)
        if os.environ.get('CC_WORKSPACE_METER'):
            print('Catalog sizes in bytes, ' + ', '.join(str(p.stat().st_size) for p in paths))
        print(f'Ten independent catalogs, {10 * count} paths, {size} bytes.', flush=True)
        if os.environ.get('CC_WORKSPACE_PROBES'):
            workspace_program((binaries / 'catalog-scale', '--probe-volumes', *paths),
                              folder, 600, 'Lookup probes')
        ids = [run('attach', project, path) for path in paths]
    else:
        for i in range(10):
            source = folder / f'source-{i}'
            source.mkdir()
            (source / 'shared').write_bytes(b'the same')
            (source / 'private').write_bytes(bytes([i]))
            if i == 9:
                for index in range(520):
                    (source / f'large-{index:03d}').write_text(str(index))
            uid = run('scan', project, folder / f'{i}.cci', source, f'Volume {i}', '')
            ids.append(uid)
            run('unbind', project, uid)
            source.rename(folder / f'detached-{i}')
    run('add', project, ids[0], common, 'Selected/shared')
    run('approve', project)
    if count:
        print(f'Approved project before layout, {project.stat().st_size} bytes.', flush=True)
    started = time.monotonic()
    before = run('plan', project), run('compare', project)
    if count:
        print(f'Plan and full comparison took {time.monotonic() - started:.2f} s.', flush=True)
        check_synthetic(count, ids, before[1])
        check_navigation(run, project, ids, count, common)
    layout = ['[ui]', 'groups=3', 'active=0', 'dest=Selected', 'window-width=1520',
              'window-height=900', '[group0]', 'tabs=23', 'active=0', 'pos=270']
    for i, uid in enumerate(ids):
        layout += [f'[tab0.{i}]', 'view=1', f'id={uid}', 'path=',
                   f'[tab0.{10 + i}]', 'view=2', f'id={uid}', 'path=',
                   f'usage-depth={1 + i % 5}', f'treemap={str(bool(i % 2)).lower()}']
    for offset in (0, 1):
        layout += [f'[tab0.{20 + offset}]', 'view=5', 'id=', 'path=']
        layout += [f'{uid}=true' for uid in ids[2 + offset:]]
    encode = lambda s: base64.b64encode(s.encode()).decode()
    layout += ['[tab0.22]', 'view=3', f'id={ids[0]}', 'path=',
               '[group1]', 'pos=830', 'tabs=1', 'active=0', '[tab1.0]', 'view=4',
               'tab-pin=true', 'id=', 'path=', '[group2]', 'pos=540', 'tabs=1',
               'active=0', '[tab2.0]', 'view=6', 'id=', 'pinned=true',
               'path=' + encode(ids[0]), 'selection=' + encode(common)]
    run('layout-save', project, encode('\n'.join(layout) + '\n'))
    env = dict(os.environ, XDG_CONFIG_HOME=str(folder / 'config'),
               XDG_STATE_HOME=str(folder / 'state'), GTK_A11Y='none', CC_TEST_MANY_TABS='1',
               GSK_RENDERER='cairo', G_DEBUG='fatal-criticals')
    if not count:
        env['CC_TEST_LARGE_MARKS'] = '1'
    if os.environ.get('CC_TEST_ACCESSIBILITY'):
        env['GTK_A11Y'] = 'test'
    if count:
        print(f'Approved project with layout, {project.stat().st_size} bytes.', flush=True)
    rounds = int(os.environ.get('CC_WORKSPACE_ROUNDS', '1'))
    assert rounds >= 1
    if os.environ.get('CC_WORKSPACE_PROFILE'):
        # Keep a real scan active throughout the concurrent run. The temporary
        # input is sparse. Nothing outside this disposable project is scanned.
        incoming = folder / 'profile-input'
        incoming.mkdir()
        with (incoming / 'sparse').open('xb') as payload:
            payload.truncate(256 << 30)
        env.pop('CC_WORKSPACE_SCAN', None)
        workspace_program((binaries / 'desktop-jobs', project), folder,
                          desktop_timeout(300), 'Idle', env)
        env['CC_WORKSPACE_SCAN'] = str(incoming.resolve())
        rounds = 1
    for index in range(rounds):
        workspace_program((binaries / 'desktop-jobs', project), folder,
                          desktop_timeout(290 if count else 60), f'Restart {index + 1}', env)
    assert before == (run('plan', project), run('compare', project))
    if count and os.environ.get('CC_WORKSPACE_METER'):
        state = sum(file.stat().st_size for name in ('config', 'state')
                    for file in (folder / name).rglob('*') if file.is_file())
        total = size + project.stat().st_size + state
        print(f'Persistent files {total} bytes, including catalogs {size}, '
              f'project {project.stat().st_size} and private desktop state {state}.')


if __name__ == '__main__':
    if '--large-folder-only' in sys.argv:
        with tempfile.TemporaryDirectory(prefix='ccurate-range-') as tmp:
            large_folder_case(Path(tmp), Path(sys.argv[1]).resolve())
        sys.exit(0)
    if '--workspace-only' not in sys.argv:
        retry_stream_case(Path(sys.argv[1]).resolve())
        decision_pages(Path(sys.argv[1]).resolve())
        remove_source_case(Path(sys.argv[1]).resolve())
        exclusion_review_case(Path(sys.argv[1]).resolve())
        archive_lifecycle_case(Path(sys.argv[1]).resolve())
        subprocess.run((Path(sys.argv[1]).resolve() / 'desktop-jobs', '--scan-meter'),
                       env=dict(os.environ, G_DEBUG='fatal-criticals', GTK_A11Y='none',
                                GSK_RENDERER='cairo'), check=True, timeout=30)
        with tempfile.TemporaryDirectory(prefix='ccurate-manual-') as tmp:
            manual_scope_case(Path(tmp), Path(sys.argv[1]).resolve())
        origins_case(Path(sys.argv[1]).resolve())
        review_paths_case(Path(sys.argv[1]).resolve())
        with tempfile.TemporaryDirectory(prefix='ccurate-placements-') as tmp:
            placement_case(Path(tmp), Path(sys.argv[1]).resolve())
        with tempfile.TemporaryDirectory(prefix='ccurate-contributors-') as tmp:
            contributor_case(Path(tmp), Path(sys.argv[1]).resolve())
        with tempfile.TemporaryDirectory(prefix='ccurate-folders-') as tmp:
            browsing_case(Path(tmp), Path(sys.argv[1]).resolve())
        with tempfile.TemporaryDirectory(prefix='ccurate-inspector-') as tmp:
            inspector_case(Path(tmp), Path(sys.argv[1]).resolve())
        with tempfile.TemporaryDirectory(prefix='ccurate-issues-') as tmp:
            issue_case(Path(tmp), Path(sys.argv[1]).resolve())
        with tempfile.TemporaryDirectory(prefix='ccurate-gtk-') as tmp:
            exercise(Path(tmp), Path(sys.argv[1]).resolve())

    with tempfile.TemporaryDirectory(prefix='ccurate-views-') as tmp, ExitStack() as scratch:
        workspace_case(Path(tmp), Path(sys.argv[1]).resolve(), scratch)
