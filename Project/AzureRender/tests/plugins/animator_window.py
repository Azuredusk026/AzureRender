"""Exercise a five-layer bound graph with the real window, pins and playback."""
import json
from plugin_host import EditorHost, arguments, capture, enter, project, report, wait_for
from graph_input import open_panel
from animator_material_graph_window import check_field, check_strip, clean_capture, menu_action


def drag(host, source, destination, offset=(0, 0)):
    for target, down, delta in ((source, False, (0, 0)), (source, True, (0, 0)),
                                (destination, True, offset), (destination, False, offset)):
        host.call("input", event=dict(action="mouse", target=target, down=down, offset=delta))
        host.frames(3)


def exercise(executable, root):
    _, manifest = project(root, ["animator_graph"])
    path = manifest.parent/"assets/motion-51.json"
    original = json.loads(path.read_bytes())
    captures = []
    with EditorHost(executable, manifest, root, startup_timeout=80) as host:
        def status():
            state = host.workspace()
            assert not state["uiErrors"], state["uiErrors"]
            return state["animatorGraph"]

        def graph():
            return host.edit("animator.describe")["graph"]

        def click(key):
            host.click("animator."+key)

        open_panel(host, "animator-graph", "animator.overflow")
        menu_action(host, "animator.expand")
        menu_action(host, "animator.bound")
        opened = status()
        assert opened["opened"] and opened["layers"] == 5 and opened["clips"] == 2, opened
        assert opened["joints"] == 1 and opened["sampledNodes"] == 2
        assert graph() == original
        check_strip(host, "animator")
        click("layers")
        click("layer.pick.3")
        assert status()["view"]["layer"] == 3
        for i in (4, 3, 2, 1):
            click("layer."+str(i))
            assert status()["view"]["layer"] == i
        drag(host, "animator.layer.weight", "animator.layer.weight", (18, 0))
        check_field(host, "animator.layer.weight")
        check_field(host, "animator.layer.mode")
        weight = graph()["graphLayers"][0]["weight"]
        assert .4 < weight <= 1, weight
        captures.append(clean_capture(host, "animator-mask"))
        click("overflow")
        assert {"animator.copy", "animator.reload", "animator.undo", "animator.redo", "animator.expand"} <= host.workspace()["widgets"].keys()
        captures.append(clean_capture(host, "animator-menu"))
        click("undo")
        assert graph() == original
        menu_action(host, "animator.redo")
        assert graph()["graphLayers"][0]["weight"] == weight
        menu_action(host, "animator.reload")
        assert {"animator.discard", "animator.keep"} <= host.workspace()["widgets"].keys()
        click("keep")
        assert status()["dirty"] and graph()["graphLayers"][0]["weight"] == weight

        click("layer.0")
        enter(host, "animator.parameter.name", "returnHome")
        click("parameter.add")
        assert graph()["parameters"][-1] == {"name":"returnHome","type":"bool","default":False}
        check_field(host, "animator.parameter.rename")
        check_field(host, "animator.parameter.default")
        enter(host, "animator.state.name", "Signal/Return")
        click("state.add")
        assert status()["view"]["groups"] == 1
        click("node.4")
        click("state.loop")
        assert not graph()["states"][2]["loop"]
        before = graph()
        drag(host, "animator.out.3", "animator.in.4")
        changed = graph()
        assert len(changed["transitions"]) == 2, (changed, status())
        transition = changed["transitions"][1]
        assert (transition["from"],transition["to"]) == ("lift","Signal/Return")
        assert transition["conditions"] == [{"op":"==","parameter":"returnHome","value":True}]
        menu_action(host, "animator.undo")
        assert graph() == before
        menu_action(host, "animator.redo")
        assert graph() == changed
        click("edge.1")
        check_field(host, "animator.transition.exit")
        check_field(host, "animator.condition.0.name")
        click("condition.add")
        drag(host, "animator.transition.exit", "animator.transition.exit", (22, 0))
        edited = graph()["transitions"][1]
        assert len(edited["conditions"]) == 2 and edited["afterSeconds"] > 0, edited
        assert {"animator.node.4","animator.out.4","animator.in.4"} <= host.workspace()["widgets"].keys()
        captures.append(clean_capture(host, "animator-wiring"))
        # Hold the real crossfade long enough for two separate rendered-frame observations.
        host.edit("animator.transition.patch", index=0, fields={"blendSeconds":4.0})
        expected = graph()
        assert expected["eventTracks"] == original["eventTracks"]
        assert expected["inertialization"] == original["inertialization"]
        assert expected["graphLayers"][1:] == original["graphLayers"][1:]
        assert expected["graphLayers"][0]["morphChannels"] == original["graphLayers"][0]["morphChannels"]
        assert json.loads(path.read_bytes()) == original
        click("save")
        assert not status()["dirty"] and json.loads(path.read_bytes()) == expected
        menu_action(host, "animator.reload")
        assert graph() == expected
        click("value.0")
        click("play")
        local = wait_for(host, lambda s: s["animatorGraph"]["view"]["highlight"] == 3)["animatorGraph"]
        assert local["running"] and not local["live"] and all(c["state"] == "lift" for c in local["clocks"])
        click("play")
        assert not status()["running"]
        detail = host.edit("animator.preview", action="step", seconds=.25)
        assert 0 < detail["clocks"][0]["blend"] < 1 and host.edit("animator.describe")["jointMatrix"][13] > 0
        captures.append(capture(host, "animator-preview"))
        click("reset")
        assert status()["view"]["highlight"] == 2

        host.click("play")
        initial = wait_for(host, lambda s: s["animatorGraph"]["live"])["animatorGraph"]
        assert initial["clocks"][0]["state"] == "hold" and not initial["running"]
        if not initial["view"]["monitor"]:
            host.click("tab.animator-graph")
            wait_for(host, lambda s: s["animatorGraph"]["view"]["monitor"])
        host.edit("animator.input", values={"lift":True})
        first = wait_for(host, lambda s: s["animatorGraph"]["view"]["highlight"] == 3)["animatorGraph"]
        host.frames(5)
        second = status()
        a, b = first["clocks"][0]["blend"], second["clocks"][0]["blend"]
        assert second["live"] and second["view"]["monitor"] and 0 < a < b < 1, (first,second)
        assert [c["state"] for c in second["clocks"]] == ["lift"]*5
        captures.append(capture(host,"animator-play"))
        host.click("stop")
        assert not status()["live"] and json.loads(path.read_bytes()) == expected
        host.edit("animator.layer.patch", passed=False, layer=1, fields={"mask":[{"path":"Missing/Bone"}]})
        host.edit("animator.state.patch", passed=False, index=2, fields={"clip":99})
        assert graph() == expected and not status()["dirty"]
    report(root,dict(layers=opened["layers"], joints=opened["joints"], clips=opened["clips"],
                     weight=weight, pinDrag=edited, undoRedo=True, roundTrip=True, sampled=detail["sampledNodes"],
                     highlight=second["view"]["highlight"], play=[a,b], states=[c["state"] for c in second["clocks"]],
                     captures=captures))


if __name__ == "__main__":
    exercise(*arguments())
