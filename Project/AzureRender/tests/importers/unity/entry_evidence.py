"""Check a recorded native launch against the exported order, independent of the screenshot writer."""
import argparse
import json
from pathlib import Path
import re


def verify(manifest, steps, result, report, log):
    order = [manifest["startupScene"]]
    for row in manifest["transitions"]:
        if row["from"] != order[-1] or row["to"] in order:
            raise ValueError("Expected a contiguous entry route")
        order.append(row["to"])
    committed = re.findall(r"Level committed:\s*([^\r\n]+)", log)
    if committed != order[1:] or report.get("scene") != order[-1] or report.get("levelRevision") != len(order):
        raise ValueError("Native level commits do not reach the published content")
    if (not report.get("activeScripts") or not report.get("nodes") or not report.get("uiDrawCalls")
            or report.get("scriptErrors") != [] or report.get("presentationErrors") != []):
        raise ValueError("No active scripted UI or runtime error in final level")
    if (not result.get("passed") or result.get("completedSteps") != len(steps)
            or result.get("plannedSteps") != len(steps) or len(result["steps"]) != len(steps)):
        raise ValueError("Incomplete native validation")
    waits, samples = [], 0
    for i, (op, item) in enumerate(zip(steps, result["steps"])):
        if item.get("step") != i or not item.get("passed"):
            raise ValueError("Failed or out of order observation")
        if op.get("name") == "game.levelRevision" and op["op"] == "wait-until":
            if item["value"] != op["equals"]:
                raise ValueError("Unexpected runtime revision")
            waits.append(item["value"])
        elif op.get("name") == "game.state" and len(waits) == len(order):
            if json.loads(item["value"])["levelRevision"] != waits[-1]:
                raise ValueError("Observed scene changed after activation")
            samples += 1
    # RuntimeLifecycle also counts the initial empty scene. The final report
    # instead counts committed levels starting at one.
    if waits != list(range(2, 2 + len(order))) or not samples:
        raise ValueError("Expected a wait per runtime revision and a final game state")
    return {"committed": order, "observations": waits, "samples": samples, "nodes": len(report["nodes"])}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("prefix", help="Recording path without the -steps.json suffix")
    args = parser.parse_args()

    def load(suffix):
        return json.loads(Path(args.prefix + "-" + suffix + ".json").read_bytes())

    print(json.dumps(verify(json.loads(args.manifest.read_bytes()), load("steps")["steps"], load("validation"),
                            load("runtime"), Path(args.prefix + "-player.log").read_text("utf8", errors="replace"))))
