#!/usr/bin/env python3
"""pe10_compare.py — 对比原版 Win10 22H2 ntoskrnl.exe 与自研 nt10krnl.exe 的 PE 关键字段。"""
import json
import sys
import pefile


def snap(path):
    pe = pefile.PE(path, fast_load=False)
    oh = pe.OPTIONAL_HEADER
    fh = pe.FILE_HEADER
    secs = []
    for s in pe.sections:
        secs.append({
            "name": s.Name.rstrip(b"\0").decode("latin1"),
            "va": hex(s.VirtualAddress),
            "vsize": hex(s.Misc_VirtualSize),
            "raw": hex(s.PointerToRawData),
            "rawsize": hex(s.SizeOfRawData),
            "chars": hex(s.Characteristics),
        })
    dirs = {}
    for i, d in enumerate(oh.DATA_DIRECTORY):
        if d.VirtualAddress or d.Size:
            dirs[str(i)] = {"rva": hex(d.VirtualAddress), "size": hex(d.Size)}
    exp = getattr(pe, "DIRECTORY_ENTRY_EXPORT", None)
    imp = getattr(pe, "DIRECTORY_ENTRY_IMPORT", [])
    lc = getattr(pe, "DIRECTORY_ENTRY_LOAD_CONFIG", None)
    lc_info = None
    if lc:
        st = lc.struct
        lc_info = {
            "Size": st.Size,
            "SecurityCookie": hex(st.SecurityCookie),
            "GuardCFCheckFunctionPointer": hex(st.GuardCFCheckFunctionPointer),
            "GuardCFDispatchFunctionPointer": hex(st.GuardCFDispatchFunctionPointer),
            "GuardCFFunctionTable": hex(st.GuardCFFunctionTable),
            "GuardCFFunctionCount": st.GuardCFFunctionCount,
            "GuardFlags": hex(st.GuardFlags),
        }
    res = []
    rdir = getattr(pe, "DIRECTORY_ENTRY_RESOURCE", None)
    if rdir:
        for e in rdir.entries:
            res.append(e.id if e.id is not None else (e.name.string.decode("utf-8", "replace") if e.name else None))
    dbg = []
    for d in getattr(pe, "DIRECTORY_ENTRY_DEBUG", []):
        dbg.append({"type": d.struct.Type, "size": d.struct.SizeOfData})
    gfids = None
    for sec in pe.sections:
        if sec.Name.rstrip(b"\0") == b"GFIDS":
            gfids = {"rva": hex(sec.VirtualAddress), "vsize": hex(sec.Misc_VirtualSize),
                     "rawsize": hex(sec.SizeOfRawData), "chars": hex(sec.Characteristics)}
    rel = getattr(pe, "DIRECTORY_ENTRY_BASERELOC", [])
    return {
        "path": path,
        "size": len(open(path, "rb").read()),
        "sha256": __import__("hashlib").sha256(open(path, "rb").read()).hexdigest(),
        "dos": {"e_magic": hex(pe.DOS_HEADER.e_magic), "e_lfanew": hex(pe.DOS_HEADER.e_lfanew)},
        "file_header": {
            "Machine": hex(fh.Machine),
            "NumberOfSections": fh.NumberOfSections,
            "TimeDateStamp": hex(fh.TimeDateStamp),
            "PointerToSymbolTable": fh.PointerToSymbolTable,
            "NumberOfSymbols": fh.NumberOfSymbols,
            "SizeOfOptionalHeader": hex(fh.SizeOfOptionalHeader),
            "Characteristics": hex(fh.Characteristics),
        },
        "optional_header": {
            "Magic": hex(oh.Magic),
            "MajorLinkerVersion": oh.MajorLinkerVersion,
            "MinorLinkerVersion": oh.MinorLinkerVersion,
            "AddressOfEntryPoint": hex(oh.AddressOfEntryPoint),
            "BaseOfCode": hex(oh.BaseOfCode),
            "ImageBase": hex(oh.ImageBase),
            "SectionAlignment": hex(oh.SectionAlignment),
            "FileAlignment": hex(oh.FileAlignment),
            "MajorOperatingSystemVersion": oh.MajorOperatingSystemVersion,
            "MinorOperatingSystemVersion": oh.MinorOperatingSystemVersion,
            "MajorImageVersion": oh.MajorImageVersion,
            "MinorImageVersion": oh.MinorImageVersion,
            "MajorSubsystemVersion": oh.MajorSubsystemVersion,
            "MinorSubsystemVersion": oh.MinorSubsystemVersion,
            "SizeOfImage": hex(oh.SizeOfImage),
            "SizeOfHeaders": hex(oh.SizeOfHeaders),
            "CheckSum": hex(oh.CheckSum),
            "Subsystem": oh.Subsystem,
            "DllCharacteristics": hex(oh.DllCharacteristics),
            "NumberOfRvaAndSizes": oh.NumberOfRvaAndSizes,
        },
        "sections": secs,
        "data_directories_nonzero": dirs,
        "imports": {"dlls": len(imp), "functions": sum(len(e.imports) for e in imp)},
        "exports": {"name": pe.get_string_at_rva(exp.struct.Name).decode("latin1") if exp else None,
                    "count": len(exp.symbols) if exp else 0,
                    "dll_name": pe.get_string_at_rva(exp.struct.Name).decode("latin1") if exp else None},
        "exception_functions": len(getattr(pe, "DIRECTORY_ENTRY_EXCEPTION", [])),
        "load_config": lc_info,
        "resources": res,
        "debug": dbg,
        "gfids": gfids,
        "reloc_blocks": len(rel),
        "reloc_entries": sum(len(b.entries) for b in rel),
        "tls": hasattr(pe, "DIRECTORY_ENTRY_TLS"),
    }


