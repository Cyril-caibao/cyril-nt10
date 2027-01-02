#!/usr/bin/env python3
"""Build the NT10RF01 rootfs archive: raw x64 PYDs and extra runtime DLLs
loaded on demand by the kernel-assisted LoadLibrary/GetProcAddress syscalls
and served through the read-only RAM filesystem."""
import struct, sys, os, glob

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))

def collect():
    files = []
    for ext in ('*.pyd',):
        for p in sorted(glob.glob(os.path.join(ROOT, 'compat/python', ext))):
            files.append((os.path.basename(p), p))
    for name in ('libcrypto-3.dll', 'libssl-3.dll', 'libffi-8.dll', 'sqlite3.dll'):
        p = os.path.join(ROOT, 'compat/python', name)
        if os.path.exists(p):
            files.append((name, p))
    # Round 12: minimal ws2_32.dll stub so ctypes.windll.ws2_32 (used by
    # sqlmap's win_inet_pton) can resolve InetNtopW/InetPtonW/WSAGetLastError.
    p = os.path.join(ROOT, 'compat/system32', 'ws2_32.dll')
    if os.path.exists(p):
        files.append(('ws2_32.dll', p))
    # Round 17: real Microsoft Edge private DLL for loader proof (optional).
    p = os.path.join(ROOT, 'compat/downloads/edge/work/edge_payload/Chrome-bin/159.0.4402.78/msedge_elf.dll')
    if os.path.exists(p):
        files.append(('msedge_elf.dll', p))
    if '--with-edge-data' in sys.argv:
        ed = os.path.join(ROOT, 'compat/downloads/edge/work/edge_payload/Chrome-bin/159.0.4402.78')
        for name in ('icudtl.dat', 'resources.pak', 'msedge_100_percent.pak',
                     'msedge_200_percent.pak', 'v8_context_snapshot.bin'):
            p = os.path.join(ed, name)
            if os.path.exists(p):
                files.append((name, p))
        p = os.path.join(ed, 'Locales', 'en-US.pak')
        if os.path.exists(p):
            files.append(('en-US.pak', p))
    return files

def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    out = args[0] if args else os.path.join(ROOT, 'build/compat/rootfs.pak')
    os.makedirs(os.path.dirname(out), exist_ok=True)
    mods = collect()
    if len(mods) > 64:
        raise SystemExit(f'too many rootfs entries: {len(mods)} (>64)')
    header_len = 16 + 80 * len(mods)
    payload = bytearray()
    entries = []
    for name, path in mods:
        data = open(path, 'rb').read()
        if data[:2] != b'MZ' and not name.endswith(('.dat', '.pak', '.bin')):
            raise SystemExit(f'not MZ: {path}')
        while (header_len + len(payload)) % 8:
            payload.append(0)
        off = header_len + len(payload)
        entries.append((name, off, len(data)))
        payload.extend(data)
    with open(out, 'wb') as f:
        f.write(b'NT10RF01')
        f.write(struct.pack('<II', len(entries), 0))
        for name, off, sz in entries:
            raw = name.encode('ascii')[:63]
            f.write(raw + b'\0' * (64 - len(raw)))
            f.write(struct.pack('<QQ', off, sz))
        f.write(payload)
    print(f'wrote {out} ({os.path.getsize(out)} bytes, {len(entries)} entries)')
    for name, off, sz in entries:
        print(f'  {name:20s} {sz:9d} @ +0x{off:x}')

if __name__ == '__main__':
    main()
