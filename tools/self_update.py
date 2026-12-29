"""RocketStore: puts the latest RocketStore release into the catalog right away, without a full refresh.
Run after publishing a release; installed stores see the update at their next start."""
import json, os, subprocess, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import discover, digests, dist

TID = "RCKT00001"

def release_notes(repo, tag):
    out = subprocess.run(["gh", "release", "view", tag, "-R", repo, "--json", "body", "--jq", ".body"],
                         capture_output=True, text=True).stdout
    return "\n".join(l for l in out.splitlines() if "Full Changelog" not in l).strip()

def main(repo):
    rel, assets = discover.latest_release(repo)
    url = next(u for u in assets if u.endswith(".pkg"))
    pkg = discover.pkg_info(url)
    cat_p = os.path.join(discover.CAT, "catalog.json")
    cat = json.load(open(cat_p))
    app = next(a for a in cat["apps"] if a["title_id"] == TID)
    app.update(release=rel["tag"], published=rel["published"], pkg=pkg)
    json.dump(cat, open(cat_p, "w"), indent=1, ensure_ascii=False)
    dg_p = os.path.join(discover.CAT, "digests.json")
    dg = json.load(open(dg_p))
    dg.update(digests.release_digests(repo, rel["tag"]))
    json.dump(dg, open(dg_p, "w"), indent=0, sort_keys=True)
    notes_p = os.path.join(discover.CAT, "changelog.json")
    notes = json.load(open(notes_p))
    notes[TID] = {"release": rel["tag"], "text": release_notes(repo, rel["tag"])}
    json.dump(notes, open(notes_p, "w"), indent=1, ensure_ascii=False)
    binurl = url.rsplit("/", 1)[0] + "/rocketstore.bin"
    size = next((x.get("size") for x in json.loads(subprocess.run(["gh", "release", "view", rel["tag"], "-R", repo, "--json", "assets",
                 "--jq", ".assets"], capture_output=True, text=True).stdout or "[]") if x.get("name") == "rocketstore.bin"), None)
    if size:
        json.dump({"url": binurl, "size": size}, open(os.path.join(discover.CAT, "selfbin.json"), "w"))
    dist.build()
    print(f"catalog: RocketStore {rel['tag']} ({pkg.get('version')}), sha256 {'known' if dg.get(url) else 'missing'}")

if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "Gizooyx/RocketStore")
