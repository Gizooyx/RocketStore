"""RocketStore: builds catalog/dist, the files RocketStore reads from GitHub (or from the dev server).

  catalog.txt              one app per line, tab separated (see FIELDS)
  icons.pack, icons.ver    every 176 px icon in one file, and its version
  icon/<TITLEID>.png       single 256 px icons, for the detail window
  changelog/<TITLEID>.txt  release notes of the catalog version
"""
import hashlib, json, os, re, shutil, struct, subprocess
MAGICK = shutil.which("magick") or "convert"  # ImageMagick 7, or 6 on Ubuntu runners

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CATDIR = os.path.join(ROOT, "catalog")
DIST = os.path.join(CATDIR, "dist")
ICONS = os.path.join(CATDIR, "icons")
FIELDS = ["title_id", "name", "repo", "stars", "status", "hidden", "release", "app_ver", "size",
          "category", "description", "url", "published", "firmware", "languages", "sha256"]

def load_json(name, default):
    p = os.path.join(CATDIR, name)
    return json.load(open(p)) if os.path.exists(p) else default

def clean(s):
    return re.sub(r"[\t\r\n]+", " ", str(s if s is not None else "")).strip()

def latin(s):
    """The store fonts cover Latin script only; other text is left out."""
    s = clean(s)
    return s if all(ord(c) < 0x250 or c in "·–—…’“”•★✓" for c in s) else ""

def firmware(meta, url):
    """Minimum firmware the package itself declares (param.sfo SYSTEM_VER); empty when it declares none."""
    fw = (meta.get(url) or {}).get("fw") or ""
    return "" if fw.replace("0", "").replace(".", "") == "" else fw

def describe(a, hand, about):
    if hand.get(a["title_id"]):
        return hand[a["title_id"]][:400]
    d, r = latin(a.get("description") or ""), latin(about.get(a["repo"]) or "")
    best = r if len(r) > len(d) + 10 else d
    return best[:400] or f"Homebrew app by {a['repo'].split('/')[0]}."

def self_txt(apps):
    """The store's own program for its self-update: version, URL, SHA-256, size (empty if the release has none)."""
    a = next((x for x in apps if x["title_id"] == "RCKT00001"), None)
    if not a or not a.get("pkg"):
        return ""
    url = a["pkg"]["url"].rsplit("/", 1)[0] + "/rocketstore.bin"
    info = load_json("selfbin.json", {})
    sha = load_json("digests.json", {}).get(url)
    if not sha or info.get("url") != url:
        return ""
    return f"{a.get('release', '').lstrip('v')}\t{url}\t{sha}\t{info['size']}\n"

def catalog_txt(apps):
    hand, about = load_json("descriptions.json", {}), load_json("about.json", {})
    cats, meta, sums = load_json("categories.json", {}), load_json("pkgmeta.json", {}), load_json("digests.json", {})
    rows = []
    for a in sorted(apps, key=lambda a: a["title_id"]):
        p = a.get("pkg") or {}
        url = p.get("url") or ""
        rows.append("\t".join(clean(x) for x in [
            a["title_id"], latin(a["name"]) or a["repo"].split("/")[1], a["repo"], a.get("stars") or 0,
            a.get("status", "unverified"), 1 if a.get("hidden") else 0, a.get("release"), p.get("app_ver") or "",
            p.get("size") or 0, cats.get(a["title_id"]) or "Tools", describe(a, hand, about), url,
            (a.get("published") or "")[:10], firmware(meta, url), " ".join((meta.get(url) or {}).get("langs") or []),
            sums.get(url) or ""]))
    return "\n".join(rows) + "\n"

def icon(tid, px, out):
    src = os.path.join(ICONS, tid + ".png")
    if not os.path.exists(src):
        return None
    if not os.path.exists(out) or os.path.getmtime(out) < os.path.getmtime(src):
        os.makedirs(os.path.dirname(out), exist_ok=True)
        subprocess.run([MAGICK, src, "-resize", f"{px}x{px}!", "-strip", "-depth", "8", out], check=True)
    return out

def pack(items):
    """b"OSIP", count, then (title id[12], offset, length) per icon, then the PNGs."""
    index, blobs, off = b"", b"", 8 + 20 * len(items)
    for tid, data in items:
        index += struct.pack("<12sII", tid.encode(), off, len(data))
        blobs += data; off += len(data)
    return b"OSIP" + struct.pack("<I", len(items)) + index + blobs

def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    old = open(path, "rb").read() if os.path.exists(path) else None
    new = data if isinstance(data, bytes) else data.encode()
    if old != new:
        with open(path, "wb") as f:
            f.write(new)

def build():
    apps = load_json("catalog.json", {"apps": []})["apps"]
    ids = {a["title_id"] for a in apps}
    write(os.path.join(DIST, "catalog.txt"), catalog_txt(apps))
    write(os.path.join(DIST, "self.txt"), self_txt(apps))
    items = []
    for tid in sorted(ids):
        small = icon(tid, 176, os.path.join(ROOT, "downloads", "icons", f"{tid}_176.png"))
        if small:
            items.append((tid, open(small, "rb").read()))
            icon(tid, 256, os.path.join(DIST, "icon", tid + ".png"))
    data = pack(items)
    write(os.path.join(DIST, "icons.pack"), data)
    write(os.path.join(DIST, "icons.ver"), hashlib.sha1(data).hexdigest()[:16])
    notes = load_json("changelog.json", {})
    for tid in sorted(ids):
        text = clean((notes.get(tid) or {}).get("text") or "")
        path = os.path.join(DIST, "changelog", tid + ".txt")
        if text:
            write(path, text)
        elif os.path.exists(path):
            os.remove(path)
    for sub in ("icon", "changelog"):
        for name in os.listdir(os.path.join(DIST, sub)):
            p = os.path.join(DIST, sub, name)
            if os.path.isdir(p) or name.split(".")[0] not in ids:
                shutil.rmtree(p) if os.path.isdir(p) else os.remove(p)
    print(f"dist: {len(apps)} apps, {len(items)} icons ({len(data) // 1024} KB pack), "
          f"{sum(1 for t in ids if (notes.get(t) or {}).get('text'))} release notes")

if __name__ == "__main__":
    build()
