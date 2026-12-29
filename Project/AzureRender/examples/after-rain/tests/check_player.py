"""Windowed Release replay. Resolve actual RML bounds, send pointer clicks and verify persistent slots."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from PIL import Image

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE.parent / "visual-novel/tests"))
from test_replay import Replay, read, write, sha


class ReaderReplay(Replay):
    def __init__(self):
        super().__init__()
        self.cursor = 8

    def send(self, *targets):
        for target in targets:
            if isinstance(target, int):
                self.cursor += target
            elif target.startswith("@"):
                self.shot(self.cursor, target[1:])
                self.cursor += 4
            else:
                if target.startswith(("jump-","listen-","option-")):
                    self.at(self.cursor, dict(op="input",domain="game-ui", event=dict(
                        action="scroll-into-view", target="vn-"+target)))
                    self.cursor += 3
                self.click(self.cursor, "vn-" + target)
                self.cursor += 4

    def schedule(self, route, targets=None):
        targets = targets or {}
        if route == "read":
            self.send("@title", "start", 32, "@opening", "quicksave", "save", "@empty",
                         "next-page", "@second", "card-2", "save", "@stored", "card-2", "@replace",
                         "cancel", "card-2", "confirm-yes", "next", 74, "@charts", "open-history",
                         "@lines", "jump-2", "@jump", "open-settings", "voice-less", "bgm-less",
                         "speed-more", "interval-more", "skip-more", "@preferences", "back",
                         "home", "title-gallery", "@pictures", "entry-1", "@full", "close-art",
                         "tab-bgm", "entry-1", "@music", "stop", "tab-scene", "@scenes",
                         "entry-1", 12, "@replay", "close-scene", "back", "title-load",
                         "@load", "card-2", "@restored")
        elif route == "continue":
            self.send("@resume-title", "continue", 6, "@resumed", "open-settings", "@persisted",
                         "back", "next", 75, "next", 51, "next", 55, "@routes", "option-6", 32,
                         "@choice", "quicksave", "rollback", "@undo-choice", "save", "card-1",
                         "quickload", "@quick-read", "save", "card-2")
        elif route=="variables":
            self.send("start",42,"@vars-cast","next",74,"next",52,"next",74,"@vars-first","quicksave",
                      "option-6",48,"@vars-follow","rollback","@vars-back","save","card-1",
                      "rollback","@vars-before","save","card-2","next",74,"@vars-again",
                      "save","card-3","quickload","@vars-quick","save","card-4")
        elif route=="authored":
            self.send("start",42,"next",74,"next",52,"next",62,"@authored-list","option-5",
                      48,"@authored-result","quicksave","rollback","@authored-back",
                      "save","card-1","quickload","@authored-restored","save","card-2")
        elif route=="conflicts":
            from check_save_conflicts import SaveConflicts
            SaveConflicts.schedule(self)
        elif route=="upgrade":
            self.send("@prior-title","continue","@prior-continue","save","card-3",
                      "rollback","@prior-rollback","save","card-4",
                      "quickload","@prior-quick","save","card-5",
                      "load","card-2","@prior-second","save","card-6","load","next-page","@prior-page",
                      "card-2","@prior-eighth","save","card-3","load","@prior-updated",
                      "card-3","@prior-reopened")
        elif route=="choices":
            def view(row, label):
                self.at(self.cursor, dict(op="input", domain="game-ui",
                        event=dict(action="scroll-into-view",target="vn-option-"+str(row))))
                self.cursor += 4
                self.send("@"+label)
            self.send("start",42,"next",75,"next",51,"next",65,"@choices-first")
            view(512,"choices-last")
            self.send("option-512",65,"save","card-2","open-settings","language-next","back")
            view(255,"choices-filtered")
            self.send("option-255",25,"@choices-selected","quicksave","rollback","@choices-return")
            view(255,"choices-tail")
            self.send("rollback","save","card-1")
            view(512,"choices-restored")
        elif route=="long":
            self.send("start", 42, "@first", "next", 62, "next", 38, "next", 68, "@fork", "option-6",
                      48, "@second", "rollback", "@first-restored", "option-6", 51, "next", 48, "next",
                      80, "@arrival", "open-history", "@chapters")
        elif route=="locale":
            self.send("title-settings", "language-next", "@english-settings", "back", "@english-title",
                      "start", 22, "next", "@english-call", "next", 22, "next", "@charts-a", 3,
                      "@charts-b", "next", 20, "next", "next", 34, "next", "@english-choices",
                      "quicksave", "open-settings", "language-prev", "back", "@native-choices",
                      "open-history", "@native-log", "back", "open-settings", "language-next",
                      "back", "option-6", 16, "next", "open-history", "@translation-log", "back",
                      "save", "card-2", "load", "@translation-slot", "back", "quickload",
                      "@translation-restore")
        elif route=="locale-resume":
            self.send("@boot", "continue", "open-settings", "@restarted", "language-prev", "back",
                      "quickload", "@cross-language", "option-6", 52, "next", 48, "next", 98,
                      "@dawn", "home", "title-gallery", "@completed", "entry-2", "@unlocked")
        elif route=="gallery":
            self.send("start",42,"next",74,"next",52,"next",62,"option-6",48,"next",51,"next",96,
                      "home","title-gallery","tab-scene","@scene-shelf","entry-3",13,"@scene-first",
                      "scene-pause",8,"@scene-still",17,"@scene-held","scene-pause",10,"@scene-moving",
                      "scene-next",8,"@scene-second","scene-next",6,"scene-next",5,"@scene-question",
                      "scene-prev",6,"@scene-previous","scene-next",5,"@scene-again",
                      "scene-restart",4,"@scene-restart","close-scene","entry-2",16,"@scene-lamp",
                      "scene-next",14,"@scene-flash",37,"@scene-sun","close-scene","back",
                      "continue",6,"@scene-current")
        elif route=="movie":
            self.send("trailer", 37, "@movie-first", "video-toggle", 5, "@paused", 22, "@held",
                      "video-toggle", 85, "@movie-second", "video-skip", "@after-skip",
                      "trailer", 214, "@movie-third", 99, "@after-end", "start", "@after-play")
        elif route in ("voice","silent","flat"):
            self.send("start", 6, "@onset", 7, "@gap", 7, "@out", 10, "@sea", 10, "@quiet",
                      9, "@three", 9, "@short", 9, "@flash", 6, "@blink", 19, "@one", 12, "@tail")
            if route=="voice":
                self.send("next", 60, "next", 45, "open-history", "@voiced-lines",
                          "listen-3", 8, "@first-listen", "listen-1", 9, "@second-listen",
                          "back", "next", 53, "option-6", 35, "next", 55, "next", 85,
                          "open-history", "@scroll-top", "listen-7", "@scroll-early",
                          "jump-7", "@jump-earliest")
        elif route=="clips":
            def monitor(gap, label):
                self.cursor += gap
                self.at(self.cursor, dict(op="query", name="game.audioMix"),
                        dict(op="screenshot", label=label), dict(op="query", name="render.layered2d"))
                self.cursor += 4
            self.send("start")
            monitor(0,"lead")
            monitor(10,"take")
            monitor(11,"gap")
            monitor(6,"repeat")
            monitor(8,"between")
            monitor(11,"second")
            monitor(15,"over")
            self.send("open-history","listen-1")
            monitor(0,"history-first")
            monitor(14,"history-gap")
            monitor(7,"history-repeat")
            monitor(7,"history-between")
            monitor(11,"history-second")
            self.send("back")
            monitor(0,"resumed")
        elif route == "display":
            self.send("title-settings", "@original", "resolution-more", 9, "@hd",
                      "resolution-more", 9, "@wide", "mode-more", 10, "@borderless",
                      "mode-less", 9, "@window", "resolution-less", 8, "@small", "back",
                      "start", 20, "hide-ui", "@artwork", "unhide", "@visible")
        elif route=="layout":
            def measure(*ids):
                for name in ids:
                    self.at(self.cursor,dict(op="input",domain="game-ui",
                                             event=dict(action="scroll-into-view",target=name)))
                    self.cursor+=3
            self.send("start",34,"@layout-first")
            measure(targets.get("dialog","vn-plate"),"vn-save","vn-load")
            self.send("save","@layout-save","card-1","load","@layout-load","card-1","next",75,"next",51,
                      "next",55,"@layout-routes")
            measure(targets.get("choices","choices"))
            self.send("hide-ui", "@layout-hidden", "unhide", "@layout-restored", "option-6",32,"@layout-choice","rollback","@layout-back")
        elif route == "look":
            self.send("@title", "start", 34, "@opening", "open-settings", "@preferences")
        else:
            raise ValueError(route)
        self.at(self.cursor, dict(op="assert", name="engine.screenshots",
                                  equals=sum(step["op"]=="screenshot" for step in self.steps)))


def expand_choices(assets):
    """Exercise the public row limit and conditional indexing in a test copy."""
    sheet=assets/"chapters/night.azluadata"
    locale=assets/"en.azluadata"
    book=read(sheet)
    english=read(locale)
    answer=next(node for node in book["value"]["nodes"] if node["id"]=="answer")
    choices=answer["choices"]
    for i in range(len(choices)+1,513):
        key=f"channel-{i}"
        choices.append(dict(id=key,text=f"信道 {i:03d} · 已收 {{signals}} 组呼号",
                            next="answer" if i==512 else "relay",set={"reply": i}))
        english["value"]["strings"]["choice/answer/"+key]=f"Channel {i:03d} / {{signals}} call"
    # The last command returns to the same node with a different visible list.
    # Visible row 255 then refers to the original item 511 in both languages.
    for row in choices[:256]+choices[-1:]:
        row["when"]={"reply":0}
    write(sheet,book)
    write(locale,english)


def expand_chapters(assets):
    # Exercise the normal oversized project path in an isolated copy. Leave
    # runtime logic untouched and take the sixth route through both modules.
    files = read(assets/"story.azlualibs")["tables"][0]["modules"]
    stats = dict(bytes=0, nodes=0, modules={})
    known=[]
    for uri in files:
        assert uri.startswith("assets:/chapters/")
        path = assets/uri.removeprefix("assets:/")
        source = read(path)
        part = source["value"]
        chapter = part["chapters"][0]
        rows = part["nodes"]
        prefix = chapter["id"]
        # An alternate branch leads through a long series of authored texts.
        entry = "charts" if prefix == "night" else "home"
        line = next(r for r in rows if r["id"]==entry)
        end = line["next"]
        for index in range(640):
            key = prefix+"-"+str(index)
            known.append(key)
            chapter["scenes"][0]["nodes"].append(key)
            rows.append(dict(id=key, text=key+" "+"潮声 " * 510, duration=3.5, speaker="我", preset="evening",
                             next=prefix+"-"+str(index+1) if index<639 else end))
        if prefix=="night":
            answer = next(r for r in rows if r["id"]=="answer")
            answer["choices"][0]["next"]=prefix+"-0"
            rows[-1]["next"]="home"
        else:
            line["next"]=prefix+"-0"
        write(path, source)
        size=path.stat().st_size
        assert size <= 4*1024**2
        stats["bytes"]+=size
        stats["nodes"]+=len(rows)
        stats["modules"][uri] = dict(bytes=size, nodes=len(rows), sha256=sha(path))
    assert stats["bytes"] > 4*1024**2 and stats["nodes"] > 1024
    stats["preRead"]=len(known)
    write(assets.parent/"chapter-stats.json",stats)
    # Start with a long existing read history in the fresh scratch profile.
    save=assets.parent/"profile"/("project-"+read(assets.parent/"project.azureproject")["id"].encode().hex())
    save.mkdir(parents=True,exist_ok=False)
    write(save/"save-rain-global.json",dict(schemaVersion=1,payload=[
        1,"south-of-rain",1,known[:512],[],[],[],[known[512:1024],known[1024:]]]))


def check_layout(output, replay, receipt, width, height):
    assets = output/"assets"
    layout = read(assets/"story.azluadata")["value"]["skin"]["layout"]
    boxes = layout["boxes"]
    bounds = {}
    first = None
    for step, entry in zip(replay.steps,receipt["steps"]):
        if step["op"]=="query" and first is None:
            first = json.loads(entry["value"])
        if step.get("event",{}).get("action")=="scroll-into-view":
            bounds[entry["value"]["target"]] = entry["value"]["bounds"]
    for role, name in (("dialog","vn-plate"),("save","vn-save"),("load","vn-load"),("choices","choices")):
        name = layout.get("targets",{}).get(role,name)
        pixels=[n*k for n,k in zip(boxes[role],(width,height,width,height))]
        assert max(abs(a-b) for a,b in zip(pixels,bounds[name]))<1.6, (role,pixels,bounds[name])

    scene = read(assets/"lookout.azure2d")
    book = read(assets/"chapters/night.azluadata")["value"]
    place = book["nodes"][0]["actors"][0]
    src, dst = layout["actorReference"], boxes["actors"]
    ratio = min(dst[2]/src[2], dst[3]/src[3])
    for layer in ("lin","lips","eyelids"):
        rect = next(item["rect"] for item in scene["items"] if item["id"]==layer)
        pose = first["poses"][layer]
        assert abs(pose["scale"]-ratio*place.get("scale",1))<1.e-5
        for i,n in enumerate(scene["size"]):
            center = rect[i]+rect[i+2]/2
            old = center+place["offset"][i]-(src[i]+src[i+2]/2)*n
            expected = old*ratio+(dst[i]+dst[i+2]/2)*n-center
            assert abs(expected-pose["offset"][i])<.002, (layer,expected,pose)
    write(output/"layout.json",dict(layout=layout,observed=bounds,poses=first["poses"]))


def prior_progress(source, output):
    """Copy only the completed read + continue fixture into a private profile."""
    if source is None:
        raise ValueError("upgrade requires --profile from the two previous release routes")
    source=source.resolve(strict=True)
    folder,=source.glob("project-*/save-rain-8.json")
    project=folder.parent
    dest=output/"profile"/project.name
    dest.mkdir(parents=True)
    records={}
    for suffix in ("","-2","-8","-quick","-auto","-global","-prefs"):
        name="save-rain"+suffix+".json"
        file=project/name
        assert file.resolve(strict=True).is_relative_to(source)
        records[file]=sha(file)
        shutil.copyfile(file,dest/name)
        assert sha(dest/name)==records[file]
    return records


def run(player, output, route, width, height, profile=None, package=None, layout=None):
    output = output.resolve()
    if route in ("authored", "variables") and package is None:
        raise ValueError("This replay requires the published copy from the corresponding authoring test")
    if route=="conflicts" and not profile:
        raise ValueError("Use --profile from the read and continue routes")
    if route in ("upgrade", "conflicts") and profile is not None and output.is_relative_to(profile.resolve()):
        raise ValueError("Choose a separate evidence directory")
    output.mkdir(parents=True, exist_ok=False)
    if route=="upgrade":
        original=prior_progress(profile,output)
        profile=output/"profile"
    profile = (profile or output/"profile").resolve()
    captures = output/"captures"
    assert layout is None or route=="layout"
    targets = {}
    if package:
        assert route not in ("long","flat","silent","layout","clips","choices"), "Fixture mutations require a scratch project"
        manifest = read(package/"game-launch.json")
        resources = (package/manifest["resources"]).resolve()
        player = (package/manifest["player"]).resolve()
        project = (package/manifest["project"]).resolve()
        assert all(f.is_relative_to(package.resolve()) for f in (player, resources, project))
        captures = resources/"captures"
    else:
        resources = output
        project = output/"project.azureproject"
        shutil.copyfile(HERE/project.name, project)
        for name in ("config","assets"):
            shutil.copytree(HERE/name,output/name,ignore=shutil.ignore_patterns("*.azmeta",".azure"))
        if route=="layout":
            table = output/"assets/story.azluadata"
            draft = read(table)
            if layout:
                draft["value"]["skin"]["layout"] = read(layout)["value"]["skin"]["layout"]
            else:
                draft["value"]["skin"]["layout"]["boxes"] = dict(
                    actors=[.06,.08,.42,.84],dialog=[.04,.68,.92,.3],choices=[.60,.07,.345,.54],
                    save=[.792,.7,.065,.053],load=[.87,.7,.07,.053])
            # A reskinned game must target the same controls for geometry,
            # page changes, hide/restore, dynamic rows and choice selection.
            skin = draft["value"]["skin"]
            targets = skin["layout"].setdefault("targets", {})
            renamed = {"dialog":"dialogue", "vn-plate":"panel", "choices":"replies"}
            rml = output/"assets"/skin["ui"]
            markup = rml.read_text(encoding="utf-8")
            for old, new in renamed.items():
                assert markup.count(f'id="{old}"') == 1
                markup = markup.replace(f'id="{old}"', f'id="{new}"').replace("#"+old, "#"+new)
            rml.write_text(markup, encoding="utf-8")
            skin["root"] = renamed["dialog"]
            targets.update(dialog=renamed["vn-plate"],choices=renamed["choices"])
            write(table,draft)
        if route=="choices":
            expand_choices(output/"assets")
        if route=="clips":
            # Short intervals use long recordings. Check actual mixer state
            # inside every gap, independently of normal end-of-file handling.
            chapter=output/"assets/chapters/night.azluadata"
            book=read(chapter)
            node=book["value"]["nodes"][0]
            assert node["id"]=="call"
            node["audio"]=[node["audio"][0],
                dict(entity="vox-call", channel="voice", start=.4, duration=.6, volume=.92),
                dict(entity="vox-call", channel="voice", start=1.3, duration=.42, volume=.54),
                dict(entity="vox-code", channel="voice", start=2.1, duration=.75, volume=.81)]
            write(chapter,book)
        if route=="long":
            assert profile==output/"profile"
            expand_chapters(output/"assets")
        if route in ("silent", "flat"):
            level = output/"assets/lookout.azurelevel"
            scene = read(level)
            for node in scene["nodes"]:
                if "azure.audio-mix" in node["components"]:
                    node["components"]["azure.audio-mix"]["data"]["meter"]=False
            write(level,scene)
        if route=="flat":
            level = output/"assets/lookout.azure2d"
            scene = read(level)
            for item in scene["items"]:
                item.pop("normal",None)
                item.pop("mask",None)
            write(level,scene)
    conflict = None
    if route=="conflicts":
        from check_save_conflicts import SaveConflicts
        conflict = SaveConflicts(profile, output, project, captures)
        profile = output/"profile"
    replay = ReaderReplay()
    replay.schedule(route, targets)
    write(output/"steps.json",dict(schemaVersion=1,steps=replay.steps))
    labels = [step["label"] for step in replay.steps if step["op"]=="screenshot"]
    assert all(not (captures/(name+".png")).exists() for name in labels)
    cmd = [player.resolve(), "--project", project, "--resource-root", resources, "--save-root", profile,
           "--width", str(width), "--height", str(height), "--game-ui-scale", "1", "--fixed-frame-step",
           "--capture-fps", "30", "--smoke-frames", "1", "--runtime-report", output/"runtime.json",
           "--validation-script", output/"steps.json", "--validation-report", output/"validation.json",
           "--gpu-pass-timing", "--gpu-timing-output", output/"timing.json"]
    write(output/"command.json",list(map(str,cmd)))
    startup = None
    if os.name=="nt":
        startup=subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow=0
    with (output/"host.log").open("wb") as log:
        launch = dict(cwd=output, stdout=log, stderr=subprocess.STDOUT, startupinfo=startup,
                      creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0))
        result = conflict.run(cmd, **launch) if conflict else subprocess.run(cmd, timeout=104, **launch)
    data = (output/"host.log").read_text(encoding="utf8",errors="replace")
    assert result.returncode == 0 and not any(word in data for word in
        ("VUID-", "Validation Error", "[error]", "[warning][script]")), data[-2100:]
    assert "Allocator after unload: buffers=0 images=0" in data, data[-1200:]
    runtime = read(output/"runtime.json")
    assert runtime["activeScripts"] == 1 and runtime["uiDrawCalls"] and "editorWorkspace" not in runtime
    assert not runtime["scriptErrors"] and not runtime["presentationErrors"]
    receipt = read(output/"validation.json")
    assert receipt["passed"] and len(receipt["steps"])==len(replay.steps), receipt["steps"][-2:]
    pictures, clicked, sizes = {}, [], {}
    for step,obs in zip(replay.steps,receipt["steps"]):
        if step["op"]=="input":
            if step["event"]["action"] == "scroll-into-view":
                assert obs["value"]["target"] == step["event"]["target"]
                continue
            assert obs["value"]["clicked"] == step["event"]["target"]
            clicked.append(obs["value"]["clicked"])
        elif step["op"]=="screenshot":
            label = step["label"]
            assert obs["value"]["scheduled"]
            path = captures/(label+".png")
            sizes[label] = Image.open(path).size
            if route!="display":
                assert sizes[label] == (width,height)
            pictures[label] = sha(path)
    def slot(name):
        return read(next(profile.glob("project-*/save-rain-"+name+".json")))["payload"]
    if conflict:
        conflict.verify(pictures)
    elif route=="read":
        manual = slot("8")
        assert manual[3]=="call" and manual[12]=="第一章　呼号" and len(manual[11])==14
        assert len(manual[14])==82949 and manual[14].startswith("rgb1:")
        assert slot("quick")[3]=="call" and slot("prefs")[2:5]==[9,10,9]
        assert pictures["empty"]!=pictures["stored"] and pictures["replace"]!=pictures["stored"]
    elif route=="continue":
        first = read(next(profile.glob("project-*/save-rain.json")))["payload"]
        second = slot("2")
        assert first[3]=="answer" and dict(first[7])["reply"]==0
        assert second[3]=="relay" and dict(second[7])["reply"]==6
        assert dict(second[7])["signals"]==1 and dict(first[7])["signals"]==1
    elif route=="variables":
        # Only a fresh entry into the line may add 3.25. Loading or
        # rolling back to it must retain its checkpoint without adding twice.
        after = dict(beacon=False, light=False, reply=0, signals=1, station="雾港", tide=5.75)
        before = dict(after, beacon=True, station="灯塔", tide=2.5)
        assert slot("2")[3] == "code" and dict(slot("2")[7]) == before
        first = read(next(profile.glob("project-*/save-rain.json")))["payload"]
        for restored in (first, slot("quick"), slot("3"), slot("4")):
            assert restored[3] == "answer" and dict(restored[7]) == after
            assert "雾港" in restored[13] and "5.75" in restored[13] and "{" not in restored[13]
            assert [row[3] for row in restored[15]] == ["call", "charts", "code"]
            assert dict(restored[15][-1][7]) == before
            assert restored[14].startswith("rgb1:") and len(restored[14]) == 82949
    elif route=="authored":
        # Visible row five corresponds to source row six after a condition
        # hides the first branch. A stale visible index would lead elsewhere.
        before = read(next(profile.glob("project-*/save-rain.json")))["payload"]
        assert before[3] == "answer" and dict(before[7]) == dict(reply=0, signals=1, light=False)
        for after in (slot("quick"), slot("2")):
            assert after[3] == "wind" and dict(after[7]) == dict(reply=19, signals=1, light=True)
            assert after[15][-1][3] == "answer" and after[15][-1][7] == before[7]
            assert "雨快停了" in after[13]
        assert "vn-option-5" in clicked and pictures["authored-list"] != pictures["authored-result"]
    elif route=="upgrade":
        # Match restored state and history while allowing the clocks, timestamp,
        # completion flag and thumbnail of each new visit to advance.
        results={}
        for previous,new in (("auto","3"),("","4"),("quick","5"),("2","6"),("8","9")):
            key="save-rain"+("-"+previous if previous else "")+".json"
            before=read(next(p for p in original if p.name==key))["payload"]
            after=slot(new)
            assert before[1:4]==after[1:4] and before[6:11]==after[6:11]
            origin=before
            if new=="4":
                # This line comes from the auto slot's preceding checkpoint.
                # The original manual card was captured a few ticks later.
                resume=read(next(p for p in original if p.name=="save-rain-auto.json"))["payload"]
                origin=resume[15][-1]
                assert origin[1:4]==before[1:4] and origin[6:11]==before[6:11]
            assert before[12:14]==after[12:14] and after[4]>=origin[4] and after[5]
            assert after[14].startswith("rgb1:") and len(after[14])==82949
            assert before[15]==after[15]
            results[new]=dict(source="save-rain-auto.json" if new=="4" else key,
                              previousLine=new=="4",reference=key,node=after[3],
                              values=dict(after[7]),history=len(after[15]))
        assert results["3"]["node"]==results["5"]["node"]==results["6"]["node"]=="relay"
        assert results["4"]["node"]=="answer" and results["9"]["node"]=="call"
        assert slot("auto")[3]=="call"
        for file,digest in original.items():
            assert sha(file)==digest
            if file.name not in ("save-rain-auto.json","save-rain-global.json"):
                assert sha(profile/file.parent.name/file.name)==digest
        write(output/"upgrade.json",dict(passed=True,files={f.name:h for f,h in original.items()},new=results))
    elif route=="choices":
        first=read(next(profile.glob("project-*/save-rain.json")))["payload"]
        filtered=slot("2")
        chosen=slot("quick")
        assert filtered[3]=="answer" and dict(filtered[7])["reply"]==512
        assert chosen[3]=="relay" and dict(chosen[7])["reply"]==511
        assert first[3]=="answer" and dict(first[7])["reply"]==0
        assert first[5] and filtered[5] and not chosen[5]
        assert all(dict(row[7])["signals"]==1 for row in (first,filtered,chosen))
        assert [dict(row[7])["reply"] for row in chosen[15][-2:]]==[0,512]
        assert pictures["choices-first"]!=pictures["choices-last"]
        assert pictures["choices-last"]!=pictures["choices-restored"]
        assert "vn-option-512" in clicked and "vn-option-255" in clicked
    elif route=="clips":
        def series(name):
            return dict(zip(labels,(json.loads(value["value"])
                for step,value in zip(replay.steps,receipt["steps"])
                if step["op"]=="query" and step["name"]==name),strict=True))
        sound,stage=series("game.audioMix"),series("render.layered2d")
        write(output/"takes.json",dict(mix=sound,stage=stage))
        for label,row in sound.items():
            playing={key for key,value in row.items() if value["playing"]}
            wanted=set() if label.startswith("history-") else {"bearing"}
            if label in ("take","repeat","history-first","history-repeat"):
                wanted.add("vox-call")
                assert abs(row["vox-call"]["volume"] - (.54 if "repeat" in label else .92))<1.e-4
            if label in ("second","history-second"):
                wanted.add("vox-code")
            assert playing==wanted, (label,playing,wanted)
            if not label.startswith("history-") and wanted=={"bearing"}:
                assert stage[label]["poses"]["lips"]["variant"]==0, label
        assert stage["history-first"]["seconds"]==stage["history-second"]["seconds"]
        assert stage["resumed"]["seconds"]>stage["history-second"]["seconds"]
        assert slot("auto")[3]=="call"
    elif route=="layout":
        check_layout(output,replay,receipt,width,height)
        assert slot("auto")[3]=="answer" and dict(slot("auto")[7])["reply"]==0
        assert pictures["layout-save"]!=pictures["layout-load"]
        assert pictures["layout-hidden"]!=pictures["layout-restored"]
        assert clicked[-4:]==["vn-hide-ui","vn-unhide","vn-option-6","vn-rollback"]
    elif route=="long":
        assert slot("auto")[3]=="close" and dict(slot("auto")[7])==dict(light=True,reply=6,signals=1)
        assert [row[3] for row in slot("auto")[15]]==["call","charts","code","answer","relay","lamp"]
        data=slot("global")
        visited=data[3]+[node for page in data[7] for node in page]
        assert len(visited)==len(set(visited))==1287 and "close" in visited and "dawn" in data[4]
        assert len(data[3])==512 and list(map(len,data[7]))==[512,263]
    elif route=="locale":
        assert slot("lang")==[1,"south-of-rain","en"]
        assert slot("quick")[3]=="answer" and "Signals received: 1." in slot("quick")[13]
        assert slot("2")[3]=="relay" and dict(slot("2")[7])["reply"]==6
        assert dict(slot("quick")[7])["reply"]==0
        assert pictures["english-choices"]!=pictures["native-choices"]
        if (width,height)==(1280,720):
            # Isolate the high-contrast ink in the dialogue strip. Only the
            # three words with a shake tag should change after a full reveal.
            from PIL import ImageChops
            with Image.open(captures/"charts-a.png") as first, Image.open(captures/"charts-b.png") as second:
                diff=ImageChops.difference(first.convert("RGB"),second.convert("RGB"))
                ink=diff.crop((0,585,1280,621)).convert("L").point(lambda v: 255 if v>100 else 0)
                box=ink.getbbox()
                assert box and 540<=box[0]<box[2]<=775, box
    elif route=="locale-resume":
        assert slot("lang")==[1,"south-of-rain","zh-CN"]
        assert slot("auto")[3]=="close" and dict(slot("auto")[7])==dict(light=True,reply=6,signals=1)
    elif route=="gallery":
        poses = [json.loads(result["value"]) for step, result in zip(replay.steps,receipt["steps"])
                 if step["op"]=="query" and step["name"]=="render.layered2d"]
        shots = dict(zip(labels,poses,strict=True))
        write(output/"gallery.json", shots)
        assert pictures["scene-still"] == pictures["scene-held"]
        assert shots["scene-held"]["seconds"] == shots["scene-still"]["seconds"]
        assert shots["scene-moving"]["seconds"] > shots["scene-held"]["seconds"] > shots["scene-restart"]["seconds"]
        assert pictures["scene-question"] == pictures["scene-again"]
        flash = shots["scene-flash"]["transition"]
        assert flash["kind"] == "white" and .2 < flash["progress"] < .8 and flash["originSeconds"] > 0, flash
        sunrise = shots["scene-sun"]
        assert not sunrise.get("transition") and sunrise["poses"]["harbour"]["variant"] == 1
        assert all(sunrise["poses"][layer]["opacity"] == 0 for layer in ("lin","eyelids","lips"))
        assert shots["scene-current"]["poses"] == sunrise["poses"]
        assert slot("auto")[3]=="close" and dict(slot("auto")[7])==dict(light=True,reply=6,signals=1)
        assert [row[3] for row in slot("auto")[15]]==["call","charts","code","answer","relay","lamp"]
        assert set(slot("global")[3])=={"call","charts","code","answer","relay","lamp","close"}
    elif route=="movie":
        assert pictures["paused"]==pictures["held"]
        assert len({pictures["movie-"+k] for k in ("first","second","third")})==3
        assert pictures["after-end"]==pictures["after-skip"]
        assert slot("auto")[3]=="call" and runtime["audioStarts"]>=4
    elif route=="voice":
        assert runtime["audioStarts"]>=12, runtime["audioStarts"]
        assert slot("auto")[3]=="call" and dict(slot("auto")[7])["signals"]==0
        assert pictures["scroll-top"]!=pictures["scroll-early"]
    elif route=="display":
        print(sizes,flush=True)
        assert sizes["original"]==(width,height)
        assert sizes["hd"]==sizes["small"]==sizes["visible"]==(1280,720)
        assert sizes["wide"]==sizes["window"]==(1600,900)
        assert min(sizes["borderless"])>=540 and slot("prefs")[8:10]==[0,0]
        assert pictures["artwork"]!=pictures["visible"]
    summary = dict(player=sha(player),sizes=sizes,size=[width,height],route=route,clicks=clicked,pictures=pictures,
                   audioStarts=runtime["audioStarts"],uiDrawCalls=runtime["uiDrawCalls"])
    write(output/"evidence.json",summary)
    print(route,len(clicked),"clicks",len(pictures),"readbacks",runtime["audioStarts"],"audio starts")


if __name__=="__main__":
    parser=argparse.ArgumentParser()
    parser.add_argument("player",type=Path)
    parser.add_argument("output",type=Path)
    parser.add_argument("--route",choices=["read","continue","look","display","voice","silent","flat","movie","locale","locale-resume","long","layout","gallery","clips","choices","authored","variables","upgrade","conflicts"],default="read")
    parser.add_argument("--layout",type=Path)
    parser.add_argument("--width",type=int,default=1280)
    parser.add_argument("--height",type=int,default=720)
    parser.add_argument("--profile",type=Path)
    parser.add_argument("--package",type=Path)
    options=parser.parse_args()
    run(**vars(options))
