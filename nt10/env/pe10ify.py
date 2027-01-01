#!/usr/bin/env python3
"""pe10ify.py — 把 PE32+ x86-64 映像头对齐到 Windows 10 (NT 10.0) 基线。

输入: MinGW/GNU ld 生成的 PE32+ x86-64 Native 可执行文件（保留 COFF 符号表）。
输出: 与 Windows 10 22H2 19045 ntoskrnl.exe 对齐得更多的 PE10 映像。

不复制任何微软代码；只改 PE 头、文件布局并生成自研元数据：
  - e_lfanew 0x110, SizeOfHeaders 0x800；DOS stub/PE 头/节表重排
  - MajorOS/MajorImage/MajorSubsystem = 10.0, Subsystem = NATIVE (1)
  - ImageBase=0x140000000, SectionAlignment=0x1000, FileAlignment=0x200
  - Characteristics=0x22 (EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE)
  - DllCharacteristics=0x4160 (HIGH_ENTROPY_VA|DYNAMIC_BASE|NX_COMPAT|GUARD_CF)
  - 节区特性按 Win10 ntoskrnl 约定归一化（非分页代码/数据加 MEM_NOT_PAGED）
  - 从 COFF 函数符号生成排序的 GFIDS 表（5 字节条目，RVA+flags=0），放入独立 GFIDS 节
  - 在 .rdata 尾部生成 280 字节 IMAGE_LOAD_CONFIG_DIRECTORY64：
      SecurityCookie、GuardCFCheck/DispatchFunctionPointer、GuardCFFunctionTable/Count、
      GuardFlags=CF_FUNCTION_TABLE_PRESENT|stride5；不虚报 CF_INSTRUMENTED
  - 在 .rdata 尾部生成 IMAGE_DEBUG_DIRECTORY（类型 16 IMAGE_DEBUG_TYPE_REPRO，36 字节载荷）
    与确定性 SHA256 复现哈希，并设置 DataDirectory[6]
  - 重新计算 SizeOfImage / SizeOfCode / SizeOfInitializedData / SizeOfUninitializedData / CheckSum
"""
import argparse
import hashlib
import struct
import sys


def align_up(v, a):
    return (v + a - 1) // a * a


def u16(b, o):
    return struct.unpack_from("<H", b, o)[0]


def u32(b, o):
    return struct.unpack_from("<I", b, o)[0]


def u64(b, o):
    return struct.unpack_from("<Q", b, o)[0]


def put16(b, o, v):
    struct.pack_into("<H", b, o, v)


def put32(b, o, v):
    struct.pack_into("<I", b, o, v)


def put64(b, o, v):
    struct.pack_into("<Q", b, o, v)


def pe_checksum(data: bytes, checksum_off: int) -> int:
    """Windows PE 校验和：校验和字段置零后按 16 位字累加并进位折叠，最后加文件长度。"""
    b = bytearray(data)
    b[checksum_off:checksum_off + 4] = b"\0\0\0\0"
    total = 0
    n = len(b)
    i = 0
    while i + 1 < n:
        total += b[i] | (b[i + 1] << 8)
        total = (total & 0xFFFF) + (total >> 16)
        i += 2
    if i < n:
        total += b[i]
        total = (total & 0xFFFF) + (total >> 16)
    total = (total & 0xFFFF) + (total >> 16)
    return (total + n) & 0xFFFFFFFF


