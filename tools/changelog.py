"""RocketStore: fetches the release notes of each catalog app's current release from GitHub
and stores them, cleaned up, in catalog/changelog.json (title ID -> text). Reads the public releases feeds."""
import html, json, os, re, urllib.parse, urllib.request
import xml.etree.ElementTree as ET
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CAT = os.path.join(ROOT, "catalog", "catalog.json")
OUT = os.path.join(ROOT, "catalog", "changelog.json")

def notes(repo, tag):
    """The release's text from the project's releases feed (no API limit, no login)."""
    try:
        with urllib.request.urlopen(f"https://github.com/{repo}/releases.atom", timeout=30) as r:
            feed = ET.fromstring(r.read())
    except Exception:
        return ""
    ns = {"a": "http://www.w3.org/2005/Atom"}
    for e in feed.findall("a:entry", ns):
        link = e.find("a:link", ns)
        if link is not None and link.get("href", "").rstrip("/").endswith("/tag/" + urllib.parse.quote(tag, safe="")):
            c = e.find("a:content", ns)
            return html.unescape(c.text or "") if c is not None else ""
    return ""

def clean(md):
    md = re.sub(r"<!--.*?-->", " ", md, flags=re.S)
    md = re.sub(r"```.*?```", " ", md, flags=re.S)
    md = re.sub(r"!\[[^\]]*\]\([^)]*\)", " ", md)                 # images
    md = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", md)              # links -> text
    md = re.sub(r"(?i)<(li|br|p|h\d|/p|/li|/h\d)[^>]*>", "\n", md)
    md = re.sub(r"<[^>]+>", " ", md)                              # html
    md = re.sub(r"https?://\S+", " ", md)
    items = []
    for line in md.splitlines():
        t = re.sub(r"^\s*(#+|[-*+]|\d+[.)])\s*", "", line)
        t = re.sub(r"[*_`]+", "", t).strip(" :-|\t")
        t = re.sub(r"\s+", " ", t)
        if len(t) < 3 or re.match(r"(?i)(full changelog|what's changed|changelog|downloads?|assets|sha-?256|checksums?)$", t):
            continue
        if not all(ord(c) < 0x250 or c in "·–—…’“”•★✓→" for c in t):  # the store's fonts cover Latin script
            continue
        items.append(t)
    text = "  •  ".join(items)
    return text[:1200].rsplit(" ", 1)[0] + " …" if len(text) > 1200 else text

def main():
    apps = json.load(open(CAT))["apps"]
    old = json.load(open(OUT)) if os.path.exists(OUT) else {}
    def one(a):
        key = a["title_id"]
        if old.get(key, {}).get("release") == a.get("release"):
            return key, old[key]
        return key, {"release": a.get("release"), "text": clean(notes(a["repo"], a.get("release") or ""))}
    with ThreadPoolExecutor(8) as ex:
        res = dict(ex.map(one, [a for a in apps if a.get("release")]))
    json.dump(res, open(OUT, "w"), indent=1, ensure_ascii=False)
    print(len(res), "apps,", sum(1 for v in res.values() if v["text"]), "with release notes")

if __name__ == "__main__":
    main()
