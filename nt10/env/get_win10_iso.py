#!/usr/bin/env python3
"""Fetch the official Microsoft Windows 10 22H2 ISO download link (Fido API flow, Python port)."""
import json
import re
import sys
import time
import uuid
import requests

ORG_ID = "y6jn8c31"
INSTANCE_ID = "560dc9f3-1aa5-4a2f-b63c-9e18f8d0e175"
PROFILE_ID = "606624d44113"
EDITION_ID = 2618          # Windows 10 Home/Pro/Edu 22H2 v1
LOCALE = "en-US"
UA = ("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
      "(KHTML, like Gecko) Chrome/126.0 Safari/537.36 Edg/126.0")


def main():
    s = requests.Session()
    s.headers.update({"User-Agent": UA, "Accept-Language": "en-US,en;q=0.9"})
    sid = str(uuid.uuid4())

    r = s.get("https://vlscppe.microsoft.com/tags",
              params={"org_id": ORG_ID, "session_id": sid}, timeout=30)
    print("tags:", r.status_code, len(r.content), file=sys.stderr)

    r = s.get("https://ov-df.microsoft.com/mdt.js",
              params={"instanceId": INSTANCE_ID, "PageId": "si", "session_id": sid},
              timeout=30)
    txt = r.text
    print("mdt.js:", r.status_code, txt[:200].replace("\n", " "), file=sys.stderr)
    mw = re.search(r"[?&]w=([A-F0-9a-f]+)", txt)
    mr = re.search(r'rticks\s*=\s*"\+?(\d+)', txt)
    if not (mw and mr):
        print(txt[:2000], file=sys.stderr)
        raise SystemExit("cannot parse w/rticks from mdt.js")
    w, rticks = mw.group(1), mr.group(1)

    r = s.get("https://ov-df.microsoft.com/",
              params={"session_id": sid, "CustomerId": INSTANCE_ID, "PageId": "si",
                      "w": w, "mdt": str(int(time.time() * 1000)), "rticks": rticks},
              timeout=30, allow_redirects=False)
    print("ov-df:", r.status_code, file=sys.stderr)

    r = s.get("https://www.microsoft.com/software-download-connector/api/getskuinformationbyproductedition",
              params={"profile": PROFILE_ID, "productEditionId": EDITION_ID, "SKU": "undefined",
                      "friendlyFileName": "undefined", "Locale": LOCALE, "sessionID": sid},
              headers={"Referer": "https://www.microsoft.com/software-download/windows10ISO"},
              timeout=30)
    print("getsku:", r.status_code, file=sys.stderr)
    data = r.json()
    if data.get("Errors"):
        print(json.dumps(data, ensure_ascii=False)[:2000], file=sys.stderr)
        raise SystemExit("getsku error")
    skus = data.get("Skus", [])
    for sku in skus:
        print("SKU:", sku.get("Language"), sku.get("LocalizedLanguage"), sku.get("Id"), file=sys.stderr)
    target = None
    for sku in skus:
        if sku.get("Language") in ("en-US", "English (US)"):
            target = sku
            break
    if target is None:
        target = next(s for s in skus if "English (United States)" in s.get("LocalizedLanguage", ""))
    sku_id = target["Id"]

    r = s.get("https://www.microsoft.com/software-download-connector/api/GetProductDownloadLinksBySku",
              params={"profile": PROFILE_ID, "productEditionId": "undefined", "SKU": sku_id,
                      "friendlyFileName": "undefined", "Locale": LOCALE, "sessionID": sid},
              headers={"Referer": "https://www.microsoft.com/software-download/windows10ISO"},
              timeout=30)
    print("getlinks:", r.status_code, file=sys.stderr)
    data = r.json()
    if data.get("Errors"):
        print(json.dumps(data, ensure_ascii=False)[:2000], file=sys.stderr)
        raise SystemExit("getlinks error")
    opts = data.get("ProductDownloadOptions", [])
    for o in opts:
        print("OPT:", o.get("DownloadType"), o.get("Uri"), file=sys.stderr)
    pick = None
    for o in opts:
        if o.get("DownloadType") == 1:
            pick = o
            break
    if pick is None and opts:
        pick = opts[0]
    if pick is None:
        raise SystemExit("no download options")
    print(pick["Uri"])


if __name__ == "__main__":
    main()