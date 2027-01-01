#!/usr/bin/env python3
"""Pack a directory tree into NT10TR01 TLV format for RAMFS seeding.

header: magic "NT10TR01" (8) + u32 count + u32 reserved
entry : u32 pathlen + u32 datalen + path bytes + data bytes
Paths are stored relative to the RAMFS root, separated by backslashes.
"""
import os, struct, sys

def main():
    root = sys.argv[1] if len(sys.argv) > 1 else 'build/tool/sqlmap_ziproot'
    out = sys.argv[2] if len(sys.argv) > 2 else 'build/tool/tree.pak'
    entries = []
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames.sort(); filenames.sort()
        dirnames[:] = [d for d in dirnames if d != '__pycache__']
        for fn in filenames:
            if fn.endswith(('.pyc', '.pyo')):
                continue
            full = os.path.join(dirpath, fn)
            rel = 'sqlmap\\' + os.path.relpath(full, root).replace('/', '\\')
            with open(full, 'rb') as f:
                data = f.read()
            entries.append((rel, data))
    blob = bytearray()
    blob += b'NT10TR01' + struct.pack('<II', len(entries), 0)
    for rel, data in entries:
        rb = rel.encode('ascii')
        blob += struct.pack('<II', len(rb), len(data)) + rb + data
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, 'wb') as f:
        f.write(blob)
    print(f'tree.pak: {len(entries)} files, {len(blob)} bytes -> {out}')

if __name__ == '__main__':
    main()
