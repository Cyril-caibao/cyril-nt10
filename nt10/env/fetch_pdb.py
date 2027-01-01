#!/usr/bin/env python3
"""Resolve PE CodeView (RSDS) debug info and download matching PDB from Microsoft's public symbol server."""
import argparse
import os
import sys
import time
import uuid
import requests
import pefile

SYMSRV = "https://msdl.microsoft.com/download/symbols/"


def debug_entries(path):
    pe = pefile.PE(path, fast_load=True)
    pe.parse_data_directories(
        directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_DEBUG"]])
    out = []
    for entry in getattr(pe, "DIRECTORY_ENTRY_DEBUG", []):
        d = entry.struct
        if d.Type != 2:  # IMAGE_DEBUG_TYPE_CODEVIEW
            continue
        try:
            data = pe.get_data(d.AddressOfRawData, d.SizeOfData)
        except Exception:
            continue
        if not data or data[:4] != b"RSDS":
            continue
        guid = data[4:20]
        age = int.from_bytes(data[20:24], "little")
        name = data[24:].split(b"\0")[0].decode("ascii", "replace")
        out.append((name, uuid.UUID(bytes_le=guid).hex.upper(), age))
    return out


def fetch_pdb(name, guid, age, outdir, timeout=120):
    os.makedirs(outdir, exist_ok=True)
    url = f"{SYMSRV}{name}/{guid}{age:X}/{name}"
    dest = os.path.join(outdir, name)
    if os.path.exists(dest) and os.path.getsize(dest) > 0:
        return dest, url, "cached"
    for attempt in range(3):
        try:
            with requests.get(url, stream=True, timeout=timeout,
                              headers={"User-Agent": "WinDbg/10.0"}) as r:
                if r.status_code != 200:
                    return None, url, f"HTTP {r.status_code}"
                tmp = dest + ".part"
                with open(tmp, "wb") as f:
                    for chunk in r.iter_content(1 << 20):
                        if chunk:
                            f.write(chunk)
                os.replace(tmp, dest)
                return dest, url, "downloaded"
        except Exception as e:  # noqa: BLE001
            if attempt == 2:
                return None, url, f"error {e}"
            time.sleep(2)
    return None, url, "failed"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("paths", nargs="+")
    ap.add_argument("--out", default="extract/symbols")
    ap.add_argument("--info", action="store_true")
    args = ap.parse_args()
    for p in args.paths:
        try:
            entries = debug_entries(p)
        except Exception as e:  # noqa: BLE001
            print(f"[ERR] {p}: {e}")
            continue
        if not entries:
            print(f"[NONE] {p}")
            continue
        for name, guid, age in entries:
            print(f"[INFO] {p} -> {name} {guid} age={age}")
            if args.info:
                continue
            dest, url, status = fetch_pdb(name, guid, age, args.out)
            if dest:
                print(f"  [{status}] {dest} ({os.path.getsize(dest)} bytes) {url}")
            else:
                print(f"  [FAIL:{status}] {url}")


if __name__ == "__main__":
    main()