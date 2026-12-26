#!/usr/bin/env python3
"""tools/profile.py -- reads a profile of the main thread (host/profile.cpp: the Debug page's Profile).

usage: tools/profile.py jsrf_profile_<when>.bin jsrf_port.exe [options]     (the .pdb beside the .exe)
  --late               only the frames that were late        --heavy MS    only those with more work than this
  --from S --to S      only this part, in seconds            --ghz A-B     only at these clocks
  --top N              rows a table (40)
  --callers NAME       who calls it (by its own time and that of what it calls)
  --tree MS            the calls from the top down, those of at least so much a frame

All times are ms a frame: the share of the looks taken while the main thread worked, times the frames'
mean work. "own": in the function itself; "all": with what it calls. Needs llvm-symbolizer.
"""
import argparse, collections, os, re, struct, subprocess, sys

HEAD, MODULE, LOOK, FRAME, NAME = 1, 2, 3, 4, 5
FRAME_KEYS = 'us frame work late draws khz busy core gpu picture thread'.split()


def text(words):
    return struct.pack('<%dI' % len(words), *words).split(b'\0')[0].decode('latin1')


def read(path):
    data = open(path, 'rb').read()
    w = struct.unpack('<%dI' % (len(data) // 4), data[:len(data) // 4 * 4])
    p = dict(version='?', modules=[], looks=[], frames=[], names={})
    at = 0
    while at < len(w):
        kind, n = w[at] & 0xFF, w[at] >> 8 & 0x7FFFFF
        if not n or at + n > len(w):
            break                       # (cut off: the game ended while it was taken)
        r = w[at + 1:at + n]
        if kind == HEAD:
            p['version'] = text(r[1:5])
        elif kind == MODULE:
            p['modules'].append((r[0], r[1], text(r[2:10])))
        elif kind == LOOK:
            p['looks'].append((r[0], r[1], r[2], r[3:7], r[7:], w[at] >> 31))
        elif kind == FRAME:
            p['frames'].append(dict(zip(FRAME_KEYS, r)))
        elif kind == NAME:
            p['names'][r[0]] = (text(r[2:12]), r[1])
        at += n
    return p


class Symbols:
    """An address's functions, innermost first (inlined ones too), as (name, file)."""
    def __init__(self, p, exe):
        self.p, self.exe, self.known = p, exe, {}
        self.base, self.size = next((b, s) for b, s, n in p['modules'] if n.lower() == os.path.basename(exe).lower()
                                    or n.lower().startswith('jsrf_port'))

    def inside(self, a):
        return 0 <= a - self.base < self.size

    def load(self, addresses):
        want = sorted(a for a in addresses if self.inside(a) and a not in self.known)
        out = subprocess.run(['llvm-symbolizer', '--relative-address', '--obj=' + self.exe, '--demangle', '--output-style=LLVM'],
                             input=''.join('0x%x\n' % (a - self.base) for a in want), capture_output=True, text=True).stdout
        for a, block in zip(want, out.split('\n\n')):
            lines = [l for l in block.split('\n') if l]
            got = []
            for f, where in zip(lines[::2], lines[1::2]):
                f = re.sub(r"\(.*", '', f.replace("`anonymous namespace'::", '').replace('(anonymous namespace)::', ''))
                got.append((f.lstrip('_') or '?', re.sub(r':\d+(:\d+)?$', '', where).replace('\\', '/')))
            self.known[a] = got or [('?', '?')]

    def of(self, a):
        if a in self.known:
            return self.known[a]
        for b, s, n in self.p['modules']:
            if 0 <= a - b < s:
                name = self.p['names'].get(a)
                self.known[a] = [(n + '!' + (name[0] if name and name[1] < 4096 else '%x' % (a - b)), n)]
                return self.known[a]
        self.known[a] = [('? (outside every module)', '?')]
        return self.known[a]


def group(file):
    for part, name in (('jet2/src/JSRF', 'the game'), ('jet2/src/MUSASHI', 'MUSASHI'), ('jet2/src/CRI', 'CRI (sound streams)'),
                       ('src/JSRF', 'the game (our replacements)'), ('src/D3D', 'our Direct3D: calls'), ('host/d3d', 'our Direct3D: draws'),
                       ('render/vk', 'Vulkan backend'), ('render/backend', 'Vulkan backend'), ('render/', 'renderer'),
                       ('host/memory.c', 'memory copies and compares'), ('host/', 'host'), ('compiler_rt', 'compiler helpers')):
        if part in file:
            return name
    return file.rsplit('/', 1)[-1] if file != '?' else '?'


def main():
    o = argparse.ArgumentParser(usage=__doc__)
    o.add_argument('profile'); o.add_argument('exe')
    o.add_argument('--late', action='store_true'); o.add_argument('--heavy', type=float, default=0)
    o.add_argument('--from', dest='a', type=float, default=0); o.add_argument('--to', type=float, default=1e9)
    o.add_argument('--ghz'); o.add_argument('--top', type=int, default=40)
    o.add_argument('--callers'); o.add_argument('--tree', type=float)
    o = o.parse_args()
    p = read(o.profile)
    lo, hi = map(float, o.ghz.split('-')) if o.ghz else (0, 99)
    frames, was = {}, None
    for f in p['frames']:
        for k in ('gpu', 'picture', 'thread'):
            f['d_' + k] = (f[k] - was[k]) / 1000 if was else 0.0
        was = f
        f['ms'] = f['work'] / 1000
        if f['ms'] <= 250 and (f['late'] or not o.late) and f['ms'] >= o.heavy and o.a <= f['us'] / 1e6 <= o.to and lo <= f['khz'] / 1e6 <= hi:
            frames[f['frame']] = f
    looks = [l for l in p['looks'] if l[1] in frames and not l[5]]
    n = len(frames)
    print('%s: %s, %d frames of %d, %d looks at their work' % (os.path.basename(o.profile), p['version'], n, len(p['frames']), len(looks)))
    if not n or not looks:
        return
    mean = lambda k: sum(f[k] for f in frames.values()) / n
    work = mean('ms')
    print('a frame: %.2f ms of work, %d draws, %d late (%.0f%%), %.2f GHz; the GPU %.2f ms, waits for a picture %.2f, for the Vulkan thread %.2f'
          % (work, mean('draws'), sum(f['late'] for f in frames.values()), 100 * mean('late'), mean('khz') / 1e6,
             mean('d_gpu'), mean('d_picture'), mean('d_thread')))
    sym = Symbols(p, o.exe)
    sym.load({a for l in looks for a in [l[2]]} | {a - 1 for l in looks for a in l[4] + l[3]})
    each = work / len(looks)
    own, whole, groups, up, tree = (collections.Counter() for _ in range(5))
    source = {}
    for us, frame, eip, top, back, waits in looks:
        chain = list(sym.of(eip))
        # outside the program or at a function's first bytes, its caller isn't in the chain of frames: it is at esp
        if not sym.inside(eip):
            first = back[0] if back else 0
            extra = next((a for a in top if sym.inside(a) and a != first), None)
            if extra:
                chain += sym.of(extra - 1)
        for a in back:
            chain += sym.of(a - 1) if sym.inside(a) else []
        for f, s in chain:
            source.setdefault(f, s)
        own[chain[0][0]] += 1
        # the group: the first of the program's files above a library's or a copy's
        groups[group(chain[0][1])] += 1
        for f in {f for f, _ in chain}:
            whole[f] += 1
        if o.callers:
            for i, (f, _) in enumerate(chain):
                if f == o.callers:
                    j = i + 1
                    while j < len(chain) and chain[j][0] == f: j += 1
                    up[' < '.join(c[0] for c in chain[j:j + 3])] += 1
                    break
        if o.tree is not None:
            path = ()
            for f, _ in reversed(chain):
                if path and path[-1] == f: continue
                path += (f,)
                tree[path] += 1

    def table(title, count, extra=lambda k: ''):
        print('\n' + title)
        for k, v in count.most_common(o.top):
            print('  %6.2f ms %5.1f%%  %s%s' % (v * each, 100.0 * v / len(looks), k, extra(k)))
    if o.callers:
        return table('callers of ' + o.callers, up)
    if o.tree is not None:
        def show(path):
            print('%6.2f %s%s' % (tree[path] * each, '  ' * (len(path) - 1), path[-1]))
            for q in sorted((q for q in tree if len(q) == len(path) + 1 and q[:len(path)] == path and tree[q] * each >= o.tree),
                            key=lambda q: -tree[q]):
                show(q)
        for q in sorted((q for q in tree if len(q) == 1 and tree[q] * each >= o.tree), key=lambda q: -tree[q]):
            show(q)
        return
    table('by part (own)', groups)
    table('own', own, lambda k: '   ' + '/'.join(source[k].split('/')[-2:]))
    table('all (with what it calls)', whole)


main()
