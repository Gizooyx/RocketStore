#!/usr/bin/env python3
"""Extracts each catalog app's icon (icon0.png inside its PKG) into catalog/icons/<TITLE_ID>.png.

Only the icon bytes are fetched (HTTP range requests), not the whole package.
Icons are scaled to 256x256 with ImageMagick to keep the catalog repo small.
An icon is fetched again only when the app's release changes (catalog/icons/index.json).
"""
import json, os, shutil, struct, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import discover as d
MAGICK = shutil.which("magick") or "convert"  # ImageMagick 7, or 6 on Ubuntu runners

ICONS = os.path.join(d.CAT, "icons"); INDEX = os.path.join(ICONS, "index.json")

def icon_bytes(url):
    head, _ = d.rng(url, 0, 0x1000)
    if head[:4] != b"\x7fCNT":
        return None
    count, = struct.unpack(">I", head[0x10:0x14]); toff, = struct.unpack(">I", head[0x18:0x1C])
    if not 0 < count < 4096:
        return None
    table, _ = d.rng(url, toff, count * 32)
    for i in range(count):
        eid, _, _, _, off, ln = struct.unpack(">IIIIII", table[i*32:i*32+24])
        if eid == 0x1200 and 0 < ln < 8 << 20:  # icon0.png
            data, _ = d.rng(url, off, ln)
            return data if data[:8] == b"\x89PNG\r\n\x1a\n" else None
    return None

def main():
    os.makedirs(ICONS, exist_ok=True)
    idx = json.load(open(INDEX)) if os.path.exists(INDEX) else {}
    apps = json.load(open(d.OUT))["apps"]
    got = miss = 0
    for n, a in enumerate(apps, 1):
        tid, key = a["title_id"], a["repo"] + "@" + a["release"]
        out = os.path.join(ICONS, tid + ".png")
        if idx.get(tid) == key and os.path.exists(out):
            got += 1; continue
        try:
            data = icon_bytes(a["pkg"]["url"])
        except Exception as e:
            print(f"   {tid} {a['repo']}: {e}", file=sys.stderr); data = None
        if not data:
            miss += 1; idx[tid] = None; continue
        with tempfile.NamedTemporaryFile(suffix=".png") as t:
            t.write(data); t.flush()
            r = subprocess.run([MAGICK, "png:" + t.name, "-resize", "256x256", "-strip", out],
                               capture_output=True)
        if r.returncode:
            miss += 1; idx[tid] = None; continue
        idx[tid] = key; got += 1
        json.dump(idx, open(INDEX, "w"), indent=0)
        time.sleep(d.DELAY / 2)
        if n % 25 == 0:
            print(f"   [{n}/{len(apps)}] {got} icons")
    json.dump(idx, open(INDEX, "w"), indent=0)
    print(f"→ {got} icons, {miss} apps without icon")

if __name__ == "__main__":
    main()
