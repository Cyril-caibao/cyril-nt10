#!/usr/bin/env python3
"""Build a simple NT10PK01 module pack from original Windows PE files."""
import struct, sys, os

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
MODULES = [
    ('ntdll.dll', 'extract/win10_19045/System32/ntdll.dll'),
    ('KERNEL32.dll', 'extract/win10_19045/System32/kernel32.dll'),
    ('KernelBase.dll', 'extract/win10_19045/System32/KernelBase.dll'),
    ('ucrtbase.dll', 'extract/win10_19045/System32/ucrtbase.dll'),
    ('ADVAPI32.dll', 'extract/win10_19045/System32/advapi32.dll'),
    ('bcrypt.dll', 'extract/win10_19045/System32/bcrypt.dll'),
    ('USER32.dll', 'extract/win10_19045/System32/user32.dll'),
    ('rpcrt4.dll', 'extract/win10_19045/System32/rpcrt4.dll'),
    ('sechost.dll', 'extract/win10_19045/System32/sechost.dll'),
    ('msvcrt.dll', 'extract/win10_19045/System32/msvcrt.dll'),
    ('VCRUNTIME140.dll', 'compat/python/vcruntime140.dll'),
    ('VCRUNTIME140_1.dll', 'compat/python/vcruntime140_1.dll'),
    ('python3.dll', 'compat/python/python3.dll'),
    ('_sqlite3.pyd', 'compat/python/_sqlite3.pyd'),
    ('_ssl.pyd', 'compat/python/_ssl.pyd'),
    ('_socket.pyd', 'compat/python/_socket.pyd'),
    ('select.pyd', 'compat/python/select.pyd'),
    ('_bz2.pyd', 'compat/python/_bz2.pyd'),
    ('pyexpat.pyd', 'compat/python/pyexpat.pyd'),
    ('_hashlib.pyd', 'compat/python/_hashlib.pyd'),
    ('unicodedata.pyd', 'compat/python/unicodedata.pyd'),
    ('sqlite3.dll', 'compat/python/sqlite3.dll'),
    ('libcrypto-3.dll', 'compat/python/libcrypto-3.dll'),
    ('libssl-3.dll', 'compat/python/libssl-3.dll'),
    ('libffi-8.dll', 'compat/python/libffi-8.dll'),
    ('_ctypes.pyd', 'compat/python/_ctypes.pyd'),
    ('ole32.dll', 'build/compat/stubs/ole32.dll'),
    ('oleaut32.dll', 'build/compat/stubs/oleaut32.dll'),
    ('WS2_32.dll', 'build/compat/stubs/ws2_32.dll'),
    ('CRYPT32.dll', 'build/compat/stubs/crypt32.dll'),
    ('IPHLPAPI.dll', 'build/compat/stubs/iphlpapi.dll'),
    ('VERSION.dll', 'build/compat/stubs/version.dll'),
    ('api-ms-win-core-winrt-l1-1-0.dll', 'build/compat/stubs/api-ms-win-core-winrt-l1-1-0.dll'),
    ('api-ms-win-core-winrt-string-l1-1-0.dll', 'build/compat/stubs/api-ms-win-core-winrt-string-l1-1-0.dll'),
    ('combase.dll', 'build/compat/stubs/api-ms-win-core-winrt-l1-1-0.dll'),
    ('winrtstring.dll', 'build/compat/stubs/api-ms-win-core-winrt-string-l1-1-0.dll'),
]

def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'build/compat/modules.pak')
    os.makedirs(os.path.dirname(out), exist_ok=True)
    entries = []
    payload = bytearray()
    header_len = 16 + 80 * len(MODULES)
    for name, rel in MODULES:
        path = os.path.join(ROOT, rel)
        data = open(path, 'rb').read()
        if data[:2] != b'MZ':
            raise SystemExit(f'not MZ: {path}')
        while (header_len + len(payload)) % 8:
            payload.append(0)
        off = header_len + len(payload)
        entries.append((name, off, len(data)))
        payload.extend(data)
        print(f'  {name:18s} {len(data):9d} bytes @ +0x{off:x}')
    with open(out, 'wb') as f:
        f.write(b'NT10PK01')
        f.write(struct.pack('<II', len(entries), 0))
        for name, off, sz in entries:
            raw = name.encode('ascii')[:63]
            f.write(raw + b'\0' * (64 - len(raw)))
            f.write(struct.pack('<QQ', off, sz))
        f.write(payload)
    print(f'wrote {out} ({os.path.getsize(out)} bytes, {len(entries)} modules)')

if __name__ == '__main__':
    main()
