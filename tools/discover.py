#!/usr/bin/env python3
"""RocketStore: finds PS4 homebrew projects on GitHub and builds catalog/catalog.json.

1. GitHub search (several queries) -> candidates with stars/description
2. latest release of each project via the regular GitHub pages (no API limit)
3. reads the header of every .pkg in that release with range requests:
   content ID (=> title ID) and param.sfo (APP_VER, TITLE)
4. drops game title IDs and denylisted projects, keeps one project per title ID:
   catalog/verified.json names the official project for a title ID; any other project
   shipping that ID is flagged as suspicious (see select())

Cache: catalog/cache.json (unchanged release tag => nothing is downloaded again).
Set GITHUB_TOKEN for a faster search (e.g. in a GitHub Action).
"""
import json, os, re, struct, sys, time, urllib.error, urllib.parse, urllib.request, datetime

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CAT = os.path.join(ROOT, "catalog")
OUT, CACHE = os.path.join(CAT, "catalog.json"), os.path.join(CAT, "cache.json")
MANUAL, DENY = os.path.join(CAT, "apps.json"), os.path.join(CAT, "denylist.json")
UA = "RocketStore-catalog (PS4 homebrew index)"
QUERIES = ["topic:ps4-homebrew", "topic:goldhen", "topic:ps4 homebrew", "topic:openorbis",
           "topic:ps4-pkg", "topic:ps4-app", "ps4 homebrew pkg in:readme,description",
           "ps4 pkg goldhen in:readme,description"]
GAME_ID = re.compile(r"^(CUSA|PCSA|PCSE|PLAS|PCAS|PCJS|SLUS|SLES|SCES|SCUS|SLPM|SLPS|SCPS|SCAJ|SLKA|NPUB|NPEB|BLUS|BLES|BCUS|BCES|PPSA)\d")
DELAY = float(os.environ.get("ROCKETSTORE_DELAY", "1.0"))

def http(url, headers=None, method="GET"):
    h = {"User-Agent": UA}
    tok = os.environ.get("GITHUB_TOKEN")
    if tok and "api.github.com" in url:
        h["Authorization"] = "Bearer " + tok
    h.update(headers or {})
    for attempt in range(4):
        try:
            r = urllib.request.urlopen(urllib.request.Request(url, headers=h, method=method), timeout=30)
            return r, r.read() if method == "GET" else b""
        except urllib.error.HTTPError as e:
            if e.code in (403, 429) and attempt < 3:
                wait = int(e.headers.get("Retry-After") or 60)
                print(f"   (GitHub rate limit, waiting {wait}s)", file=sys.stderr); time.sleep(wait); continue
            raise

def search():
    repos = {}
    for q in QUERIES:
        for page in range(1, 11):
            url = "https://api.github.com/search/repositories?" + urllib.parse.urlencode(
                {"q": q, "per_page": 100, "page": page, "sort": "stars"})
            try:
                _, body = http(url, {"Accept": "application/vnd.github+json"})
            except urllib.error.HTTPError as e:
                print(f" ! search '{q}' page {page}: {e}", file=sys.stderr); break
            items = json.loads(body).get("items", [])
            for it in items:
                if it.get("archived") and not it.get("stargazers_count"):
                    continue
                repos[it["full_name"]] = {"repo": it["full_name"], "stars": it["stargazers_count"],
                    "description": (it.get("description") or "").strip(),
                    "license": (it.get("license") or {}).get("spdx_id"), "fork": it.get("fork", False),
                    "pushed": (it.get("pushed_at") or "")[:10], "topics": it.get("topics", [])}
            time.sleep(7 if not os.environ.get("GITHUB_TOKEN") else 2)
            if len(items) < 100:
                break
        print(f"  search '{q}': {len(repos)} projects so far")
    return repos

def latest_release(repo):
    """Tag and PKG assets of the latest release via github.com (not the API)."""
    r, _ = http(f"https://github.com/{repo}/releases/latest", method="HEAD")
    final = r.geturl()
    m = re.search(r"/releases/tag/([^/?#]+)$", final)
    if not m:
        return None, []
    tag = urllib.parse.unquote(m.group(1))
    time.sleep(DELAY)
    _, body = http(f"https://github.com/{repo}/releases/expanded_assets/{urllib.parse.quote(tag)}")
    html = body.decode(errors="replace")
    assets = sorted(set(re.findall(r'href="(/' + re.escape(repo) + r'/releases/download/[^"]+?\.pkg)"', html, re.I)))
    dates = re.findall(r'datetime="([0-9T:\-Z]+)"', html)
    return {"tag": tag, "published": (dates[0] if dates else "")[:10]}, ["https://github.com" + a for a in assets]

