#!/usr/bin/env python3
"""Multi-threaded HTTP Range downloader that resumes from an existing prefix file.

Splits the remaining bytes of an existing partial file into chunks, downloads them in
parallel into .part files, then appends them to the prefix and verifies total size.
"""
import argparse
import concurrent.futures as cf
import hashlib
import os
import shutil
import sys
import threading
import time
import requests

UA = ("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
      "(KHTML, like Gecko) Chrome/126.0 Safari/537.36 Edg/126.0")
PRINT_LOCK = threading.Lock()


def log(msg):
    with PRINT_LOCK:
        print(f"[{time.strftime('%H:%M:%S')}] {msg}", flush=True)


def get_total(url, headers):
    r = requests.get(url, headers={**headers, "Range": "bytes=0-0"}, stream=True, timeout=60)
    try:
        cr = r.headers.get("Content-Range", "")
        if "/" in cr:
            return int(cr.rsplit("/", 1)[1])
        cl = int(r.headers.get("Content-Length", "0"))
        if cl:
            return cl
        raise RuntimeError(f"cannot determine size: status={r.status_code} headers={dict(r.headers)}")
    finally:
        r.close()


def download_chunk(url, headers, start, end, dest):
    expected = end - start + 1
    if os.path.exists(dest) and os.path.getsize(dest) == expected:
        return expected
    tmp = dest + ".tmp"
    last_err = None
    for attempt in range(8):
        try:
            h = {**headers, "Range": f"bytes={start}-{end}"}
            with requests.get(url, headers=h, stream=True, timeout=90) as r:
                if r.status_code not in (200, 206):
                    raise RuntimeError(f"HTTP {r.status_code}")
                if r.status_code == 200 and (start != 0 or expected != r.headers.get("Content-Length") and False):
                    pass  # full body returned; only acceptable when start == 0 (not occurs here)
                done = 0
                with open(tmp, "wb") as f:
                    for chunk in r.iter_content(1 << 20):
                        if chunk:
                            f.write(chunk)
                            done += len(chunk)
                if done != expected:
                    raise RuntimeError(f"short read {done}/{expected}")
                os.replace(tmp, dest)
                return expected
        except Exception as e:  # noqa: BLE001
            last_err = e
            time.sleep(1 + attempt)
    raise RuntimeError(f"chunk {start}-{end} failed: {last_err}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("url")
    ap.add_argument("out")
    ap.add_argument("--threads", type=int, default=48)
    ap.add_argument("--chunk-mb", type=int, default=32)
    ap.add_argument("--referer", default="https://www.microsoft.com/software-download/windows10ISO")
    args = ap.parse_args()

    headers = {"User-Agent": UA, "Referer": args.referer, "Accept": "*/*"}
    total = get_total(args.url, headers)
    prefix = os.path.getsize(args.out) if os.path.exists(args.out) else 0
    if prefix > total:
        raise SystemExit(f"prefix {prefix} > total {total}; refusing")
    log(f"total={total} prefix={prefix} remaining={total - prefix} ({(total - prefix)/2**30:.2f} GiB)")

    parts_dir = args.out + ".parts"
    os.makedirs(parts_dir, exist_ok=True)
    chunk = args.chunk_mb * 1024 * 1024
    jobs = []
    pos = prefix
    idx = 0
    while pos < total:
        end = min(pos + chunk - 1, total - 1)
        dest = os.path.join(parts_dir, f"{idx:05d}_{pos}_{end}.part")
        jobs.append((pos, end, dest, idx))
        pos = end + 1
        idx += 1
    log(f"chunks={len(jobs)} chunk_size={args.chunk_mb}MiB threads={args.threads}")

    done_bytes = 0
    t0 = time.time()
    with cf.ThreadPoolExecutor(max_workers=args.threads) as ex:
        futs = {ex.submit(download_chunk, args.url, headers, s, e, d): (s, e, d, i) for s, e, d, i in jobs}
        for fut in cf.as_completed(futs):
            s, e, d, i = futs[fut]
            n = fut.result()
            done_bytes += n
            el = time.time() - t0
            log(f"chunk {i + 1}/{len(jobs)} done avg={done_bytes / max(el, 1) / 2**20:.1f} MiB/s")
    log("all chunks done, appending to output")
    with open(args.out, "ab") as out:
        for s, e, d, i in jobs:
            with open(d, "rb") as f:
                shutil.copyfileobj(f, out, 8 << 20)
        out.flush()
        os.fsync(out.fileno())
    shutil.rmtree(parts_dir, ignore_errors=True)
    size = os.path.getsize(args.out)
    if size != total:
        raise SystemExit(f"final size mismatch: {size} != {total}")
    log(f"size OK {size}; sha256 computing...")
    h = hashlib.sha256()
    with open(args.out, "rb") as f:
        for b in iter(lambda: f.read(8 << 20), b""):
            h.update(b)
    digest = h.hexdigest()
    with open(args.out + ".sha256", "w") as f:
        f.write(f"{digest}  {os.path.basename(args.out)}\n")
    log(f"DONE sha256={digest}")


if __name__ == "__main__":
    main()