# 节特性按 Win10 19045 ntoskrnl 的约定：
#   .text/.rdata/.pdata/.data 等非分页节带 MEM_NOT_PAGED(0x08000000)；
#   GFIDS 为 CNT_INITIALIZED_DATA|MEM_DISCARDABLE|MEM_READ = 0x42000040
SECTION_FLAGS = {
    ".text": 0x68000020,   # CNT_CODE | MEM_EXECUTE | MEM_READ | MEM_NOT_PAGED
    ".rdata": 0x48000040,  # CNT_INITIALIZED_DATA | MEM_READ | MEM_NOT_PAGED
    ".pdata": 0x48000040,
    ".xdata": 0x48000040,
    ".edata": 0x40000040,  # 原版 .edata 为 0x40000040
    ".idata": 0x48000040,  # 原版 .idata 带 MEM_NOT_PAGED
    ".data": 0xC8000040,   # CNT_INITIALIZED_DATA | MEM_READ | MEM_WRITE | MEM_NOT_PAGED
    ".bss": 0xC8000080,    # CNT_UNINITIALIZED_DATA | MEM_READ | MEM_WRITE | MEM_NOT_PAGED
    ".reloc": 0x42000040,  # CNT_INITIALIZED_DATA | MEM_DISCARDABLE | MEM_READ
    ".rsrc": 0x42000040,   # 原版 .rsrc 同为 CNT_INITIALIZED_DATA|MEM_DISCARDABLE|MEM_READ
}

GUARD_CF_FUNCTION_TABLE_PRESENT = 0x00000400
GUARD_CF_FUNCTION_TABLE_STRIDE5 = 0x10000000  # 4 + 1 字节（RVA u32 + flags u8）
GUARD_FLAGS = GUARD_CF_FUNCTION_TABLE_PRESENT | GUARD_CF_FUNCTION_TABLE_STRIDE5
LOAD_CONFIG_SIZE = 280


def coff_symbols(old, fh, secs):
    """读取原始 COFF 符号表（pe10ify 之后会被清空）中的代码符号 RVA。"""
    sym_off = u32(old, fh + 8)
    nsym = u32(old, fh + 12)
    if not sym_off or not nsym or sym_off + nsym * 18 > len(old):
        return {}
    strtab_off = sym_off + nsym * 18
    strtab = old[strtab_off:] if strtab_off < len(old) else b""
    out = {}
    i = 0
    while i < nsym:
        o = sym_off + i * 18
        raw_name = old[o:o + 8]
        val = u32(old, o + 8)
        secno = struct.unpack_from("<h", old, o + 12)[0]
        sclass = old[o + 16]
        naux = old[o + 17]
        if raw_name[:4] == b"\0\0\0\0":
            so = struct.unpack_from("<I", raw_name, 4)[0]
            end = strtab.find(b"\0", so)
            name = strtab[so:end].decode("latin1") if end >= 0 else ""
        else:
            name = raw_name.rstrip(b"\0").decode("latin1")
        if 1 <= secno <= len(secs):
            sec = secs[secno - 1]
            if val and sclass in (2, 3) and not name.startswith("."):
                # COFF symbol Value 是节内偏移，需要加上节 RVA 才是映像 RVA。
                # 代码符号还会在 collect_gfids() 中按所在节是否可执行再过滤一次。
                out.setdefault(name, sec["va"] + val)
        i += 1 + naux
    return out


def collect_gfids(old, secs, syms):
    """有效间接调用目标：所有代码符号 RVA + .pdata RUNTIME_FUNCTION 起始 RVA。"""
    rvas = set()
    exec_ranges = [(s["va"], s["va"] + max(s["vs"], s["rs"])) for s in secs if s["ch"] & 0x20]
    for rva in syms.values():
        if any(a <= rva < b for a, b in exec_ranges):
            rvas.add(rva)
    # .pdata fallback/enrichment: 12-byte RUNTIME_FUNCTION {Begin,End,Unwind}
    for s in secs:
        if s["name"] == ".pdata" and s["rp"]:
            blob = old[s["rp"]:s["rp"] + s["rs"]]
            for o in range(0, len(blob) - 11, 12):
                begin, end, unwind = struct.unpack_from("<III", blob, o)
                if begin and end > begin and any(a <= begin < b for a, b in exec_ranges):
                    rvas.add(begin)
    return sorted(rvas)