def rng(url, start, length):
    r, body = http(url, {"Range": f"bytes={start}-{start+length-1}"})
    size = None
    cr = r.headers.get("Content-Range", "")
    if "/" in cr and cr.split("/")[-1].isdigit():
        size = int(cr.split("/")[-1])
    return body, size

def sfo_parse(s):
    if s[:4] != b"\0PSF":
        return {}
    kt, dt, n = struct.unpack("<III", s[8:20]); r = {}
    for k in range(n):
        ko, fmt, ln, mx, do = struct.unpack("<HHIII", s[20 + k*16:36 + k*16])
        key = s[kt+ko:s.index(b"\0", kt+ko)].decode(errors="replace")
        v = s[dt+do:dt+do+ln]
        r[key] = struct.unpack("<I", v[:4])[0] if fmt == 0x404 else v.split(b"\0")[0].decode(errors="replace")
    return r

def pkg_info(url):
    head, size = rng(url, 0, 0x1000)
    if head[:4] != b"\x7fCNT":
        return None
    cid = head[0x40:0x64].split(b"\0")[0].decode(errors="replace")
    count, = struct.unpack(">I", head[0x10:0x14]); toff, = struct.unpack(">I", head[0x18:0x1C])
    info = {"url": url, "name": urllib.parse.unquote(url.rsplit("/", 1)[-1]), "size": size, "content_id": cid}
    if 0 < count < 4096:
        time.sleep(DELAY / 2)
        table, _ = rng(url, toff, count * 32)
        for i in range(count):
            eid, _, _, _, off, ln = struct.unpack(">IIIIII", table[i*32:i*32+24])
            if eid == 0x1000 and 0 < ln < 65536:  # param.sfo
                time.sleep(DELAY / 2)
                s, _ = rng(url, off, ln)
                p = sfo_parse(s)
                info.update(app_ver=p.get("APP_VER"), version=p.get("VERSION"),
                            title=p.get("TITLE"), category=p.get("CATEGORY"))
                break
    return info

def title_id(cid):
    m = re.match(r"^[A-Z]{2}\d{4}-([A-Z]{4}\d{5})_", cid or "")
    return m.group(1) if m else None

REPOS = os.path.join(CAT, "repos.json")
REVIEW, REVIEW_MD = os.path.join(CAT, "review.json"), os.path.join(CAT, "review.md")

ALLOW = os.path.join(CAT, "allowlist.json")
VERIFIED = os.path.join(CAT, "verified.json")
MIN_STARS = 10  # unverified apps below this are hidden by default in the store

def load_verified():
    """title ID -> official repo (lower case). Only this repo may ship packages for that ID."""
    if not os.path.exists(VERIFIED):
        return {}
    return {k: v["repo"].lower() for k, v in json.load(open(VERIFIED)).items()}

def select(found, review, verified):
    """One app per title ID, with the source protection rules.

    - verified title ID: only the official repo is used; every other package with that
      ID goes to the review list as suspicious (possible hijack)
    - unverified title ID with several claimants: the best (original, stars, newest) is
      listed as unverified, the others go to the review list as suspicious
    - unverified apps get status "unverified"; below MIN_STARS also "hidden": true
    """
    groups = {}
    for e in found:
        groups.setdefault(e["title_id"], []).append(e)
    apps = []
    for tid, es in groups.items():
        es = sorted(es, key=lambda e: (not e["fork"], e["stars"] or 0, e["published"]), reverse=True)
        seen, uniq = set(), []
        for e in es:  # one entry per repo (a release may hold several pkgs with one ID)
            if e["repo"].lower() not in seen:
                seen.add(e["repo"].lower()); uniq.append(e)
        off = verified.get(tid)
        if off:
            best = next((e for e in uniq if e["repo"].lower() == off), None)
            for e in uniq:
                if e is not best:
                    review.append({**e, "reason": "suspicious: title ID of " + off if best
                                   else "suspicious: official " + off + " has no package"})
            if best:
                apps.append({**best, "status": "verified", "hidden": False, "alternatives": []})
            continue
        best = uniq[0]
        for e in uniq[1:]:
            review.append({**e, "reason": "suspicious: same title ID as " + best["repo"]})
        apps.append({**best, "status": "unverified", "hidden": (best["stars"] or 0) < MIN_STARS,
                     "alternatives": [e["repo"] for e in uniq[1:]]})
    return sorted(apps, key=lambda e: (e["status"] != "verified", -(e["stars"] or 0)))

