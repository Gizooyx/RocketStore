#!/usr/bin/env python3
"""Looks up apps by name on GitHub and adds projects whose package has the expected title ID.

Input: JSON list of [title_id, name, ...] (e.g. apps of another store).
A project is only taken if a .pkg in its latest release carries exactly that title ID.
Found projects go to catalog/apps.json, their releases to the cache. Then run rebuild.py.
"""
import json, os, re, sys, time, urllib.error, urllib.parse
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import discover as d

def gh_search(q):
    url = "https://api.github.com/search/repositories?" + urllib.parse.urlencode({"q": q, "per_page": 8})
    _, body = d.http(url, {"Accept": "application/vnd.github+json"})
    return json.loads(body).get("items", [])

def main(src):
    wanted = json.load(open(src))
    cache = json.load(open(d.CACHE)); repos = json.load(open(d.REPOS))
    manual = json.load(open(d.MANUAL)); known = {a["repo"].lower() for a in manual}
    hits = 0
    for n, (tid, name, *_) in enumerate(wanted, 1):
        clean = re.sub(r"[^\w\s+-]", " ", name).strip()
        try:
            items = gh_search(f"{clean} ps4") or gh_search(clean)
        except urllib.error.HTTPError as e:
            print(f"   {name}: {e}", file=sys.stderr); continue
        time.sleep(7)
        for it in items[:5]:
            r = it["full_name"]
            if r in cache and not any(d.title_id(p.get("content_id")) == tid for p in cache[r]["pkgs"]):
                continue
            try:
                rel, assets = d.latest_release(r)
            except Exception:
                continue
            if not rel or not assets:
                continue
            pkgs = cache[r]["pkgs"] if r in cache and cache[r].get("tag") == rel["tag"] else []
            if not pkgs:
                for u in assets[:6]:
                    try:
                        p = d.pkg_info(u)
                    except Exception:
                        p = None
                    if p:
                        pkgs.append(p)
                cache[r] = {"tag": rel["tag"], "published": rel["published"], "pkgs": pkgs}
            if any(d.title_id(p.get("content_id")) == tid for p in pkgs):
                repos[r] = {"repo": r, "stars": it["stargazers_count"],
                            "description": (it.get("description") or "").strip(),
                            "license": (it.get("license") or {}).get("spdx_id"), "fork": it.get("fork", False),
                            "pushed": (it.get("pushed_at") or "")[:10], "topics": it.get("topics", [])}
                if r.lower() not in known:
                    manual.append({"title_id": tid, "name": name, "repo": r}); known.add(r.lower())
                hits += 1
                print(f"   [{n}/{len(wanted)}] {name} -> {r}")
                break
        json.dump(cache, open(d.CACHE, "w"), indent=0); json.dump(repos, open(d.REPOS, "w"), indent=0)
        json.dump(manual, open(d.MANUAL, "w"), indent=1, ensure_ascii=False)
        if n % 20 == 0:
            print(f"   [{n}/{len(wanted)}] {hits} found so far")
    print(f"→ {hits} of {len(wanted)} found on GitHub")

if __name__ == "__main__":
    main(sys.argv[1])
