#!/usr/bin/env python3
"""tools/setup_list.py <setups.bin>...: adds the setups of those files (shader_cache/setups.bin, written
as the game is played) to render/setup_list.h, the list that comes with the program (render/setups.h)."""
import re, struct, sys
from pathlib import Path

LIST = Path(__file__).parent.parent / 'render' / 'setup_list.h'
text = LIST.read_text()
version = int(re.search(r'SETUP_LIST_VERSION (\d+)', text).group(1))
count = int(re.search(r'SETUP_LIST_COUNT (\d+)', text).group(1))
old = [int(x, 0) for x in re.findall(r'\b(?:0x[0-9a-f]+|\d+)\b', text[text.index('SETUP_LIST[]'):].split('{', 1)[1])]

words, setups = None, set()
files = []
for name in sys.argv[1:]:
    d = Path(name).read_bytes()
    magic, v, size = struct.unpack_from('<8sII', d)
    if magic != b'JSRFSET\0' or v != version:
        sys.exit(f'{name}: not a setups.bin of version {version}')
    words = size // 4
    n = (len(d) - 16) // size
    files.append((name, {struct.unpack_from(f'<{words}I', d, 16 + i * size) for i in range(n)}))
if count and not words:
    sys.exit('nothing to add')
at, now = 0, [0] * (words or 0)
for _ in range(count):
    n = old[at]; at += 1
    for _ in range(n):
        now[old[at]] = old[at + 1]; at += 2
    setups.add(tuple(now))
print(f'{len(setups)} in the list')
for name, found in files:
    print(f'{name}: {len(found)}, {len(found - setups)} new')
    setups |= found

out, last = [], [0] * words
for s in sorted(setups):
    diff = [i for i in range(words) if s[i] != last[i]]
    out.append(', '.join([str(len(diff))] + [f'{i}, {s[i]:#x}' for i in diff]) + ',')
    last = list(s)
head = text[:text.index('#define SETUP_LIST_COUNT')]
LIST.write_text(f'{head}#define SETUP_LIST_COUNT {len(setups)}\n#define SETUP_LIST_VERSION {version}\n'
                'static const uint32_t SETUP_LIST[] = {\n' + '\n'.join(out) + '\n};\n#endif\n')
print(f'{len(setups)} written to {LIST.name}, {sum(map(len, out)) // 1024} KB')