def is_denied(repo, deny):
    """Denylist match; projects on catalog/allowlist.json are always allowed."""
    allow = {a.lower() for a in json.load(open(ALLOW))} if os.path.exists(ALLOW) else set()
    r = repo.lower()
    if r in allow:
        return False
    return any((d[1:] in r) if d.startswith("*") else (d == r) for d in deny)

def write_review(review):
    """Filtered packages (games, denylist) for manual review. Never part of the store."""
    review = sorted(review, key=lambda e: (e["reason"], -(e.get("stars") or 0), e["repo"]))
    json.dump(review, open(REVIEW, "w"), indent=1, ensure_ascii=False)
    lines = ["# RocketStore – manual review", "",
             "Packages that were filtered out of the catalog. They are never listed in the store.", "",
             "| Reason | Project | Stars | Release | Title ID | Title | Package |",
             "|---|---|---|---|---|---|---|"]
    for e in review:
        p = e.get("pkg") or {}
        lines.append("| {} | [{}](https://github.com/{}) | {} | {} | {} | {} | {} |".format(
            e["reason"], e["repo"], e["repo"], e.get("stars", ""), e.get("release", ""),
            e.get("title_id") or "", (p.get("title") or "").replace("|", "/"),
            (p.get("name") or "").replace("|", "/")))
    open(REVIEW_MD, "w").write("\n".join(lines) + "\n")

def main():
    deny = set(json.load(open(DENY))) if os.path.exists(DENY) else set()
    manual = {a["repo"]: a for a in json.load(open(MANUAL))} if os.path.exists(MANUAL) else {}
    cache = json.load(open(CACHE)) if os.path.exists(CACHE) else {}
    print("1) GitHub search …")
    repos = search()
    for r, a in manual.items():
        repos.setdefault(r, {"repo": r, "stars": 0, "description": "", "license": None, "fork": False,
                             "pushed": "", "topics": []})
    print(f"   {len(repos)} projects found\n2) checking releases …")
    json.dump(repos, open(REPOS, "w"), indent=0)
    found, review = [], []
    for n, (name, meta) in enumerate(sorted(repos.items(), key=lambda kv: -kv[1]["stars"]), 1):
        denied = is_denied(name, deny)
        try:
            rel, assets = latest_release(name)
        except Exception as ex:
            print(f"   [{n}/{len(repos)}] {name}: {ex}", file=sys.stderr); continue
        time.sleep(DELAY)
        if not rel or not assets:
            continue
        c = cache.get(name)
        if c and c.get("tag") == rel["tag"]:
            pkgs = c["pkgs"]
        else:
            pkgs = []
            for url in assets[:6]:
                try:
                    p = pkg_info(url)
                except Exception as ex:
                    print(f"   {name}: {url.rsplit('/',1)[-1]}: {ex}", file=sys.stderr); p = None
                if p:
                    pkgs.append(p)
                time.sleep(DELAY)
            cache[name] = {"tag": rel["tag"], "pkgs": pkgs}
            json.dump(cache, open(CACHE, "w"), indent=0)
        for p in pkgs:
            tid = title_id(p.get("content_id"))
            e = {**meta, "title_id": tid, "name": p.get("title") or name.split("/")[1],
                 "release": rel["tag"], "published": rel["published"], "pkg": p,
                 "category": manual.get(name, {}).get("category")}
            if not tid or GAME_ID.match(tid):
                review.append({**e, "reason": "game title ID" if tid else "no valid title ID"})
            elif denied:
                review.append({**e, "reason": "denylist"})
            else:
                found.append(e)
        if n % 25 == 0:
            print(f"   [{n}/{len(repos)}] {len(found)} packages so far")
    apps = select(found, review, load_verified())
    json.dump({"generated": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%MZ"),
               "apps": apps}, open(OUT, "w"), indent=1, ensure_ascii=False)
    write_review(review)
    v = sum(a["status"] == "verified" for a in apps); h = sum(a["hidden"] for a in apps)
    print(f"\n→ {OUT}: {len(apps)} apps ({v} verified, {h} hidden below {MIN_STARS} stars) "
          f"from {len(found)} packages, {len(repos)} projects")
    print(f"→ {REVIEW}: {len(review)} packages to review by hand")

if __name__ == "__main__":
    main()
