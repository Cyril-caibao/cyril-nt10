#!/usr/bin/env python3
"""Decode NT10 serial RLE primary-surface snapshots into PNG files."""
import sys, re
from PIL import Image

def decode(log_path, out_prefix):
    snaps = {}
    cur = None
    with open(log_path, 'r', errors='replace') as f:
        for raw in f:
            line = raw.strip()
            m = re.match(r'^\[snap\] NT10SNAP (\d+) (\d+) (\d+) 32bpp$', line)
            if m:
                tag, w, h = map(int, m.groups())
                cur = {'tag': tag, 'w': w, 'h': h, 'pix': []}
                snaps[tag] = cur
                continue
            if line.startswith('[snap] R ') and cur is not None:
                for tok in line[9:].split():
                    if ':' not in tok:
                        continue
                    cs, col = tok.split(':', 1)
                    cnt = int(cs, 16)
                    c = int(col, 16)
                    cur['pix'].extend([(cnt, c)])
                continue
            if line.startswith('[snap] NT10SNAP_END'):
                if cur is not None:
                    total = sum(c for c, _ in cur['pix'])
                    print(f"tag={cur['tag']} {cur['w']}x{cur['h']} pixels={total}")
                cur = None
    for tag, s in sorted(snaps.items()):
        total = sum(c for c, _ in s['pix'])
        if total != s['w'] * s['h']:
            raise SystemExit(f"tag {tag}: pixel count {total} != {s['w']*s['h']}")
        pix = []
        for cnt, c in s['pix']:
            rgb = bytes(((c >> 16) & 255, (c >> 8) & 255, c & 255))
            pix.append(rgb * cnt)
        img = Image.frombytes('RGB', (s['w'], s['h']), b''.join(pix))
        out = f"{out_prefix}_{tag}.png"
        img.save(out, optimize=True)
        print('wrote', out)

if __name__ == '__main__':
    decode(sys.argv[1], sys.argv[2])
