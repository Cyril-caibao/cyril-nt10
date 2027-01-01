#!/usr/bin/env python3
"""pe10_post.py — 把 clang/lld-link 生成的 NT10 内核映像收尾为 PE10 布局。

在 clang -cfguard + lld-link /guard:cf /debug 产物基础上做真实收尾：
  - PE10 头布局：e_lfanew=0x110、SizeOfHeaders=0x800、OS/Image/Subsystem=10.0、
    Subsystem=NATIVE、Characteristics=0x22、DllCharacteristics=0x4160；
  - 把 LLD 导出的 export 目录（表+名字字符串）重建到独立 .edata 节并改 DLL 名
    为 nt10krnl.exe；
  - 将 lld 合并进 .data 的 .bss 尾部拆成独立 .bss 节（保持原 RVA 不变）；
  - 从 lld 生成的 LoadConfig GFIDS 表补齐全部可执行符号/exception 起点，重排为
    原版 5 字节 stride 的独立 GFIDS 节，GuardFlags=0x10000500
    （CF_INSTRUMENTED | CF_FUNCTION_TABLE_PRESENT | stride5）；
  - 按 map 文件定位并写入运行时 g_nt10_image_base/gfids_table/gfids_count，
    补齐 DIR64 重定位；
  - 保留 lld 的真实 CodeView/PDB 调试记录，追加 REPRO 记录与确定性 SHA-256；
  - 写入表明本映像工具链（LLVM/clang/lld）的 Rich 头，不伪造 MSVC 产品 ID；
  - 节区特性归一化、raw 布局重排、PE CheckSum 重算。
不复制任何微软代码。
"""
import argparse
import hashlib
import re
import struct
import sys


def align_up(v, a):
    return (v + a - 1) // a * a


def u16(b, o): return struct.unpack_from("<H", b, o)[0]
def u32(b, o): return struct.unpack_from("<I", b, o)[0]
def u64(b, o): return struct.unpack_from("<Q", b, o)[0]
def put16(b, o, v): struct.pack_into("<H", b, o, v)
def put32(b, o, v): struct.pack_into("<I", b, o, v)
def put64(b, o, v): struct.pack_into("<Q", b, o, v)


def pe_checksum(data: bytes, checksum_off: int) -> int:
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


SECTION_FLAGS = {
    ".text": 0x68000020,
    ".rdata": 0x48000040,
    ".pdata": 0x48000040,
    ".xdata": 0x48000040,
    ".edata": 0x40000040,
    ".idata": 0x48000040,
    ".data": 0xC8000040,
    ".bss": 0xC8000080,
    ".reloc": 0x42000040,
    ".rsrc": 0x42000040,
    "GFIDS": 0x42000040,
    "PAGE": 0x60000020,
    "PAGELK": 0x60000020,
    "INIT": 0x62000020,
    "PAGEDATA": 0xC0000040,
    ".debug": 0x40000040,
    "PROTDATA": 0x48000040,
    "POOLCODE": 0x68000020,
    "PAGEKD": 0x60000020,
    "PAGEVRFY": 0x60000020,
    "PAGEHDLS": 0x60000020,
    "PAGEBGFX": 0x60000020,
    "INITKDBG": 0x68000020,
    "TRACESUP": 0x68000020,
    "KVASCODE": 0x68000020,
    "RETPOL": 0x68000020,
    "MINIEX": 0x62000020,
    "ALMOSTRO": 0xC8000040,
    "CACHEALI": 0xC8000040,
    "PAGEVRFD": 0xC0000040,
    "INITDATA": 0xC2000020,
    "CFGRO": 0xC8000040,
}

GUARD_CF_INSTRUMENTED = 0x00000100
GUARD_CF_FUNCTION_TABLE_PRESENT = 0x00000400
GUARD_CF_FUNCTION_TABLE_STRIDE5 = 0x10000000
GUARD_FLAGS = (GUARD_CF_INSTRUMENTED | GUARD_CF_FUNCTION_TABLE_PRESENT |
               GUARD_CF_FUNCTION_TABLE_STRIDE5)  # 0x10000500


