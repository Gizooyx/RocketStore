"""RocketStore: reads each catalog package's param.sfo from its GitHub release (HTTP range requests)
and records the minimum firmware (SYSTEM_VER) and the languages it has a translated title for.
Output: catalog/pkgmeta.json, keyed by the package URL so it is only fetched again when a release changes."""
import json, os, struct, sys, concurrent.futures as cf
sys.path.insert(0, os.path.dirname(__file__))
import discover as d

OUT = os.path.join(d.CAT, "pkgmeta.json")
# param.sfo TITLE_xx index -> language (PS4 system language numbers)
LANG = {0: "JA", 1: "EN", 2: "FR", 3: "ES", 4: "DE", 5: "IT", 6: "NL", 7: "PT", 8: "RU", 9: "KO", 10: "ZH", 11: "ZH",
        12: "FI", 13: "SV", 14: "DA", 15: "NO", 16: "PL", 17: "PT", 18: "EN", 19: "TR", 20: "ES", 21: "AR", 22: "FR",
        23: "CS", 24: "HU", 25: "EL", 26: "RO", 27: "TH", 28: "VI", 29: "ID"}

def sfo(url):
    head, _ = d.rng(url, 0, 0x1000)
    if head[:4] != b"\x7fCNT": return None
    count, = struct.unpack(">I", head[0x10:0x14]); toff, = struct.unpack(">I", head[0x18:0x1C])
    table, _ = d.rng(url, toff, count * 32)
    for i in range(count):
        eid, _, _, _, off, ln = struct.unpack(">IIIIII", table[i*32:i*32+24])
        if eid == 0x1000 and 0 < ln < 65536:
            s, _ = d.rng(url, off, ln)
            return d.sfo_parse(s)
    return None

def meta(url):
    try:
        p = sfo(url)
    except Exception as e:
        return url, {"error": str(e)[:80]}
    if not p: return url, {"error": "no param.sfo"}
    v = p.get("SYSTEM_VER")
    fw = f"{(v >> 24) & 0xff:x}.{(v >> 16) & 0xff:02x}" if isinstance(v, int) and v else ""
    langs = sorted({LANG[int(k[6:])] for k, val in p.items() if k.startswith("TITLE_") and k[6:].isdigit() and int(k[6:]) in LANG and val})
    return url, {"fw": fw.lstrip("0") if fw and not fw.startswith("0.") else fw, "langs": langs}

def main():
    cat = json.load(open(d.CAT_JSON if hasattr(d, "CAT_JSON") else os.path.join(d.CAT, "catalog.json")))["apps"]
    have = json.load(open(OUT)) if os.path.exists(OUT) else {}
    urls = [a["pkg"]["url"] for a in cat if a.get("pkg", {}).get("url") and a["pkg"]["url"] not in have]
    print(len(urls), "packages to read")
    with cf.ThreadPoolExecutor(6) as ex:
        for n, (u, m) in enumerate(ex.map(meta, urls), 1):
            have[u] = m
            if n % 25 == 0:
                print(n, "done"); json.dump(have, open(OUT, "w"), indent=0)
    json.dump(have, open(OUT, "w"), indent=0)
    print("ok", len(have))

if __name__ == "__main__":
    main()
