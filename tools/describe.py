#!/usr/bin/env python3
"""Adds a readable "about" text to catalog apps from the first paragraph of each project's README.
Uses raw.githubusercontent.com (no API limit). Results are cached in catalog/about.json."""
import json, os, re, sys, urllib.request
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CAT = os.path.join(ROOT, "catalog", "catalog.json")
OUT = os.path.join(ROOT, "catalog", "about.json")

def fetch(repo):
    for name in ("README.md", "readme.md", "README.MD", "Readme.md", "README"):
        try:
            with urllib.request.urlopen(f"https://raw.githubusercontent.com/{repo}/HEAD/{name}", timeout=20) as r:
                return r.read(200000).decode("utf-8", "replace")
        except Exception:
            continue
    return ""

def first_paragraph(md, name):
    md = re.sub(r"<!--.*?-->", " ", md, flags=re.S)
    md = re.sub(r"```.*?```", " ", md, flags=re.S)
    for block in re.split(r"\n\s*\n", md):
        b = block.strip()
        if not b or b.startswith(("#", "|", ">", "-", "*", "!", "[!", "<img", "<p align", "<h", "===", "---")):
            continue
        b = re.sub(r"<[^>]+>", " ", b)
        b = re.sub(r"!\[[^\]]*\]\([^)]*\)", " ", b)
        b = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", b)
        b = re.sub(r"[*_`]+", "", b)
        b = re.sub(r"\s+", " ", b).strip()
        if len(b) < 40 or b.lower().startswith(("http", "download", "license", "credits", "table of contents")):
            continue
        if sum(c.isalpha() for c in b) < len(b) * 0.6:
            continue
        if len(b) > 380:
            cut = b[:380]
            b = cut[: cut.rfind(". ") + 1] if ". " in cut[100:] else cut[: cut.rfind(" ")] + " …"
        return b
    return ""

def main():
    apps = json.load(open(CAT))["apps"]
    have = json.load(open(OUT)) if os.path.exists(OUT) else {}
    todo = [a for a in apps if a["repo"] not in have]
    def work(a):
        return a["repo"], first_paragraph(fetch(a["repo"]), a["name"])
    with ThreadPoolExecutor(8) as ex:
        for i, (repo, text) in enumerate(ex.map(work, todo), 1):
            have[repo] = text
            if i % 40 == 0:
                print(f"  [{i}/{len(todo)}]", flush=True)
                json.dump(have, open(OUT, "w"), indent=0, ensure_ascii=False)
    json.dump(have, open(OUT, "w"), indent=0, ensure_ascii=False)
    print(f"→ {sum(1 for v in have.values() if v)} of {len(have)} projects have an about text")

if __name__ == "__main__":
    main()
