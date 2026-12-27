#!/usr/bin/env python3
"""tools/layouts.py -- the structures of the game's side (jet2, src, the host's xtl.h files) have the same
layout in the Windows and the Linux build: each record's size, alignment and fields' offsets, as clang lays
them out for both. The game's files are read into its structures and its assembly has offsets in it, so a
difference is a bug.
usage: tools/layouts.py <zig> [file...]"""
import concurrent.futures as cf, os, re, subprocess, sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ZIG = sys.argv[1]
LIB = os.path.join(os.path.dirname(os.path.realpath(ZIG)), 'lib')
MODE = ['-DJSRF_PORT', '-fms-extensions', '-w', '-fsyntax-only', '-msse2', '-Xclang', '-fdump-record-layouts-complete',
        '-Iinclude', '-Ijet2/src']
CXX = ['-x', 'c++', '-nostdinc++', '-Iinclude/vc7', '-Xclang', '-fno-wchar', '-include', 'include/port_prelude.h']
CC = ['-x', 'c', '-std=gnu89', '-Wno-error=implicit-function-declaration', '-Wno-error=int-conversion',
      '-Wno-error=incompatible-pointer-types']
inc = lambda *d: [a for x in d for a in ('-isystem', os.path.join(LIB, x))]
TARGET = {
    'windows': ['--target=i686-windows-gnu', '-nostdinc'] + inc('include', 'libc/include/any-windows-any'),
    'linux': ['--target=i686-linux-gnu', '-nostdinc', '-fshort-wchar', '-mms-bitfields', '-malign-double', '-Ios/linux/include']
             + inc('include', 'libc/include/x86-linux-gnu', 'libc/include/generic-glibc', 'libc/include/x86-linux-any',
                   'libc/include/any-linux-any'),
}
LINE = re.compile(r'^\s*(\d+(?::[\d-]+)?)? \| (.*)$')


def layouts(target, f):
    flags = TARGET[target] + MODE + (CC if f.endswith('.c') else CXX) + (['-fpack-struct=4'] if '/JSRF/' in f else [])
    run = lambda: subprocess.run([ZIG, 'clang'] + flags + [f], cwd=HERE, capture_output=True, text=True, errors='replace')
    p = run()
    if p.returncode:                 # clang 18 falls over some records nobody uses: only the used ones then
        flags[flags.index('-fdump-record-layouts-complete')] = '-fdump-record-layouts'
        p = run()
    out = {}
    for block in p.stdout.split('*** Dumping AST Record Layout')[1:]:
        rows = [m.groups() for m in map(LINE.match, block.splitlines()) if m]
        if not rows:
            continue
        name = re.sub(r' \(empty\)| at [^)]*', '', rows[0][1])
        if 'unnamed' in name or 'type-parameter' in name:
            continue
        # offsets and field names; types are left out (unnamed ones carry their header's path)
        fields = [(o, t.split()[-1]) for o, t in rows[1:] if o and 'unnamed' not in t and 'anonymous' not in t]
        end = [t for o, t in rows if o is None]
        size = re.search(r'sizeof=(\d+)', ' '.join(end))
        align = re.search(r'[^v]align=(\d+)', ' '.join(end))
        out[name] = (size and size.group(1), align and align.group(1), fields)
    return p.returncode, out, p.stderr


def one(f):
    a, b = layouts('windows', f), layouts('linux', f)
    bad = [n for n in a[1] if n in b[1] and a[1][n] != b[1][n]]
    return f, a[0] or b[0], len(set(a[1]) & set(b[1])), {n: (a[1][n], b[1][n]) for n in bad}, a[2] + b[2]


def main():
    files = sys.argv[2:]
    if not files:
        for d in ('jet2/src/JSRF', 'jet2/src/MUSASHI', 'jet2/src/CRI', 'src'):
            for r, _, fs in os.walk(os.path.join(HERE, d)):
                files += [os.path.relpath(os.path.join(r, x), HERE) for x in fs if x.endswith(('.c', '.cpp'))]
    seen, bad, failed = 0, {}, 0
    with cf.ThreadPoolExecutor(os.cpu_count()) as ex:
        for f, rc, n, diff, err in ex.map(one, sorted(files)):
            seen += n
            if rc:
                failed += 1
                print('not compiled:', f, next((l for l in err.splitlines() if 'error' in l), ''))
            for name, d in diff.items():
                bad.setdefault(name, (f, d))
    for name, (f, (w, l)) in sorted(bad.items()):
        print(f'{name}  ({f})\n  windows: size {w[0]} align {w[1]}\n  linux:   size {l[0]} align {l[1]}')
        for x, y in zip(w[2], l[2]):
            if x != y:
                print('  first difference:', x, y)
                break
    print(f'{len(files)} files, {seen} layouts compared, {len(bad)} structures differ, {failed} files not compiled')
    return 1 if bad or failed else 0


sys.exit(main())
