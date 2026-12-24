"""tools/backend_test/show.py <a> <b>: the screens show.c wrote, one backend's against the other's."""
import struct, sys

WHAT = ['as it is', 'fxaa', 'smaa_low', 'smaa_medium', 'smaa_high', 'smaa_ultra', "a wide menu's sides", 'our menus',
        "bars in the picture's colour", 'all together']


def screen(path, w=900, h=480):
    d = open(path, 'rb').read()
    x = struct.unpack('>25I', d[:100])
    o, bpp, bpl = x[0] + x[19] * 12, x[11] // 8, x[12]
    return [d[o + y * bpl:o + y * bpl + w * bpp] for y in range(h)]


bad = 0
for n, what in enumerate(WHAT):
    a, b = (screen('%s-%d.xwd' % (p, n)) for p in sys.argv[1:3])
    off = most = 0
    for ra, rb in zip(a, b):
        for i in range(0, len(ra), 4):
            m = max(abs(ra[i + k] - rb[i + k]) for k in range(3))
            most = max(most, m)
            off += m > 3
    plain = len({bytes(r) for r in a}) < 20
    ok = off < 900 * 480 // 1000 and not plain
    bad += not ok
    print('%s %-30s %d pixels differ, by up to %d%s' % ('ok  ' if ok else 'FAIL', what, off, most, '; no picture' if plain else ''))
print('%d checks, %d failed' % (len(WHAT), bad))
sys.exit(bad != 0)
