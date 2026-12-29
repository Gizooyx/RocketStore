"""RocketStore: adds the SHA-256 that GitHub shows for each release asset to catalog/digests.json.

The digest is read from the release page (expanded_assets), keyed by the package URL, so a
package is only looked up again when its URL changes. RocketStore checks every downloaded
package against it before installing.
"""
import json, os, re, sys, time, urllib.parse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import discover as d

OUT = os.path.join(d.ROOT, "catalog", "digests.json")

def release_digests(repo, tag):
    _, body = d.http(f"https://github.com/{repo}/releases/expanded_assets/{urllib.parse.quote(tag)}")
    html = body.decode(errors="replace")
    links = [(m.start(), "https://github.com" + m.group(1)) for m in
             re.finditer(r'href="(/' + re.escape(repo) + r'/releases/download/[^"]+)"', html)]
    found = {}
    for i, (pos, url) in enumerate(links):
        end = links[i + 1][0] if i + 1 < len(links) else len(html)
        m = re.search(r"sha256:([0-9a-f]{64})", html[pos:end])
        if m:
            found[url] = m.group(1)
    return found

def main():
    apps = json.load(open(os.path.join(d.ROOT, "catalog", "catalog.json")))["apps"]
    known = json.load(open(OUT)) if os.path.exists(OUT) else {}
    todo = {}
    for a in apps:
        url = (a.get("pkg") or {}).get("url")
        if url and url not in known:
            todo.setdefault((a["repo"], a["release"]), []).append(url)
    print(f"{len(todo)} releases to look up, {len(known)} digests known")
    for n, ((repo, tag), urls) in enumerate(sorted(todo.items()), 1):
        try:
            got = release_digests(repo, tag)
        except Exception as e:
            print(f"  [{n}/{len(todo)}] {repo}: {e}"); continue
        for u in urls:
            known[u] = got.get(u, "")
        if n % 20 == 0 or n == len(todo):
            print(f"  [{n}/{len(todo)}] {sum(1 for v in known.values() if v)} with digest")
            json.dump(known, open(OUT, "w"), indent=0, sort_keys=True)
        time.sleep(d.DELAY)
    json.dump(known, open(OUT, "w"), indent=0, sort_keys=True)

if __name__ == "__main__":
    main()
