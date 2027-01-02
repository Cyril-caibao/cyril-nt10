#!/usr/bin/env python3
"""Build an NT10PK01 module pack for the Microsoft Edge launch probe (Round 5).
Contains the Win10 system DLLs NT10 already uses plus msedge_elf.dll and minimal
stub DLLs for msedge_elf.dll's direct imports. msedge.exe itself is placed at
\compat\python.exe on the probe ESP so the existing user-mode bootstrap maps it."""
import struct, os, sys
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
MODULES = [
    ('ntdll.dll', 'extract/win10_19045/System32/ntdll.dll'),
    ('KERNEL32.dll', 'extract/win10_19045/System32/kernel32.dll'),
    ('KernelBase.dll', 'extract/win10_19045/System32/KernelBase.dll'),
    ('ucrtbase.dll', 'extract/win10_19045/System32/ucrtbase.dll'),
    ('ADVAPI32.dll', 'extract/win10_19045/System32/advapi32.dll'),
    ('bcrypt.dll', 'extract/win10_19045/System32/bcrypt.dll'),
    ('USER32.dll', 'dist/usermode_desktop/nt10_user32.dll'),
    ('win32u.dll', 'dist/usermode_desktop/nt10_win32u.dll'),
    ('GDI32.dll', 'dist/usermode_desktop/nt10_gdi32.dll'),
    ('rpcrt4.dll', 'extract/win10_19045/System32/rpcrt4.dll'),
    ('sechost.dll', 'extract/win10_19045/System32/sechost.dll'),
    ('msvcrt.dll', 'extract/win10_19045/System32/msvcrt.dll'),
    ('VCRUNTIME140.dll', 'compat/python/vcruntime140.dll'),
    ('VCRUNTIME140_1.dll', 'compat/python/vcruntime140_1.dll'),
    ('msedge_elf.dll', 'compat/tools/edge/extracted/msedge_elf.dll'),
    ('ole32.dll', 'dist/usermode_desktop/nt10_ole32.dll'),
    ('oleaut32.dll', 'dist/usermode_desktop/nt10_oleaut32.dll'),
    ('version.dll', 'build/compat/stubs/version.dll'),
    ('dbghelp.dll', 'build/compat/stubs/dbghelp.dll'),
    ('winmm.dll', 'build/compat/stubs/winmm.dll'),
    ('shell32.dll', 'dist/usermode_desktop/nt10_shell32.dll'),
    ('shlwapi.dll', 'dist/usermode_desktop/nt10_shlwapi.dll'),
    ('userenv.dll', 'build/compat/stubs/userenv.dll'),
    ('api-ms-win-core-winrt-error-l1-1-1.dll', 'build/compat/stubs/api-ms-win-core-winrt-error-l1-1-1.dll'),
    ('api-ms-win-core-winrt-l1-1-0.dll', 'build/compat/stubs/api-ms-win-core-winrt-l1-1-0.dll'),
    ('api-ms-win-core-winrt-string-l1-1-0.dll', 'build/compat/stubs/api-ms-win-core-winrt-string-l1-1-0.dll'),
    ('api-ms-win-core-synch-l1-2-0.dll', 'build/compat/stubs/api-ms-win-core-synch-l1-2-0.dll'),
    ('bcryptprimitives.dll', 'build/compat/stubs/bcryptprimitives.dll'),
]
def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'build/compat/edge_modules.pak')
    entries=[]; payload=bytearray(); header_len=16+80*len(MODULES)
    for name, rel in MODULES:
        path=os.path.join(ROOT, rel); data=open(path,'rb').read()
        if data[:2]!=b'MZ': raise SystemExit('not MZ: '+path)
        while (header_len+len(payload))%8: payload.append(0)
        off=header_len+len(payload); entries.append((name,off,len(data))); payload.extend(data)
    with open(out,'wb') as f:
        f.write(b'NT10PK01'); f.write(struct.pack('<II',len(entries),0))
        for name,off,sz in entries:
            raw=name.encode('ascii')[:63]; f.write(raw+b'\0'*(64-len(raw))); f.write(struct.pack('<QQ',off,sz))
        f.write(payload)
    print(f'wrote {out} ({os.path.getsize(out)} bytes, {len(entries)} modules)')
if __name__=='__main__': main()