def add_dir64_relocs(secs, rvas):
    """给映像中的绝对 VA 字段补 IMAGE_REL_BASED_DIR64 重定位（去重、按页排序）。
    LoadConfig 的 4 个 VA 字段以及 C 侧 g_nt10_image_base / g_nt10_gfids_table
    都必须在加载器搬到非首选基址时被修正；原版 ntoskrnl 的 LoadConfig 字段同样有
    DIR64 重定位。"""
    relsec = next((s for s in secs if s["name"] == ".reloc"), None)
    if relsec is None:
        sys.exit("no .reloc section")
    data = bytes(relsec["data"][:relsec["vs"]])
    blocks = []
    o = 0
    while o + 8 <= len(data):
        page, size = struct.unpack_from("<II", data, o)
        if size < 8 or o + size > len(data) or size % 4:
            break
        ents = [struct.unpack_from("<H", data, o + 8 + i * 2)[0]
                for i in range((size - 8) // 2)]
        blocks.append([page, ents])
        o += size
    added = 0
    for rva in rvas:
        page = rva & ~0xFFF
        ent = (10 << 12) | (rva & 0xFFF)  # IMAGE_REL_BASED_DIR64 = 10
        for b in blocks:
            if b[0] == page:
                if ent not in b[1]:
                    b[1].append(ent)
                    added += 1
                break
        else:
            blocks.append([page, [ent]])
            added += 1
    blocks.sort(key=lambda x: x[0])
    out = bytearray()
    for page, ents in blocks:
        real = sorted({e for e in ents if e != 0}, key=lambda e: (e & 0xFFF))
        pad = len(real) & 1  # 每块总大小必须 4 字节对齐：8 + 2*n
        out += struct.pack("<II", page, 8 + 2 * (len(real) + pad))
        for e in real:
            out += struct.pack("<H", e)
        if pad:
            out += struct.pack("<H", 0)
    raw = align_up(len(out), 0x200)
    relsec["vs"] = len(out)
    relsec["rs"] = max(relsec["rs"], raw)
    relsec["data"] = bytearray(out) + bytearray(relsec["rs"] - len(out))
    return added


def patch_symbol_u64(secs, syms, name, value):
    """把 COFF 数据符号（位于节内）初始 8 字节改写为 value；返回符号 RVA 或 None。"""
    if name not in syms:
        print(f"WARN: COFF symbol {name} not found")
        return None
    rva = syms[name]
    for sec in secs:
        if sec["data"] and sec["va"] <= rva and rva + 8 <= sec["va"] + len(sec["data"]):
            put64(sec["data"], rva - sec["va"], value)
            return rva
    print(f"WARN: COFF symbol {name} at RVA 0x{rva:x} is not in a file-backed section")
    return None


def build_load_config(va_of):
    lc = bytearray(LOAD_CONFIG_SIZE)
    put32(lc, 0, LOAD_CONFIG_SIZE)
    put64(lc, 88, va_of.get("__security_cookie", 0))
    put64(lc, 112, va_of.get("g_nt10_guard_check_fptr", 0))
    put64(lc, 120, va_of.get("g_nt10_guard_dispatch_fptr", 0))
    put64(lc, 128, va_of.get("__gfids_table", 0))
    put64(lc, 136, va_of.get("__gfids_count", 0))
    put32(lc, 144, GUARD_FLAGS)
    return lc


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("input")
    ap.add_argument("output")
    ap.add_argument("--e-lfanew", type=lambda x: int(x, 0), default=0x110)
    ap.add_argument("--size-of-headers", type=lambda x: int(x, 0), default=0x800)
    args = ap.parse_args()

    old = open(args.input, "rb").read()
    if old[:2] != b"MZ":
        sys.exit("not MZ")
    old_lfanew = u32(old, 0x3C)
    if old[old_lfanew:old_lfanew + 4] != b"PE\0\0":
        sys.exit("not PE")
    fh = old_lfanew + 4
    machine = u16(old, fh)
    nsec = u16(old, fh + 2)
    size_opt = u16(old, fh + 16)
    opt = fh + 20
    if machine != 0x8664 or u16(old, opt) != 0x20B:
        sys.exit("need PE32+ x86-64")

    sec_off = opt + size_opt
    secs = []
    for i in range(nsec):
        o = sec_off + i * 40
        name = old[o:o + 8].rstrip(b"\0").decode("latin1")
        vs, va, rs, rp, pr, pl, nr, nl, ch = struct.unpack_from("<IIIIIIHHI", old, o + 8)
        secs.append(dict(name=name, vs=vs, va=va, rs=rs, rp=rp, ch=ch, data=None, o=o))

    syms = coff_symbols(old, fh, secs)
    image_base = 0x140000000

    # 计算 raw 数据，准备在 .rdata 尾部追加 LoadConfig
    for s in secs:
        if s["rp"] and s["rs"]:
            d = bytearray(old[s["rp"]:s["rp"] + s["rs"]])
            if len(d) < s["rs"]:
                d += bytearray(s["rs"] - len(d))
            s["data"] = d
        else:
            s["data"] = bytearray()
    by_name = {s["name"]: s for s in secs}
    rdata = by_name.get(".rdata")
    if rdata is None:
        sys.exit("no .rdata section")

    # 修正导出目录的 DLL Name：GNU ld 用输出文件名 nt10krnl_raw.exe 填 Name，
    # 而最终映像名应为 nt10krnl.exe（原版 ntoskrnl.exe 的 Name RVA 指向 "ntoskrnl.exe"）。
    exp_rva = u32(old, opt + 112)
    if exp_rva:
        for sec in secs:
            if sec["data"] and sec["va"] <= exp_rva < sec["va"] + len(sec["data"]):
                base = sec["va"]
                name_rva = struct.unpack_from("<I", sec["data"], exp_rva - base + 12)[0]
                for ename_sec in secs:
                    if ename_sec["data"] and ename_sec["va"] <= name_rva < ename_sec["va"] + len(ename_sec["data"]):
                        noff = name_rva - ename_sec["va"]
                        old_end = ename_sec["data"].find(b"\0", noff)
                        old_len = old_end - noff if old_end >= 0 else 0
                        old_name = bytes(ename_sec["data"][noff:noff + old_len])
                        new_name = b"nt10krnl.exe"
                        if old_len >= len(new_name):
                            ename_sec["data"][noff:noff + len(new_name)] = new_name
                            tail = old_len - len(new_name)
                            if tail:
                                ename_sec["data"][noff + len(new_name):noff + old_len] = b"\0" * tail
                            print(f"  Export name: {old_name.decode('latin1')} -> {new_name.decode('latin1')}")
                        break
                break

    sym_rvas = dict(syms)
    if "__security_cookie" not in sym_rvas:
        print("WARN: COFF symbol __security_cookie not found; SecurityCookie=0")
    for k in ("g_nt10_guard_check_fptr", "g_nt10_guard_dispatch_fptr"):
        if k not in sym_rvas:
            print(f"WARN: COFF symbol {k} not found; load config field=0")

    # ---- GFIDS section ----
    gfids = collect_gfids(old, secs, syms)
    if len(gfids) < 8:
        sys.exit(f"too few GFIDS entries: {len(gfids)}")
    gfids_blob = bytearray()
    for rva in gfids:
        gfids_blob += struct.pack("<IB", rva, 0)
    gfids_va = align_up(max(s["va"] + max(s["vs"], s["rs"]) for s in secs), 0x1000)
    gfids_vs = len(gfids_blob)
    gfids_rs = align_up(gfids_vs, 0x200)
    gfids_data = bytearray(gfids_blob) + bytearray(gfids_rs - gfids_vs)

    # ---- LoadConfig 放进 .rdata 尾部的虚拟空洞（不与其他节重叠） ----
    lc_off_in_rdata = align_up(rdata["vs"], 8)
    lc_rva = rdata["va"] + lc_off_in_rdata
    next_va = min([s["va"] for s in secs if s["va"] > rdata["va"]] or [gfids_va])
    if lc_rva + LOAD_CONFIG_SIZE > next_va:
        sys.exit(f"LoadConfig does not fit before next section: lc=0x{lc_rva:x} next=0x{next_va:x}")
    # ---- Debug Directory (REPRO type 16) 也放进 .rdata 尾部 ----
    dbg_dir_off = align_up(lc_off_in_rdata + LOAD_CONFIG_SIZE, 8)
    dbg_payload_off = align_up(dbg_dir_off + 28, 8)
    DBG_PAYLOAD_SIZE = 36  # 4 字节长度(=32) + 32 字节 SHA256
    new_rdata_vs = dbg_payload_off + DBG_PAYLOAD_SIZE
    new_rdata_rs = align_up(max(rdata["rs"], new_rdata_vs), 0x200)
    if len(rdata["data"]) < new_rdata_rs:
        rdata["data"] += bytearray(new_rdata_rs - len(rdata["data"]))
    rdata["vs"] = new_rdata_vs
    rdata["rs"] = new_rdata_rs

    va_of = {
        "__gfids_table": image_base + gfids_va,
        "__gfids_count": len(gfids),
    }
    # LoadConfig.SecurityCookie 指向编译器 -fstack-protector-strong 实际读取的
    # __stack_chk_guard；若不存在则回退到 __security_cookie。
    cookie_sym = "__stack_chk_guard" if "__stack_chk_guard" in sym_rvas else "__security_cookie"
    for k in (cookie_sym, "g_nt10_guard_check_fptr", "g_nt10_guard_dispatch_fptr"):
        if k in sym_rvas:
            va_of["__security_cookie" if k == cookie_sym else k] = image_base + sym_rvas[k]
    lc = build_load_config(va_of)
    rdata["data"][lc_off_in_rdata:lc_off_in_rdata + LOAD_CONFIG_SIZE] = lc
    # C 侧 CFG 校验器读取的运行时基址 / GFIDS 表指针 / 条目数。
    # 前两者是绝对 VA（初值按 preferred base 写入，随后补 DIR64 重定位），
    # 条目数 192.. 为纯整数不加定位。
    reloc_rvas = [lc_rva + off for off in (88, 112, 120, 128)]  # LoadConfig 4 个 VA 字段
    ib_rva = patch_symbol_u64(secs, sym_rvas, "g_nt10_image_base", image_base)
    if ib_rva is not None:
        reloc_rvas.append(ib_rva)
    gt_rva = patch_symbol_u64(secs, sym_rvas, "g_nt10_gfids_table", image_base + gfids_va)
    if gt_rva is not None:
        reloc_rvas.append(gt_rva)
    patch_symbol_u64(secs, sym_rvas, "g_nt10_gfids_count", len(gfids))
    reloc_added = add_dir64_relocs(secs, reloc_rvas)
    reloc_sec = next(s for s in secs if s["name"] == ".reloc")
    reloc_dd_rva, reloc_dd_vs = reloc_sec["va"], reloc_sec["vs"]

    # 追加 GFIDS 节
    gfids_sec = dict(name="GFIDS", vs=gfids_vs, va=gfids_va, rs=gfids_rs, rp=0,
                     ch=0x42000040, data=gfids_data, o=None)
    secs.append(gfids_sec)

    # 统一重排 raw 偏移：头部之后紧跟各非空节，FileAlignment 0x200
    cursor = args.size_of_headers
    for s in secs:
        if s["rs"]:
            s["rp"] = align_up(cursor, 0x200)
            cursor = s["rp"] + s["rs"]
        else:
            s["rp"] = 0
        s["ch"] = SECTION_FLAGS.get(s["name"], s["ch"])

    # 计算 SizeOfImage / SizeOfCode / SizeOfInitializedData / SizeOfUninitializedData
    size_code = size_init = size_uninit = 0
    max_end = 0
    for s in secs:
        ch = s["ch"]
        if ch & 0x20:
            size_code += s["rs"]
        if ch & 0x40:
            size_init += s["rs"]
        if (ch & 0x80) and not (ch & 0x40):
            size_uninit += s["vs"]
        if s["vs"]:
            max_end = max(max_end, s["va"] + s["vs"])
    size_image = align_up(max_end, 0x1000)

    # 现在 rdata.rp 已确定，可以填 IMAGE_DEBUG_DIRECTORY（28 字节）与 REPRO 载荷占位。
    dbg_dir_rva = rdata["va"] + dbg_dir_off
    dbg_payload_rp = rdata["rp"] + dbg_payload_off
    dd = bytearray(28)
    # Characteristics=0, TimeDateStamp=0, Major/Minor=0, Type=16, SizeOfData=36
    struct.pack_into("<IIHHIIII", dd, 0, 0, 0, 0, 0, 16, DBG_PAYLOAD_SIZE,
                     rdata["va"] + dbg_payload_off, dbg_payload_rp)
    rdata["data"][dbg_dir_off:dbg_dir_off + 28] = dd
    # REPRO payload: [u32 32][32-byte hash placeholder=0]
    put32(rdata["data"], dbg_payload_off, 32)

    # ---- 组装新头部 ----
    hdr = bytearray(args.e_lfanew)
    stub = old[:old_lfanew]
    hdr[:len(stub)] = stub
    put32(hdr, 0x3C, args.e_lfanew)

    hdr += b"PE\0\0"
    new_fh_off = len(hdr)
    hdr += bytearray(old[fh:opt + size_opt])
    fh2 = new_fh_off
    opt2 = fh2 + 20
    put16(hdr, fh2 + 2, len(secs))       # NumberOfSections
    put16(hdr, fh2 + 18, 0x22)           # Characteristics: EXECUTABLE_IMAGE|LARGE_ADDRESS_AWARE
    put32(hdr, fh2 + 8, 0)               # PointerToSymbolTable = 0
    put32(hdr, fh2 + 12, 0)              # NumberOfSymbols = 0
    # Optional header (PE32+)
    hdr[opt2 + 2] = 14                   # MajorLinkerVersion
    hdr[opt2 + 3] = 20                   # MinorLinkerVersion
    put16(hdr, opt2 + 40, 10)            # MajorOperatingSystemVersion
    put16(hdr, opt2 + 42, 0)
    put16(hdr, opt2 + 44, 10)            # MajorImageVersion
    put16(hdr, opt2 + 46, 0)
    put16(hdr, opt2 + 48, 10)            # MajorSubsystemVersion
    put16(hdr, opt2 + 50, 0)
    put32(hdr, opt2 + 4, size_code)
    put32(hdr, opt2 + 8, size_init)
    put32(hdr, opt2 + 12, size_uninit)
    put32(hdr, opt2 + 56, size_image)    # SizeOfImage
    put32(hdr, opt2 + 60, args.size_of_headers)
    put32(hdr, opt2 + 64, 0)             # CheckSum (稍后算)
    put16(hdr, opt2 + 68, 1)             # Subsystem = NATIVE
    put16(hdr, opt2 + 70, 0x4160)        # HIGH_ENTROPY_VA|DYNAMIC_BASE|NX_COMPAT|GUARD_CF
    put64(hdr, opt2 + 24, image_base)
    put32(hdr, opt2 + 32, 0x1000)
    put32(hdr, opt2 + 36, 0x200)
    put32(hdr, opt2 + 108, 16)           # NumberOfRvaAndSizes
    # DataDirectory[10] = LoadConfig, DataDirectory[6] = Debug
    dd_off = opt2 + 112 + 10 * 8
    put32(hdr, dd_off, lc_rva)
    put32(hdr, dd_off + 4, LOAD_CONFIG_SIZE)
    dbg_dd_off = opt2 + 112 + 6 * 8
    put32(hdr, dbg_dd_off, dbg_dir_rva)
    put32(hdr, dbg_dd_off + 4, 28)
    # DataDirectory[5] = BaseReloc：由于补了 4 个 LoadConfig DIR64 reloc，更新大小
    rel_dd_off = opt2 + 112 + 5 * 8
    put32(hdr, rel_dd_off, reloc_dd_rva)
    put32(hdr, rel_dd_off + 4, reloc_dd_vs)

    # 节头
    for s in secs:
        o = len(hdr)
        hdr += bytearray(40)
        raw_name = s["name"].encode("latin1")[:8].ljust(8, b"\0")
        hdr[o:o + 8] = raw_name
        struct.pack_into("<IIIIIIHHI", hdr, o + 8,
                         s["vs"], s["va"], s["rs"], s["rp"], 0, 0, 0, 0, s["ch"])
    if len(hdr) > args.size_of_headers:
        sys.exit(f"headers exceed SizeOfHeaders: 0x{len(hdr):x} > 0x{args.size_of_headers:x}")
    hdr += bytes(args.size_of_headers - len(hdr))

    # 组装文件：头部 + 各节 raw 数据
    out = bytearray(hdr)
    for s in secs:
        if not s["rs"]:
            continue
        target = s["rp"]
        if len(out) < target:
            out += bytes(target - len(out))
        chunk = s["data"]
        if len(chunk) < s["rs"]:
            chunk = chunk + bytearray(s["rs"] - len(chunk))
        out[target:target + s["rs"]] = chunk[:s["rs"]]

    checksum_off = opt2 + 64
    # 此时 CheckSum 字段与 REPRO 哈希都为 0：计算确定性 SHA256 填入 REPRO 载荷，
    # 再计算覆盖最终文件的 PE CheckSum。
    repro_hash = hashlib.sha256(bytes(out)).digest()
    hash_off = dbg_payload_rp + 4
    out[hash_off:hash_off + 32] = repro_hash
    ck = pe_checksum(bytes(out), checksum_off)
    put32(out, checksum_off, ck)
    open(args.output, "wb").write(out)

    print(f"[pe10ify] {args.input} -> {args.output}")
    print(f"  e_lfanew: 0x{old_lfanew:x} -> 0x{args.e_lfanew:x}")
    print(f"  SizeOfHeaders: 0x{u32(old, opt + 60):x} -> 0x{args.size_of_headers:x}")
    print(f"  Subsystem: {u16(old, opt + 68)} -> 1 (NATIVE)")
    print(f"  Versions OS/Image/Subsystem: -> 10.0")
    print(f"  Characteristics: 0x{u16(old, fh + 18):x} -> 0x22")
    print(f"  DllCharacteristics: 0x{u16(old, opt + 70):x} -> 0x4160 (GUARD_CF)")
    print(f"  Sections: {nsec} -> {len(secs)} (GFIDS @ RVA 0x{gfids_va:x}, {len(gfids)} entries, {gfids_vs} bytes)")
    print(f"  LoadConfig: RVA 0x{lc_rva:x} size {LOAD_CONFIG_SIZE}, GuardFlags=0x{GUARD_FLAGS:x}, +{reloc_added} DIR64 relocs")
    print(f"  CFG runtime vars: image_base@0x{ib_rva or 0:x} gfids_table@0x{gt_rva or 0:x} count={len(gfids)}")
    print(f"  DebugDir: RVA 0x{dbg_dir_rva:x} type=REPRO(16) payload_rva=0x{rdata['va'] + dbg_payload_off:x} sha256={repro_hash.hex()[:16]}...")
    print(f"  SecurityCookie: 0x{va_of.get('__security_cookie', 0):x}, "
          f"GuardCheck=0x{va_of.get('g_nt10_guard_check_fptr', 0):x}, "
          f"GuardDispatch=0x{va_of.get('g_nt10_guard_dispatch_fptr', 0):x}")
    print(f"  SizeOfImage: 0x{u32(old, opt + 56):x} -> 0x{size_image:x}")
    print(f"  CheckSum: 0x{ck:x}")
    print(f"  SizeOfCode=0x{size_code:x} SizeOfInitializedData=0x{size_init:x} SizeOfUninitializedData=0x{size_uninit:x}")


if __name__ == "__main__":
    main()
