"""Replay source-derived progression in the release Lua VM without touching player records."""
import argparse
import json
from pathlib import Path

from catalog_evidence import Catalog, HERE, execute, literal


def verify(data, library, published=True):
    master = data.master
    seq = master["episodes"]
    programs = [b if i in seq["main"] else {} for i, b in enumerate(master["chapters"], 1)]
    shared = dict(chapters=programs, episodes=seq, economy=master["economy"], skins=master["skins"])
    runtime = data.runtime("novel", "episodes", "conversation", "direction", "scenario_effects", published=published)
    for service in ("progress", "equipment"):
        runtime += data.runtime(service, published=published)
    runtime += "local master=" + literal(shared) + "\nlocal gear=" + literal(data.view["equipment"]) + "\n"
    result = execute(library, runtime + (HERE / "replay_episodes.lua").read_text("utf8"))
    if (result["finished"] != len(seq["main"]) or result["outfits"] != len(seq["layout"]["choices"])
            or result["skipped"] != len(seq["main"])*(len(seq["main"])-1)//2):
        raise ValueError("Incomplete serial progression coverage")
    return dict(host="Lua/service", verifiedPublishedScripts=published, results=result, hashes=data.hashes)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("lua", type=Path)
    args = parser.parse_args()
    print(json.dumps(verify(Catalog(args.project), args.lua), indent=2))
