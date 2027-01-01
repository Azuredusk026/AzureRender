"""Exercise the real mixer panel with temporary PCM16 probes and a silent scene."""
import json
import math
import struct
import wave
from plugin_host import EditorHost, arguments, capture, focus, project, report, wait_for


def signals(assets):
    for name, pulse in (("a-sine", False), ("b-pulse", True)):
        with wave.open(str(assets/(name+".wav")), "wb") as output:
            output.setparams((1, 2, 48000, 0, "NONE", ""))
            samples = [(8192 if i % 200 == 0 else 0) if pulse else
                       round(4096*math.sin(2*math.pi*i/40)) for i in range(48000)]
            output.writeframes(struct.pack("<48000h", *samples))


def drag(host, widget, dx, dy):
    for pressed, offset in ((False, [0, 0]), (True, [0, 0]), (True, [dx, dy]), (False, [dx, dy])):
        host.call("input", event=dict(action="mouse", target="audio."+widget, down=pressed, offset=offset))
        host.frames(3)


def exercise(executable, root):
    _, manifest = project(root, ["unity_import","animator_graph","audio_mixer"])
    assets = manifest.parent/"assets"
    signals(assets)
    captures = []
    with EditorHost(executable, manifest, root, startup_timeout=80) as host:
        def status():
            data = host.workspace()
            assert not data["uiErrors"], data["uiErrors"]
            mixer = data["audioMixer"]
            assert not mixer["error"] and not mixer["listening"], mixer
            return mixer

        def click(key):
            host.click("audio."+key)

        def bus_menu(action, target="select"):
            host.click("audio.BGM."+target, button="right")
            wait_for(host, lambda ws: "audio.BGM.context."+action in ws["widgets"], 5)
            click("BGM.context."+action)
            return status()["buses"]["BGM"]

        workbench = host.workspace()
        assert set(workbench["plugins"]) == {"unity-import", "animator-graph", "audio-mixer"}
        assert len(host.edit("package.list")["warnings"]) == 3
        assert {"unityImport","animatorGraph","audioMixer"} <= workbench.keys()
        assert {"unity-import","animator-graph","audio-mixer"} <= workbench["panels"].keys()
        focus(host, "audio-mixer", "audio.expand")
        assert "audio.path" not in host.workspace()["widgets"]
        if "audio.BGM.quick" in host.workspace()["widgets"]:
            assert bus_menu("mute", "quick")["muted"]
            assert not bus_menu("reset", "quick")["muted"]
        click("expand")
        assert not status()["voices"] and not status()["routedSources"]
        captures.append(capture(host, "audio-empty"))
        host.click("audio.Master.select", button="right")
        assert "audio.Master.context.solo" in host.workspace()["widgets"]
        click("Master.context.solo")
        assert not any(b["solo"] for b in status()["buses"].values())
        if "audio.Master.context.reset" in host.workspace()["widgets"]:
            click("Master.context.reset")
        assert bus_menu("mute")["muted"]
        assert bus_menu("solo")["solo"]
        reset = bus_menu("reset")
        assert not reset["solo"] and not reset["muted"] and reset["gain"] == 1
        click("undo")
        assert status()["buses"]["BGM"]["solo"]
        click("redo")
        assert not status()["buses"]["BGM"]["solo"]
        host.edit("node.create", id="routed-probe")
        host.frames()
        click("BGM.select")
        assert "audio.guide" in host.workspace()["widgets"]
        host.click("audio.guide", offset=[-50, 18])
        assert status()["routedSources"] == 1 and not status()["voices"]
        click("undo")
        host.click("audio.guide", offset=[50, 18])
        assert not status()["routedSources"] and len(status()["voices"]) == 1
        click("addSource")
        assert status()["routedSources"] == 1 and "audio.addSource" not in host.workspace()["widgets"]
        click("undo")
        assert not status()["routedSources"] and "audio.addSource" in host.workspace()["widgets"]
        click("clear")
        assert not status()["voices"]
        for name in ("BGM", "Ambient", "Voice", "UI", "Foley", "SFX"):
            click(name+".select")
            if name == "SFX":
                click("asset")
                click("option.1")
            click("add")
        assert status()["voices"][5]["asset"] == "assets:/b-pulse.wav"
        click("play")
        original = wait_for(host, lambda s: s["audioMixer"]["frames"] > 6000)["audioMixer"]
        assert all(v["playing"] and v["envelope"] > 0 for v in original["voices"]), original
        assert all(bus["peak"] >= bus["rms"] > 0 for bus in original["buses"].values())
        assert abs(original["buses"]["BGM"]["rms"]-.125/math.sqrt(2)) < .001
        assert abs(original["buses"]["SFX"]["peak"]-.25) < .001
        drag(host, "BGM.fader", 0, 30)
        level = status()["buses"]["BGM"]
        assert .05 < level["gain"] < .9, level
        assert math.isclose(level["rms"], level["gain"]*original["buses"]["BGM"]["rms"], rel_tol=.002)
        assert status()["buses"]["Ambient"]["rms"] == original["buses"]["Ambient"]["rms"]
        click("undo")
        assert status()["buses"]["BGM"]["gain"] == 1
        click("redo")
        assert status()["buses"]["BGM"]["gain"] == level["gain"]
        click("Voice.mute")
        assert status()["buses"]["Voice"]["peak"] == 0 and status()["voices"][2]["envelope"] > 0
        click("Voice.solo")
        active = status()
        assert active["buses"]["Voice"]["solo"] and not active["buses"]["Voice"]["muted"]
        assert active["buses"]["Master"]["rms"] == active["buses"]["Voice"]["rms"] > 0
        click("SFX.solo")
        solo = status()["buses"]
        assert not solo["Voice"]["solo"] and solo["SFX"]["solo"] and solo["Voice"]["rms"] == 0
        captures.append(capture(host, "audio-solo"))
        click("Master.clear")
        drag(host, "Ambient.lowPassHz", 25, 0)
        drag(host, "Voice.highPassHz", 60, 0)
        drag(host, "Foley.pitch", 24, 0)
        changed = status()
        assert 0 < changed["buses"]["Ambient"]["rms"] < original["buses"]["Ambient"]["rms"]*.5
        assert changed["voices"][2]["highPassHz"] > 0 and changed["voices"][4]["pitch"] > 1
        assert all("audio."+name+".meters" in host.workspace()["widgets"] for name in changed["buses"])
        captures.append(capture(host, "audio-mix"))
        click("device")
        click("cancelDevice")
        assert status()["running"]
        click("save")
        path = assets/"Mix.azuremix"
        saved = json.loads(path.read_bytes())
        bar = host.workspace()["widgets"]["audio.save"]
        host.click("audio.save", offset=[-bar[2]-5, 0])
        identity = json.loads((assets/"Mix.azuremix.azmeta").read_bytes())["id"]
        assert host.workspace()["contentNavigation"]["selected"] == [identity]
        assert not status()["dirty"] and saved["buses"]["BGM"]["gain"] == level["gain"]
        # Ping reveals the asset on the Project tab of the same bottom dock.
        panels = host.workspace()["panels"]
        assert panels["assets"]["selected"] and panels["assets"]["rect"] == panels["audio-mixer"]["rect"]
        suspended = status()
        assert suspended["paused"] and not suspended["running"]
        host.click("tab.audio-mixer")
        assert status()["frames"] == suspended["frames"]
        click("play")
        assert status()["running"]
        click("reset")
        assert status()["dirty"] and status()["buses"]["Foley"]["pitch"] == 1
        click("load")
        reloaded = status()
        assert not reloaded["dirty"]
        for bus, fields in saved["buses"].items():
            assert all(reloaded["buses"][bus][key] == value for key, value in fields.items())
        click("play")
        paused = status()
        host.frames(8)
        assert paused["paused"] and status()["frames"] == paused["frames"]
        click("step")
        assert status()["frames"] == paused["frames"]+800
        click("stop")
        assert status()["frames"] == 0 and status()["buses"]["Master"]["peak"] == 0
        click("remove."+str(status()["voices"][0]["id"]))
        assert len(status()["voices"]) == 5
        click("clear")
        assert not status()["voices"]

        # Source volume and bus mute are independent safeguards. Only the native
        # pre-gain envelope should move when the Play transport opens its device.
        host.edit("node.create", id="silent-probe")
        host.edit("component.add", type="azure.audio-source")
        host.edit("component.fields", type="azure.audio-source",
                  values=dict(autoplay=True, loop=True, volume=0., asset="assets:/a-sine.wav", enabled=True))
        host.frames()
        click("Voice.select")
        click("Voice.mute")
        click("source")
        assert status()["voices"][0]["node"] == "silent-probe"
        click("apply")
        click("confirmApply")
        assert status()["routedSources"] == 1
        host.edit("document.save")
        node = next(n for n in json.loads((assets/"scene.azurelevel").read_bytes())["nodes"] if n["id"]=="silent-probe")
        component = node["components"]["azure.audio-mix"]["data"]
        assert component["meter"] and component["muted"] and component["highPassHz"] > 0
        click("play")
        host.click("play")
        # Play selects the viewport. Only a visible mixer samples the live device.
        if not host.workspace()["panels"]["audio-mixer"]["selected"]:
            host.click("tab.audio-mixer")
        live = wait_for(host, lambda s: any(v["playing"] and v["envelope"] > 0
                            for v in s["audioMixer"]["scene"]))["audioMixer"]
        assert not live["running"] and not live["listening"] and live["scene"][0]["gain"] == 0
        captures.append(capture(host, "audio-play"))
        host.click("stop")
        assert not status()["scene"] and not status()["running"]
        assert json.loads(path.read_bytes()) == saved
    report(root, dict(plugins=workbench["plugins"], voices=len(original["voices"]), levels=changed["buses"],
                      exclusiveSolo=True, busMenu=True, addSource=True, testVoice=True, preset=True, ping=True, paused=paused["frames"], scene=live["scene"],
                      deviceConfirmationCancelled=True, captures=captures))


if __name__ == "__main__":
    exercise(*arguments())
