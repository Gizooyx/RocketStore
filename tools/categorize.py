"""RocketStore: sorts catalog apps into store categories by keywords in name, description and topics.
catalog/category-overrides.json fixes single apps by title ID. Output: catalog/categories.json."""
import json, os, re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CAT = os.path.join(ROOT, "catalog")

RULES = [  # first match wins
    ("Themes", r"\btheme set|dynamic theme|home screen theme|\btheme\b for the ps4"),
    ("Stores", r"\bstore\b|fpkg|pkgi|catalog|archive\.org"),
    ("Installers", r"package installer|pkg installer|installs? pkg|install pkgs|remote package|package link|pkg merger|package merger"),
    ("Emulators", r"emulat|retroarch|\bmame\b|\bsnes\b|game ?boy|\bgba\b|\bpsp\b|\bps1\b|\bps2\b|dolphin|\bn64\b|mega ?drive|genesis|neo ?geo|dosbox|scummvm|pc-?98|j2me|java me|\bmsx\b|amiga|atari|commodore|\bc64\b|libretro|ppsspp|duckstation|pcsx|xemu|rpcs3|switch games|wine"),
    ("Plugins", r"goldhen plugin|plugin for goldhen|\.prx\b"),
    ("Media", r"music|audio|video|media|player for|\bplayer\b|stream|youtube|twitch|netflix|jellyfin|plex|kodi|navidrome|iptv|m3u|radio|podcast|movie|anime|spotify|bilibili|moonlight|cloud gaming|geforce|xbox cloud|remote play|chiaki|mirror|screen ?share"),
    ("Plugins", r"\bplugins?\b|cheat|trainer|fps unlock|120 ?hz|\bdaemon\b|background service|controllers? on|mod loader"),
    ("Social", r"discord|\bchat\b|telegram|messag|rich presence|reddit|twitter|community"),
    ("Games", r"port of|\bport\b|pinball|shooter|racing|doom|quake|tyrian|marathon|starcraft|sonic|puzzle|2048|tetris|platformer|beat'?em|\brpg\b|recompil|fan game|engine for|openbor|half-?life|counter-?strike|zelda|harkinian|xash3d|minecraft|\bgame\b(?! (installer|library|manager|backup|save))"),
    ("Tools", r"."),
]

def main():
    apps = json.load(open(os.path.join(CAT, "catalog.json")))["apps"]
    hand = json.load(open(os.path.join(CAT, "descriptions.json")))
    over_p = os.path.join(CAT, "category-overrides.json")
    over = json.load(open(over_p)) if os.path.exists(over_p) else {}
    out, count = {}, {}
    for a in apps:
        tid = a["title_id"]
        text = " ".join([a.get("name") or "", hand.get(tid) or "", a.get("description") or "", " ".join(a.get("topics") or [])]).lower()
        if (a.get("pkg") or {}).get("category") == "ac" and "theme" in (a["repo"] + " " + text).lower():
            text += " home screen theme"
        cat = over.get(tid) or next(c for c, rx in RULES if re.search(rx, text))
        out[tid] = cat
        count[cat] = count.get(cat, 0) + 1
    json.dump(out, open(os.path.join(CAT, "categories.json"), "w"), indent=0, sort_keys=True)
    print(count)

if __name__ == "__main__":
    main()