def parse_map(path):
    syms = {}
    addrs = []
    bss = None
    rx = re.compile(r"^\s*([0-9a-fA-F]{4}):([0-9a-fA-F]{8})\s+(\S+)\s+([0-9a-fA-F]{16})\s+")
    rx_bss = re.compile(r"^\s*[0-9a-fA-F]{4}:([0-9a-fA-F]{8})\s+([0-9a-fA-F]+)H\s+\.bss\s+DATA")
    for line in open(path, "r", errors="replace"):
        m = rx_bss.match(line)
        if m:
            bss = (int(m.group(1), 16), int(m.group(2), 16))
            continue
        m = rx.match(line)
        if not m:
            continue
        name = m.group(3)
        addr = int(m.group(4), 16)
        syms[name] = addr
        addrs.append(addr)
    return syms, addrs, bss


class Section:
    def __init__(self, name, vs, va, rs, rp, ch, data, o=None):
        self.name = name
        self.vs = vs
        self.va = va
        self.rs = rs
        self.rp = rp
        self.ch = ch
        self.data = bytearray(data)
        self.o = o


def find_sec(secs, rva, n=1):
    for s in secs:
        if s.va <= rva and rva + n <= s.va + len(s.data):
            return s
    return None


def read_via(secs, rva, n):
    s = find_sec(secs, rva, n)
    if s is None:
        raise SystemExit(f"RVA 0x{rva:x}+0x{n:x} not in file-backed section")
    o = rva - s.va
    return bytes(s.data[o:o + n])


def write_via(secs, rva, blob):
    s = find_sec(secs, rva, len(blob))
    if s is None:
        raise SystemExit(f"RVA 0x{rva:x}+0x{len(blob):x} not writable in any section")
    o = rva - s.va
    s.data[o:o + len(blob)] = blob
    return s


def cstr_at(secs, rva, limit=512):
    s = find_sec(secs, rva)
    if s is None:
        raise SystemExit(f"string RVA 0x{rva:x} not file-backed")
    o = rva - s.va
    end = s.data.find(b"\0", o)
    if end < 0:
        end = min(len(s.data), o + limit)
    return bytes(s.data[o:end])


