#!/bin/bash
# the test window's picture as the screen has it: red low left, blue low right, green high left,
# yellow high right, black bars at the sides (needs xwd and Python's Pillow)
xwd -root -silent -out /tmp/backend_test.xwd && python3 - <<'PY'
import struct, sys
d = open('/tmp/backend_test.xwd', 'rb').read()
h = struct.unpack('>25I', d[:100]); hs, w, hh, bpp, bpl, nc = h[0], h[4], h[5], h[11], h[12], h[19]
o = hs + nc * 12
def px(x, y): b = d[o + y * bpl + x * bpp // 8:][:3]; return (b[2], b[1], b[0])
xs = [x for y in range(0, hh, 4) for x in range(0, w, 4) if px(x, y) in ((255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0))]
ys = [y for y in range(0, hh, 4) for x in range(0, w, 4) if px(x, y) in ((255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0))]
if not xs: sys.exit('     no picture on the screen')
x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
got = [px(x0 + 20, y1 - 20), px(x1 - 20, y1 - 20), px(x0 + 20, y0 + 20), px(x1 - 20, y0 + 20)]
print('     screen: picture %dx%d at %d,%d' % (x1 - x0 + 4, y1 - y0 + 4, x0, y0), got)
sys.exit(got != [(255, 0, 0), (0, 0, 255), (0, 255, 0), (255, 255, 0)])
PY
