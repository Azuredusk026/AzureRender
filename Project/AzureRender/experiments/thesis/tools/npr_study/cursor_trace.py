"""核对 Win32 指针定位记录和按事件更新的独立对照。"""
import argparse
from pathlib import Path

from audit import check, read
from display_replay import audit as compare
from evidence import save, sha, unpack
from input_trace import export, review
from launch_results import assess_replay, record

POSITION = "glfwGetCursorPos(window, &mouse_x, &mouse_y)"


def audit(folder, source=None):
    plan = read(folder/"plan.json")
    link = read(folder/"link.json")
    check((link["exe"],link["candidate"]) == (plan["poll"]["editorSha256"],plan["event"]["editorSha256"])
          and tuple(link["sources"])==("third_party/imgui/backends/imgui_impl_glfw.cpp",), "Link inputs")
    before,probe = folder/"before.json.gz",folder/"diagnostic.json.gz"
    if source:
        save(before,record(source/"final-direct"))
        save(probe,export(source,"last-pump1","diag8"))
    first = unpack(before)
    receipt = first["receipt"]
    identity = receipt["identity"]
    check(receipt["entry"]=="direct" and receipt["startedUtc"] < plan["createdUtc"] and
          all(identity[k]==v for k,v in plan["event"].items() if k not in ("editorSha256","bundleSha256")),
          "Initial trial or input mismatch")
    original = assess_replay(first,"final-direct",identity,False)
    raw = unpack(probe)
    check(raw["build"]=="diag8" and raw["executable"]!=identity["editorSha256"],"Probe identity")
    diagnosis = review(raw)
    check(POSITION in diagnosis["calls"], "No cursor trace")
    results = compare(folder)
    summary = dict(hashes={f.name:sha(f) for f in [before,probe,folder/"link.json",folder/"plan.json",
                                                    folder/"comparison.json"]},
                   initial=original,probe=diagnosis)
    report = folder/"diagnosis.json"
    if source:
        save(report,summary)
    check(read(report)==summary,"Cursor diagnostic changed")
    return results,summary


if __name__=="__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("folder",type=Path)
    cli.add_argument("--export-from",type=Path)
    args = cli.parse_args()
    trials,detail = audit(args.folder,args.export_from)
    print("Cursor queries over 100 ms",len(detail["probe"]["calls"][POSITION]["over100"]))
    for trial,row in trials.items():
        print(trial,row["host"]["over33_33ms"],row["stalls"]["largest"])
