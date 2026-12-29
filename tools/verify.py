#!/usr/bin/env python3
"""Manage catalog/verified.json, the official project per title ID.

  verify.py                 list proposals (unverified apps with >= MIN_STARS stars)
  verify.py accept ID ...   mark these title IDs as verified (their current project)
  verify.py accept --proposed   accept every proposal
  verify.py set ID owner/repo   name the official project by hand
  verify.py remove ID ...   drop title IDs from verified.json
Then run tools/rebuild.py.
"""
import json, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import discover as d

def load():
    return json.load(open(d.VERIFIED)) if os.path.exists(d.VERIFIED) else {}

def save(v):
    json.dump(dict(sorted(v.items())), open(d.VERIFIED, "w"), indent=1, ensure_ascii=False)

def proposals(apps):
    return [a for a in apps if a["status"] == "unverified" and not a["hidden"]]

def main():
    apps = json.load(open(d.OUT))["apps"]
    by_id = {a["title_id"]: a for a in apps}
    v, args = load(), sys.argv[1:]
    if not args:
        ps = proposals(apps)
        print(f"{len(ps)} proposals (unverified, >= {d.MIN_STARS} stars):\n")
        for a in ps:
            alt = f"  (also claimed by {', '.join(a['alternatives'])})" if a["alternatives"] else ""
            print(f"  {a['title_id']}  {a['name'][:30]:<30} {a['repo']:<45} {a['stars']:>5}{alt}")
        print("\naccept: tools/verify.py accept ID ...  |  all: tools/verify.py accept --proposed")
        return
    cmd, rest = args[0], args[1:]
    if cmd == "accept":
        ids = [a["title_id"] for a in proposals(apps)] if rest == ["--proposed"] else rest
        for i in ids:
            if i not in by_id:
                print(f"  {i}: not in the catalog"); continue
            v[i] = {"repo": by_id[i]["repo"], "name": by_id[i]["name"]}
            print(f"  {i} -> {by_id[i]['repo']}")
    elif cmd == "set" and len(rest) == 2:
        v[rest[0]] = {"repo": rest[1], "name": by_id.get(rest[0], {}).get("name", "")}
        print(f"  {rest[0]} -> {rest[1]}")
    elif cmd == "remove":
        for i in rest:
            print(f"  {i}: " + ("removed" if v.pop(i, None) else "was not verified"))
    else:
        sys.exit(__doc__)
    save(v)
    print("now run: tools/rebuild.py")

if __name__ == "__main__":
    main()