def main():
    orig, ours, out = sys.argv[1], sys.argv[2], sys.argv[3]
    a, b = snap(orig), snap(ours)
    keys = ["ImageBase", "SectionAlignment", "FileAlignment", "MajorOperatingSystemVersion",
            "MajorImageVersion", "MajorSubsystemVersion", "Subsystem", "Magic"]
    checks = {k: (a["optional_header"][k] == b["optional_header"][k]) for k in keys}
    checks["Machine"] = a["file_header"]["Machine"] == b["file_header"]["Machine"]
    checks["Characteristics"] = a["file_header"]["Characteristics"] == b["file_header"]["Characteristics"]
    checks["SizeOfHeaders"] = a["optional_header"]["SizeOfHeaders"] == b["optional_header"]["SizeOfHeaders"]
    checks["NumberOfRvaAndSizes"] = a["optional_header"]["NumberOfRvaAndSizes"] == b["optional_header"]["NumberOfRvaAndSizes"]
    result = {"checks": checks, "ntoskrnl_19045": a, "nt10krnl": b}
    open(out, "w").write(json.dumps(result, indent=2, ensure_ascii=False))
    print("wrote", out)
    for k, v in checks.items():
        print(f"  {'OK  ' if v else 'DIFF'} {k}")
    for f in ("MajorLinkerVersion", "MinorLinkerVersion", "DllCharacteristics", "AddressOfEntryPoint"):
        print(f"  info {f}: orig={a['optional_header'][f]} ours={b['optional_header'][f]}")
    print(f"  sections: orig={len(a['sections'])} ours={len(b['sections'])}")
    print(f"  exports: orig={a['exports']['count']} ours={b['exports']['count']} (name {a['exports']['name']} vs {b['exports']['name']})")
    print(f"  imports: orig={a['imports']['functions']} ours={b['imports']['functions']}")
    print(f"  load_config: orig={bool(a['load_config'])} ours={bool(b['load_config'])}")
    print(f"  resources: orig={len(a['resources'])} ours={len(b['resources'])}; debug: orig={len(a['debug'])} ours={len(b['debug'])}")
    print(f"  exception_functions: orig={a['exception_functions']} ours={b['exception_functions']}")
    print(f"  reloc: orig={a['reloc_entries']} ours={b['reloc_entries']} blocks={a['reloc_blocks']}/{b['reloc_blocks']}")


if __name__ == "__main__":
    main()