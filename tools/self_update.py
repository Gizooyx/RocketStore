"""RocketStore: puts the latest RocketStore release into the catalog right away, without a full refresh.
Run after publishing a release; installed stores see the update at their next start."""
import json, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import discover, digests, dist

TID = "RCKT00001"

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
    dist.build()
    print(f"catalog: RocketStore {rel['tag']} ({pkg.get('version')}), sha256 {'known' if dg.get(url) else 'missing'}")

if __name__ == "__main__":
    main(sys.argv[1] if len(sys.argv) > 1 else "Gizooyx/RocketStore")
