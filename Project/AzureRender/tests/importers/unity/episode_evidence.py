"""Replay source-derived progression in the release Lua VM without touching player records."""
import argparse
import json
from pathlib import Path

from catalog_evidence import Catalog, HERE, execute, literal


def verify(data, library, published=True):
    master = data.master
    seq = master["episodes"]
    selection = set(seq["main"]) | {i for q in seq.get("series", []) for i in q["chapters"]}
    programs = [b if i in selection else {} for i, b in enumerate(master["chapters"], 1)]
    shared = dict(chapters=programs, episodes=seq, economy=master["economy"], skins=master["skins"],
                  environments=master["environments"])
    extra = ("special",) if seq.get("series") else ()
    runtime = data.runtime("novel", "episodes", *extra, "conversation", "direction", "scenario_effects",
                           published=published)
    for service in ("progress", "equipment"):
        runtime += data.runtime(service, published=published)
    runtime += "local master=" + literal(shared) + "\nlocal gear=" + literal(data.view["equipment"]) + "\n"
    room = data.view["novel"]["directions"]["room"]
    if published:
        from hashlib import sha256
        maps = room["signal"]["textures"]
        for binding in maps.values():
            asset = data.asset(binding["asset"])
            if sha256(asset.read_bytes()).hexdigest() != binding["sha256"]:
                raise ValueError("Mismatched connection signal map")
    runtime += "local room=" + literal(room) + "\n"
    result = execute(library, runtime + (HERE / "replay_episodes.lua").read_text("utf8"))
    if (result["special"] != len(selection) - len(seq["main"])
            or result["finished"] != len(seq["main"]) or result["outfits"] != len(seq["layout"]["choices"])
            or result["skipped"] != len(seq["main"])*(len(seq["main"])-1)//2):
        raise ValueError("Incomplete serial progression coverage")
    return dict(host="Lua/service", verifiedPublishedScripts=published, results=result, hashes=data.hashes,
                signal=room["signal"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("lua", type=Path)
    args = parser.parse_args()
    print(json.dumps(verify(Catalog(args.project), args.lua), indent=2))
