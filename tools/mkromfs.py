#!/usr/bin/env python3
"""Generate romfs.c and romfs.h from files in a directory."""
import os, sys

SRC = sys.argv[1] if len(sys.argv) > 1 else "../romfs"
OUT = sys.argv[2] if len(sys.argv) > 2 else "../kernel/romfs.c"
HDR = sys.argv[3] if len(sys.argv) > 3 else "../kernel/romfs.h"

files = []
for root, dirs, names in os.walk(SRC):
    for n in names:
        path = os.path.join(root, n)
        rel = os.path.relpath(path, SRC)
        with open(path, 'rb') as f:
            data = f.read()
        files.append((rel, data))

# Sort for determinism
files.sort(key=lambda x: x[0])

lines = []
lines.append('#include "romfs.h"\n')
lines.append('')

for idx, (name, data) in enumerate(files):
    arr_name = f'__rf_{idx}'
    lines.append(f'static const u8 {arr_name}[{len(data)}] = {{')
    for i in range(0, len(data), 16):
        chunk = data[i:i+16]
        hexvals = ','.join(f'0x{b:02X}' for b in chunk)
        lines.append(f'  {hexvals},')
    lines.append('};')
    lines.append('')

# File table
lines.append('static const romfs_entry __romfs_files[] = {')
for idx, (name, data) in enumerate(files):
    lines.append(f'  {{"{name}", __rf_{idx}, {len(data)}}},')
lines.append('};')
lines.append('')
lines.append(f'const romfs_t romfs_root = {{ {len(files)}, __romfs_files }};')
lines.append('')

with open(OUT, 'w') as f:
    f.write('\n'.join(lines))

# Write header
with open(HDR, 'w') as f:
    f.write('#ifndef ROMFS_H\n#define ROMFS_H\n\n#include "hilalos.h"\n\ntypedef struct {\n    const char *name;\n    const u8   *data;\n    u32         size;\n} romfs_entry;\n\ntypedef struct {\n    u32          count;\n    const romfs_entry *entries;\n} romfs_t;\n\nextern const romfs_t romfs_root;\n\n#endif\n')

print(f"mkromfs: {len(files)} files -> {OUT}")
