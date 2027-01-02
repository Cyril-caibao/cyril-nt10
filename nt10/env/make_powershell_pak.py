#!/usr/bin/env python3
"""Build the NT10 PowerShell 7 startup probe packs (Round 31, Agent-DesktopUser).

Three packs are produced:
  build/compat/powershell_modules.pak  NT10PK01 native/PE module pack
  build/compat/powershell_tree.pak     NT10TR01 RAMFS file tree (up to 24 MiB)
  build/compat/powershell_rootfs.pak   NT10RF01 on-demand DLL rootfs (up to 24 MiB)

pwsh.exe is an apphost that locates hostfxr/hostpolicy/coreclr and then reads
managed assemblies from disk through the normal file APIs.  The probe puts the
required native DLLs in the module pack and splits the managed payload across
the two 24 MiB on-disk archives (RAMFS tree + rootfs) so NT10 can actually serve
System.Private.CoreLib.dll and System.Management.Automation.dll to CoreCLR."""
import os, struct, sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
PS = os.path.join(ROOT, 'build/tool/powershell/zip')

MODULES = [
    ('ntdll.dll', 'extract/win10_19045/System32/ntdll.dll'),
    ('KERNEL32.dll', 'extract/win10_19045/System32/kernel32.dll'),
    ('KernelBase.dll', 'extract/win10_19045/System32/KernelBase.dll'),
    ('ucrtbase.dll', 'extract/win10_19045/System32/ucrtbase.dll'),
    ('ADVAPI32.dll', 'extract/win10_19045/System32/advapi32.dll'),
    ('bcrypt.dll', 'extract/win10_19045/System32/bcrypt.dll'),
    ('rpcrt4.dll', 'extract/win10_19045/System32/rpcrt4.dll'),
    ('sechost.dll', 'extract/win10_19045/System32/sechost.dll'),
    ('msvcrt.dll', 'extract/win10_19045/System32/msvcrt.dll'),
    ('USER32.dll', 'dist/usermode_desktop/nt10_user32.dll'),
    ('win32u.dll', 'dist/usermode_desktop/nt10_win32u.dll'),
    ('GDI32.dll', 'dist/usermode_desktop/nt10_gdi32.dll'),
    ('ole32.dll', 'dist/usermode_desktop/nt10_ole32.dll'),
    ('oleaut32.dll', 'dist/usermode_desktop/nt10_oleaut32.dll'),
    ('shell32.dll', 'dist/usermode_desktop/nt10_shell32.dll'),
    ('shlwapi.dll', 'dist/usermode_desktop/nt10_shlwapi.dll'),
    ('hostfxr.dll', os.path.join(PS, 'hostfxr.dll')),
    ('hostpolicy.dll', os.path.join(PS, 'hostpolicy.dll')),
    ('coreclr.dll', os.path.join(PS, 'coreclr.dll')),
    ('clrjit.dll', os.path.join(PS, 'clrjit.dll')),
]

# Managed/native payloads served through NT10 file APIs.  Split so each archive
# stays under the 24 MiB UEFI loader cap.
TREE_FILES = [
    'pwsh.runtimeconfig.json', 'pwsh.deps.json', 'pwsh.dll',
    'Microsoft.PowerShell.ConsoleHost.dll',
    'System.Private.CoreLib.dll',
    'hostfxr.dll', 'hostpolicy.dll', 'coreclr.dll', 'clrjit.dll',
]
ROOTFS_FILES = [
    'System.Management.Automation.dll',
]

def pack_nt10pk(out, mods):
    header_len = 16 + 80 * len(mods)
    payload = bytearray(); entries = []
    for name, path in mods:
        data = open(path, 'rb').read()
        if data[:2] != b'MZ':
            raise SystemExit('not MZ: ' + path)
        while (header_len + len(payload)) % 8:
            payload.append(0)
        off = header_len + len(payload)
        entries.append((name, off, len(data)))
        payload.extend(data)
    with open(out, 'wb') as f:
        f.write(b'NT10PK01'); f.write(struct.pack('<II', len(entries), 0))
        for name, off, sz in entries:
            raw = name.encode('ascii')[:63]
            f.write(raw + b'\0' * (64 - len(raw))); f.write(struct.pack('<QQ', off, sz))
        f.write(payload)
    print(f'{out}: {os.path.getsize(out)} bytes, {len(entries)} modules')

def pack_tree(out, files):
    payload = bytearray(); entries = []
    for fn in files:
        p = os.path.join(PS, fn)
        if not os.path.exists(p):
            raise SystemExit('missing PowerShell payload: ' + fn)
        data = open(p, 'rb').read()
        entries.append(('python312\\' + fn, data))
    blob = bytearray(b'NT10TR01' + struct.pack('<II', len(entries), 0))
    for rel, data in entries:
        rb = rel.encode('ascii')
        blob += struct.pack('<II', len(rb), len(data)) + rb + data
    if len(blob) > 24 << 20:
        raise SystemExit(f'tree pack {len(blob)} exceeds 24 MiB UEFI cap')
    with open(out, 'wb') as f:
        f.write(blob)
    print(f'{out}: {len(blob)} bytes, {len(entries)} files')

def pack_rootfs(out, files):
    entries = []; payload = bytearray()
    names = []
    for fn in files:
        p = os.path.join(PS, fn)
        if not os.path.exists(p):
            raise SystemExit('missing PowerShell payload: ' + fn)
        names.append((fn, p))
    if len(names) > 64:
        raise SystemExit('too many rootfs entries')
    header_len = 16 + 80 * len(names)
    for fn, p in names:
        data = open(p, 'rb').read()
        while (header_len + len(payload)) % 8:
            payload.append(0)
        off = header_len + len(payload)
        entries.append((fn, off, len(data)))
        payload.extend(data)
    total = header_len + len(payload)
    if total > 24 << 20:
        raise SystemExit(f'rootfs pack {total} exceeds 24 MiB UEFI cap')
    with open(out, 'wb') as f:
        f.write(b'NT10RF01'); f.write(struct.pack('<II', len(entries), 0))
        for name, off, sz in entries:
            raw = name.encode('ascii')[:63]
            f.write(raw + b'\0' * (64 - len(raw))); f.write(struct.pack('<QQ', off, sz))
        f.write(payload)
    print(f'{out}: {total} bytes, {len(entries)} entries')

def main():
    build = os.path.join(ROOT, 'build/compat')
    os.makedirs(build, exist_ok=True)
    mods = [(n, os.path.join(ROOT, p) if not os.path.isabs(p) else p) for n, p in MODULES]
    pack_nt10pk(os.path.join(build, 'powershell_modules.pak'), mods)
    pack_tree(os.path.join(build, 'powershell_tree.pak'), TREE_FILES)
    pack_rootfs(os.path.join(build, 'powershell_rootfs.pak'), ROOTFS_FILES)

if __name__ == '__main__':
    main()