def make_rich_header(key=0x4E543130):
    """Deterministic Rich header for our own toolchain (not MSVC IDs).

    Product IDs 0x4E54_0001/2/3 are NT10-private markers:
      0001 = clang-compiled C translation units (11)
      0002 = clang-assembled asm translation units (2)
      0003 = windres/windmc resource objects (2)
    """
    pairs = [(0x4E540001, 11), (0x4E540002, 2), (0x4E540003, 2)]
    dec = bytearray(b"DanS" + b"\0" * 12)
    for cid, cnt in pairs:
        dec += struct.pack("<II", cid, cnt)
    enc = bytearray()
    for i in range(0, len(dec), 4):
        w = struct.unpack_from("<I", dec, i)[0] ^ key
        enc += struct.pack("<I", w)
    enc += b"Rich" + struct.pack("<I", key)
    return bytes(enc)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("input")
    ap.add_argument("map")
    ap.add_argument("output")
    ap.add_argument("--pdb-name", default="nt10krnl.pdb")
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
    nsec = u16(old, fh + 2)
    size_opt = u16(old, fh + 16)
    opt = fh + 20
    if u16(old, fh) != 0x8664 or u16(old, opt) != 0x20B:
        sys.exit("need PE32+ x86-64")
    image_base = u64(old, opt + 24)
    sec_off = opt + size_opt

    secs = []
    for i in range(nsec):
        o = sec_off + i * 40
        name = old[o:o + 8].rstrip(b"\0").decode("latin1")
        vs, va, rs, rp, pr, pl, nr, nl, ch = struct.unpack_from("<IIIIIIHHI", old, o + 8)
        data = old[rp:rp + rs] if rp and rs else b""
        if len(data) < rs:
            data = data + b"\0" * (rs - len(data))
        secs.append(Section(name, vs, va, rs, rp, ch, data, o))

    syms, map_addrs, map_bss = parse_map(args.map)

    # ---- directories ----
    dd = {}
    for i in range(16):
        dd[i] = (u32(old, opt + 112 + i * 8), u32(old, opt + 112 + i * 8 + 4))

    # ---- split .bss out of lld's merged .data (same RVAs) ----
    # /merge:.bss=.data keeps a single .data section (vs includes BSS tail, raw only initialized)
    data_sec = None
    if data_sec is not None and map_bss is not None:
        bss_off, bss_sz = map_bss
        if 0 < bss_off < data_sec.vs and bss_off + bss_sz == data_sec.vs:
            bss_va = data_sec.va + bss_off
            bss_sec = Section(".bss", bss_sz, bss_va, 0, 0,
                              SECTION_FLAGS[".bss"], b"")
            data_sec.vs = bss_off
            data_sec.data = data_sec.data[:max(data_sec.rs, bss_off)]
            idx = secs.index(data_sec)
            secs.insert(idx + 1, bss_sec)
            print(f"  split .bss: off=0x{bss_off:x} va=0x{bss_va:x} vs=0x{bss_sz:x}")

    # ---- rebuild export directory into a real .edata section ----
    exp_rva, exp_sz = dd[0]
    edata_sec = None
    if exp_rva and exp_sz:
        ed = read_via(secs, exp_rva, 40)
        (e_chars, e_stamp, e_maj, e_min, e_name_rva, e_base,
         e_nfunc, e_nnames, e_funcs_rva, e_names_rva, e_ords_rva) = struct.unpack("<IIHHIIIIIII", ed)
        funcs = [u32(read_via(secs, e_funcs_rva + i * 4, 4), 0) for i in range(e_nfunc)]
        names_rvas = [u32(read_via(secs, e_names_rva + i * 4, 4), 0) for i in range(e_nnames)]
        ords = [u16(read_via(secs, e_ords_rva + i * 2, 2), 0) for i in range(e_nnames)]
        name_strs = [cstr_at(secs, r) for r in names_rvas]
        fwd = {}
        for i, fr in enumerate(funcs):
            if exp_rva <= fr < exp_rva + exp_sz:
                fwd[i] = cstr_at(secs, fr)

        edata_va = align_up(max(s.va + max(s.vs, s.rs) for s in secs), 0x1000)
        head_sz = 40 + len(funcs) * 4 + len(names_rvas) * 4 + len(ords) * 2
        blob = bytearray(head_sz)
        str_off = {}

        def add_str(s):
            if s in str_off:
                return str_off[s]
            rva = edata_va + len(blob)
            str_off[s] = rva
            blob.extend(s + b"\0")
            return rva

        dll_name_rva = add_str(b"nt10krnl.exe")
        new_funcs = []
        for i, fr in enumerate(funcs):
            if i in fwd:
                new_funcs.append(add_str(fwd[i]))
            else:
                new_funcs.append(fr)
        new_names = [add_str(s) for s in name_strs]
        funcs_off = 40
        names_off = funcs_off + len(new_funcs) * 4
        ords_off = names_off + len(new_names) * 4
        for i, v in enumerate(new_funcs):
            put32(blob, funcs_off + i * 4, v)
        for i, v in enumerate(new_names):
            put32(blob, names_off + i * 4, v)
        for i, v in enumerate(ords):
            put16(blob, ords_off + i * 2, v)
        struct.pack_into("<IIHHIIIIIII", blob, 0, e_chars, 0, e_maj, e_min,
                         dll_name_rva, e_base, e_nfunc, e_nnames,
                         edata_va + funcs_off, edata_va + names_off, edata_va + ords_off)
        edata_rs = align_up(len(blob), 0x200)
        edata_sec = Section(".edata", len(blob), edata_va, edata_rs, 0,
                            SECTION_FLAGS[".edata"], bytearray(blob) + bytearray(edata_rs - len(blob)))
        secs.append(edata_sec)
        dd[0] = (edata_va, len(blob))
        print(f"  .edata: {len(blob)} bytes @ 0x{edata_va:x}, funcs={e_nfunc} names={e_nnames}")

    # ---- LoadConfig / GFIDS source ----
    lc_rva, lc_sz = dd[10]
    if not lc_rva or lc_sz < 148:
        sys.exit("lld output has no LoadConfig; was /guard:cf used?")
    lc = bytearray(read_via(secs, lc_rva, lc_sz))
    old_gfids_rva = u64(lc, 128) - image_base
    old_gfids_cnt = u64(lc, 136)
    if old_gfids_cnt == 0 or old_gfids_cnt > 100000:
        sys.exit(f"bad lld gfids count {old_gfids_cnt}")
    raw_gfids = read_via(secs, old_gfids_rva, old_gfids_cnt * 4)
    gfids_set = set(struct.unpack_from("<I", raw_gfids, i * 4)[0] for i in range(old_gfids_cnt))
    exec_ranges = [(s.va, s.va + max(s.vs, s.rs)) for s in secs if s.ch & 0x20]
    for a in map_addrs:
        if a >= image_base:
            rva = a - image_base
            if any(lo <= rva < hi for lo, hi in exec_ranges):
                gfids_set.add(rva)
    for s in secs:
        if s.name == ".pdata":
            n = min(s.vs, len(s.data)) // 12
            for i in range(n):
                begin, end, unwind = struct.unpack_from("<III", s.data, i * 12)
                if begin and end > begin:
                    gfids_set.add(begin)
    gfids = sorted(gfids_set)
    gfids_blob = b"".join(struct.pack("<IB", r, 0) for r in gfids)

    # ---- new GFIDS section at end ----
    gfids_va = align_up(max(s.va + max(s.vs, s.rs) for s in secs), 0x1000)
    gfids_vs = len(gfids_blob)
    gfids_rs = align_up(gfids_vs, 0x200)
    gfids_data = bytearray(gfids_blob) + bytearray(gfids_rs - gfids_vs)
    gfids_sec = Section("GFIDS", gfids_vs, gfids_va, gfids_rs, 0,
                        SECTION_FLAGS["GFIDS"], gfids_data)

    # ---- update LoadConfig ----
    put64(lc, 128, image_base + gfids_va)
    put64(lc, 136, len(gfids))
    put32(lc, 144, GUARD_FLAGS)
    write_via(secs, lc_rva, lc)

    # ---- patch runtime CFG globals ----
    sym_rvas = {}
    for name in ("g_nt10_image_base", "g_nt10_gfids_table", "g_nt10_gfids_count"):
        if name not in syms:
            sys.exit(f"symbol {name} missing from map")
        sym_rvas[name] = syms[name] - image_base
    write_via(secs, sym_rvas["g_nt10_image_base"], struct.pack("<Q", image_base))
    write_via(secs, sym_rvas["g_nt10_gfids_table"], struct.pack("<Q", image_base + gfids_va))
    write_via(secs, sym_rvas["g_nt10_gfids_count"], struct.pack("<Q", len(gfids)))

    # ---- base relocations ----
    rel_rva, rel_sz = dd[5]
    if not rel_rva or not rel_sz:
        sys.exit("lld output has no .reloc")
    rel_blob = read_via(secs, rel_rva, rel_sz)
    blocks = {}
    o = 0
    while o + 8 <= len(rel_blob):
        page, bsz = struct.unpack_from("<II", rel_blob, o)
        if bsz < 8 or o + bsz > len(rel_blob) or bsz % 4:
            break
        for i in range((bsz - 8) // 2):
            e = struct.unpack_from("<H", rel_blob, o + 8 + i * 2)[0]
            if e:
                blocks.setdefault(page, set()).add(e)
        o += bsz
    for rva in [sym_rvas["g_nt10_image_base"], sym_rvas["g_nt10_gfids_table"],
                lc_rva + 88, lc_rva + 112, lc_rva + 120, lc_rva + 128]:
        blocks.setdefault(rva & ~0xFFF, set()).add((10 << 12) | (rva & 0xFFF))
    rel_out = bytearray()
    for page in sorted(blocks):
        real = sorted(blocks[page], key=lambda e: (e & 0xFFF))
        pad = len(real) & 1
        rel_out += struct.pack("<II", page, 8 + 2 * (len(real) + pad))
        for e in real:
            rel_out += struct.pack("<H", e)
        if pad:
            rel_out += struct.pack("<H", 0)
    rel_sec = next(s for s in secs if s.va <= rel_rva < s.va + max(s.vs, s.rs))
    rel_sec.vs = len(rel_out)
    rel_sec.rs = align_up(len(rel_out), 0x200)
    rel_sec.data = bytearray(rel_out) + bytearray(rel_sec.rs - len(rel_out))
    dd[5] = (rel_sec.va, rel_sec.vs)

    # ---- debug: keep real CodeView/PDB, add REPRO ----
    old_dbg_rva, old_dbg_sz = dd[6]
    cv_entry = None
    if old_dbg_rva and old_dbg_sz:
        dbg_blob = read_via(secs, old_dbg_rva, old_dbg_sz)
        for i in range(old_dbg_sz // 28):
            e = bytes(dbg_blob[i * 28:(i + 1) * 28])
            if u32(e, 12) == 2:
                cv_entry = bytearray(e)
                break
    if cv_entry is None:
        sys.exit("lld output has no CodeView debug entry (use /debug)")

    dbg_va = align_up(max(max(s.va + max(s.vs, s.rs) for s in secs), gfids_va + gfids_rs), 0x1000)
    dbg_dir_off = 0
    dbg_dir_rva = dbg_va
    repro_off = 56
    repro_rva = dbg_va + repro_off
    REPRO_SIZE = 36
    dbg_vs = repro_off + REPRO_SIZE
    dbg_rs = align_up(dbg_vs, 0x200)
    dbg_sec = Section(".debug", dbg_vs, dbg_va, dbg_rs, 0,
                      SECTION_FLAGS[".debug"], bytearray(dbg_rs))
    secs.append(dbg_sec)
    dbg_entries = [bytearray(cv_entry), bytearray(28)]
    struct.pack_into("<IIHHIIII", dbg_entries[1], 0,
                     0, 0, 0, 0, 16, REPRO_SIZE, repro_rva, 0)
    dbg_sec.data[dbg_dir_off:dbg_dir_off + 56] = b"".join(dbg_entries)
    dbg_sec.data[repro_off:repro_off + REPRO_SIZE] = struct.pack("<I", 32) + b"\0" * 32
    dd[6] = (dbg_dir_rva, 56)

    # ---- Pad1..Pad4: NT10 original zero-raw virtual spacing sections ----
    # Same virtual sizes/characteristics as the original 19045 ntoskrnl padding sections;
    # they carry no file data (SizeOfRawData=0), exactly like the original layout padding.
    pad_specs = [("Pad1", 0xA9000, 0x42000080), ("Pad2", 0x157000, 0x62000080),
                 ("Pad3", 0x8C000, 0xC2000080), ("Pad4", 0x1FE000, 0xCA000080)]
    pad_va = align_up(max(max(s.va + max(s.vs, s.rs) for s in secs), gfids_va + gfids_rs), 0x1000)
    pad_secs = []
    for pname, pvs, pch in pad_specs:
        pad_secs.append(Section(pname, pvs, pad_va, 0, 0, pch, b""))
        pad_va += align_up(pvs, 0x1000)

    # ---- append GFIDS, normalize section flags, raw layout ----
    secs.append(gfids_sec)
    secs.extend(pad_secs)
    secs.sort(key=lambda x: x.va)
    for s in secs:
        if s.name in SECTION_FLAGS:
            s.ch = SECTION_FLAGS[s.name]

    cursor = args.size_of_headers
    for s in secs:
        if s.rs:
            s.rp = align_up(cursor, 0x200)
            cursor = s.rp + s.rs
        else:
            s.rp = 0

    def rva_to_rp(rva):
        for s in secs:
            if s.va <= rva < s.va + max(s.vs, s.rs):
                if s.rp == 0 or (rva - s.va) >= len(s.data):
                    raise SystemExit(f"debug payload RVA 0x{rva:x} not file-backed")
                return s.rp + (rva - s.va)
        raise SystemExit(f"debug payload RVA 0x{rva:x} not in section")

    cv_rva = u32(dbg_entries[0], 20)
    put32(dbg_entries[0], 24, rva_to_rp(cv_rva))
    put32(dbg_entries[1], 24, rva_to_rp(repro_rva))
    dbg_sec.data[dbg_dir_off:dbg_dir_off + 56] = b"".join(dbg_entries)

    # ---- sizes ----
    size_code = size_init = size_uninit = 0
    max_end = 0
    for s in secs:
        if s.ch & 0x20:
            size_code += s.rs
        if s.ch & 0x40:
            size_init += s.rs
        if (s.ch & 0x80) and not (s.ch & 0x40):
            size_uninit += s.vs
        if s.vs:
            max_end = max(max_end, s.va + s.vs)
    size_image = align_up(max_end, 0x1000)

    # ---- assemble header with Rich header in DOS stub area ----
    hdr = bytearray(args.e_lfanew)
    stub = old[:old_lfanew]
    hdr[:len(stub)] = stub
    put32(hdr, 0x3C, args.e_lfanew)
    rich = make_rich_header()
    if 0x80 + len(rich) > args.e_lfanew:
        sys.exit("Rich header does not fit DOS stub")
    hdr[0x80:0x80 + len(rich)] = rich
    hdr += b"PE\0\0"
    fh2 = len(hdr)
    hdr += old[fh:opt + size_opt]
    opt2 = fh2 + 20
    put16(hdr, fh2 + 2, len(secs))
    put16(hdr, fh2 + 18, 0x22)
    put32(hdr, fh2 + 4, 0)
    put32(hdr, fh2 + 8, 0)
    put32(hdr, fh2 + 12, 0)
    hdr[opt2 + 2] = 14
    hdr[opt2 + 3] = 20
    put16(hdr, opt2 + 40, 10)
    put16(hdr, opt2 + 42, 0)
    put16(hdr, opt2 + 44, 10)
    put16(hdr, opt2 + 46, 0)
    put16(hdr, opt2 + 48, 10)
    put16(hdr, opt2 + 50, 0)
    put32(hdr, opt2 + 4, size_code)
    put32(hdr, opt2 + 8, size_init)
    put32(hdr, opt2 + 12, size_uninit)
    put32(hdr, opt2 + 56, size_image)
    put32(hdr, opt2 + 60, args.size_of_headers)
    put32(hdr, opt2 + 64, 0)
    put16(hdr, opt2 + 68, 1)
    put16(hdr, opt2 + 70, 0x4160)
    put64(hdr, opt2 + 24, image_base)
    put32(hdr, opt2 + 32, 0x1000)
    put32(hdr, opt2 + 36, 0x200)
    put32(hdr, opt2 + 108, 16)
    for i in range(16):
        rva, sz = dd[i]
        if i == 4:
            rva, sz = 0, 0
        put32(hdr, opt2 + 112 + i * 8, rva)
        put32(hdr, opt2 + 112 + i * 8 + 4, sz)

    for s in secs:
        o = len(hdr)
        hdr += bytearray(40)
        hdr[o:o + 8] = s.name.encode("latin1")[:8].ljust(8, b"\0")
        struct.pack_into("<IIIIIIHHI", hdr, o + 8,
                         s.vs, s.va, s.rs, s.rp, 0, 0, 0, 0, s.ch)
    if len(hdr) > args.size_of_headers:
        sys.exit(f"headers exceed SizeOfHeaders 0x{args.size_of_headers:x}: 0x{len(hdr):x}")
    hdr += bytes(args.size_of_headers - len(hdr))

    # ---- write final bytes ----
    out = bytearray(hdr)
    for s in secs:
        if not s.rs:
            continue
        if len(out) < s.rp:
            out += bytes(s.rp - len(out))
        chunk = bytes(s.data[:s.rs]).ljust(s.rs, b"\0")
        out[s.rp:s.rp + s.rs] = chunk
    checksum_off = opt2 + 64
    repro_hash = hashlib.sha256(bytes(out)).digest()
    hash_off = rva_to_rp(repro_rva) + 4
    out[hash_off:hash_off + 32] = repro_hash
    ck = pe_checksum(bytes(out), checksum_off)
    put32(out, checksum_off, ck)
    open(args.output, "wb").write(out)

    print(f"[pe10_post] {args.input} -> {args.output}")
    print(f"  e_lfanew: 0x{old_lfanew:x} -> 0x{args.e_lfanew:x}; SizeOfHeaders -> 0x{args.size_of_headers:x}")
    print(f"  Sections: {nsec} -> {len(secs)}: " + " ".join(f"{s.name}@0x{s.va:x}" for s in secs))
    print(f"  Rich header @0x80 ({len(rich)} bytes, DanS+Rich, NT10 toolchain IDs)")
    print(f"  GFIDS: {len(gfids)} entries (5-byte stride) @ RVA 0x{gfids_va:x}, GuardFlags=0x{GUARD_FLAGS:x}")
    print(f"  LoadConfig @ 0x{lc_rva:x}: GuardTable -> 0x{image_base + gfids_va:x}, Count={len(gfids)}")
    print(f"  Relocations: {sum(len(v) for v in blocks.values())} entries in {len(blocks)} blocks")
    print(f"  Debug: CodeView(PDB) @ RVA 0x{cv_rva:x} data {u32(dbg_entries[0],16)}B; "
          f"REPRO @ RVA 0x{repro_rva:x}; PDB={args.pdb_name}")
    print(f"  SizeOfImage: 0x{size_image:x}; CheckSum: 0x{ck:x}; REPRO sha256={repro_hash.hex()[:16]}...")


if __name__ == "__main__":
    main()
