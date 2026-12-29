#!/usr/bin/env python3
"""Rebuilds catalog.json and the review list from catalog/cache.json, without a new search.

Use it after changing verified.json, denylist.json or allowlist.json.
Project data (stars, fork, description) comes from catalog/repos.json; projects missing
there are looked up once with the GitHub API and added to repos.json.
"""
import datetime, json, os, sys, time, urllib.error
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import discover as d

def repo_meta(repo):
    _, body = d.http("https://api.github.com/repos/" + repo, {"Accept": "application/vnd.github+json"})
    it = json.loads(body)
    return {"repo": it["full_name"], "stars": it["stargazers_count"],
            "description": (it.get("description") or "").strip(),
            "license": (it.get("license") or {}).get("spdx_id"), "fork": it.get("fork", False),
            "pushed": (it.get("pushed_at") or "")[:10], "topics": it.get("topics", [])}

def main():
    cache = json.load(open(d.CACHE))
    repos = json.load(open(d.REPOS)) if os.path.exists(d.REPOS) else {}
    if os.path.exists(d.OUT):  # older catalogs carry the project data of their apps
        for a in json.load(open(d.OUT))["apps"]:
            repos.setdefault(a["repo"], {k: a[k] for k in
                ("repo", "stars", "description", "license", "fork", "pushed", "topics") if k in a})
    missing = [r for r, c in cache.items() if c.get("pkgs") and r not in repos]
    if missing:
        print(f"looking up {len(missing)} projects on GitHub …")
    for r in missing:
        try:
            repos[r] = repo_meta(r); time.sleep(1)
        except urllib.error.HTTPError as e:
            print(f"   {r}: {e}", file=sys.stderr)
            repos[r] = {"repo": r, "stars": None, "description": "", "license": None,
                        "fork": False, "pushed": "", "topics": []}
    json.dump(repos, open(d.REPOS, "w"), indent=0)
    deny = set(json.load(open(d.DENY))) if os.path.exists(d.DENY) else set()
    manual = {a["repo"]: a for a in json.load(open(d.MANUAL))} if os.path.exists(d.MANUAL) else {}
    found, review = [], []
    for name, c in cache.items():
        meta = {**repos[name], "stars": repos[name].get("stars") or 0} if name in repos else None
        if not meta:
            continue
        denied = d.is_denied(name, deny)
        for p in c.get("pkgs", []):
            tid = d.title_id(p.get("content_id"))
            e = {**meta, "title_id": tid, "name": p.get("title") or name.split("/")[1],
                 "release": c["tag"], "published": c.get("published", ""), "pkg": p,
                 "category": manual.get(name, {}).get("category")}
            if not tid or d.GAME_ID.match(tid):
                review.append({**e, "reason": "game title ID" if tid else "no valid title ID"})
            elif denied:
                review.append({**e, "reason": "denylist"})
            else:
                found.append(e)
    # release dates are only in the old catalog; keep them
    old = {a["repo"]: a.get("published", "") for a in json.load(open(d.OUT))["apps"]} if os.path.exists(d.OUT) else {}
    for e in found + review:
        e["published"] = e.get("published") or old.get(e["repo"], "")
    apps = d.select(found, review, d.load_verified())
    json.dump({"generated": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%MZ"),
               "apps": apps}, open(d.OUT, "w"), indent=1, ensure_ascii=False)
    d.write_review(review)
    by = {}
    for e in review:
        k = e["reason"].split(":")[0]; by[k] = by.get(k, 0) + 1
    v = sum(a["status"] == "verified" for a in apps); h = sum(a["hidden"] for a in apps)
    print(f"catalog: {len(apps)} apps ({v} verified, {len(apps)-v} unverified, {h} hidden) | "
          f"review: {len(review)} {by}")

if __name__ == "__main__":
    main()
