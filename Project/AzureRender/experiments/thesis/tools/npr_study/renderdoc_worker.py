"""Run only inside qrenderdoc --python. Launch the nominated editor and audit its own captures."""
import hashlib
import json
import os
from pathlib import Path
import time
import traceback

import renderdoc as rd


def sha(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1048576), b""):
            digest.update(chunk)
    return digest.hexdigest()


def capture(request, status):
    options = rd.CaptureOptions()
    options.apiValidation = False
    options.hookIntoChildren = False
    options.refAllResources = False
    output = Path(request["output"])
    cmd = request["command"]
    # Applying VK_INSTANCE_LAYERS to the replay process would capture its own device.
    env = {"VK_IMPLICIT_LAYER_PATH": request["layerDirectory"], "VK_LAYER_PATH": request["layerDirectory"],
           "VK_LOADER_LAYERS_ALLOW": "VK_LAYER_RENDERDOC_Capture",
           "VK_INSTANCE_LAYERS": "VK_LAYER_RENDERDOC_Capture"}
    previous = {key: os.getenv(key) for key in env}
    try:
        os.environ.update(env)
        result = rd.ExecuteAndInject(cmd[0], str(output), request["arguments"], [],
                                     str(output / "editor"), options, False)
    finally:
        for key, value in previous.items():
            if value is None:
                os.environ.pop(key, None)
            else:
                os.environ[key] = value
    if result.result != rd.ResultCode.Succeeded:
        raise RuntimeError(str(result.result))
    end = time.monotonic() + 15
    control = None
    try:
        while time.monotonic() < end:
            control = rd.CreateTargetControl("", result.ident, "AzureRender NPR study", False)
            if control:
                break
            time.sleep(.05)
        if not control:
            raise RuntimeError("Unable to connect to the launched editor")
        status["pid"] = control.GetPID()
        status["target"] = control.GetTarget()
        status["captures"] = []
        status["messages"] = []
        for frame in request["frames"]:
            control.QueueCapture(frame, 1)
        end = time.monotonic() + request["timeout"]
        while time.monotonic() < end and control.Connected():
            message = control.ReceiveMessage(None)
            if message.type == rd.TargetControlMessageType.Noop:
                continue
            if len(status["messages"]) < 32:
                status["messages"].append(str(message.type))
            if message.type == rd.TargetControlMessageType.NewCapture:
                data = message.newCapture
                path = Path(data.path).resolve()
                if path.parent != output or path.suffix != ".rdc":
                    raise ValueError("Capture outside the requested output")
                status["captures"].append({"frame": data.frameNumber, "file": path.name,
                    "api": str(data.api), "bytes": path.stat().st_size, "sha256": sha(path)})
            if message.type == rd.TargetControlMessageType.Disconnected:
                break
        if not (output / "runtime.json").is_file():
            raise RuntimeError("Editor report missing after capture")
        reported = {item["frame"]: item for item in status["captures"]}
        for frame in request["frames"]:
            if frame not in reported:
                # A short-lived target can exit before delivering its last socket notification.
                # Require a fresh matching file and a full Vulkan replay before accepting it.
                path = output / ("editor_frame%d.rdc" % frame)
                if not path.is_file():
                    raise RuntimeError("Missing requested frame %d" % frame)
                reported[frame] = {"frame": frame, "file": path.name, "source": "disk after target exit",
                    "bytes": path.stat().st_size, "sha256": sha(path)}
        status["captures"] = [reported[frame] for frame in request["frames"]]
    finally:
        if control:
            control.Shutdown()


def flatten(actions):
    for action in actions:
        yield action
        yield from flatten(action.children)


def inspect_commands(controller, structured, ops, draws, barriers):
    # Find the material-to-lighting transition from the draw pattern rather
    # than relying on event numbers, which change with driver and ImGui state.
    candidates = [i for i in range(1, len(draws)-2) if draws[i-1][3] and
                  all(not entry[3] and entry[1] == 3 for entry in draws[i:i+3])]
    if len(candidates) != 1:
        raise ValueError("Ambiguous lighting/outline/resolve sequence: " + str(candidates))
    i = candidates[0]
    start = i-1
    while start > 0 and draws[start-1][3]:
        start -= 1
    if start < 2 or i == start:
        raise ValueError("Material draws missing")
    def shader_hash(pipe, stage):
        shader = pipe.GetShaderReflection(stage)
        return hashlib.sha256(bytes(shader.rawBytes)).hexdigest() if shader is not None else None

    # Keep shadows and the opaque snapshot as well as the final material draws.
    # A material-only comparison would miss earlier character work.
    geometry = []
    for event, count, instances, indexed in draws[:i]:
        controller.SetFrameEvent(event, False)
        pipe = controller.GetPipelineState()
        geometry.append({"event": event, "indices": count, "instances": instances, "indexed": indexed,
                         "vertexSha256": shader_hash(pipe, rd.ShaderStage.Vertex),
                         "fragmentSha256": shader_hash(pipe, rd.ShaderStage.Fragment)})
    material = geometry[start:]
    targets = []
    stages = []
    for event, count, instances, indexed in draws[i:i+3]:
        controller.SetFrameEvent(event, False)
        pipe = controller.GetPipelineState()
        shader = pipe.GetShaderReflection(rd.ShaderStage.Fragment)
        vulkan = controller.GetVulkanPipelineState()
        current = vulkan.currentPass
        render = current.renderpass
        inputs = [{"name": item.name, "set": item.fixedBindSetOrSpace,
                   "binding": item.fixedBindNumber, "type": str(item.descriptorType),
                   "inputAttachment": item.isInputAttachment} for item in shader.readOnlyResources]
        index = 3 if render.dynamic else 0
        target = pipe.GetOutputTargets()[index]
        stages.append({"event": event, "dynamic": render.dynamic, "subpass": render.subpass,
                       "inputs": inputs, "attachments": list(render.inputAttachments),
                       "locations": list(render.colorAttachmentLocations),
                       "indices": list(render.colorAttachmentInputIndices),
                       "resolution": [current.framebuffer.width, current.framebuffer.height],
                       "fragmentSha256": hashlib.sha256(bytes(shader.rawBytes)).hexdigest(),
                       "output": str(target.resource), "format": target.format.Name()})
        targets.append(target.resource)
    controller.SetFrameEvent(draws[-1][0], True)
    sizes = {str(t.resourceId): [t.width, t.height] for t in controller.GetTextures()}
    for item, target in zip(stages, targets):
        item["textureExtent"] = sizes[str(target)]
        raw = controller.GetTextureData(target, rd.Subresource(0, 0, 0))
        item["bytes"] = len(raw)
        item["pixelsSha256"] = hashlib.sha256(bytes(raw)).hexdigest()
    messages = [{"source": str(m.source), "severity": str(m.severity), "event": m.eventId,
                 "text": m.description[:512]} for m in controller.GetDebugMessages()]
    return {"beforeMaterials": geometry[:start], "materials": material, "stages": stages,
            "barriers": barriers, "messages": messages[:16]}


def scan(path):
    handle = rd.OpenCaptureFile()
    controller = None
    try:
        if handle.OpenFile(str(path), "", None) != rd.ResultCode.Succeeded:
            raise RuntimeError("RDC open failed")
        result, controller = handle.OpenCapture(rd.ReplayOptions(), None)
        if result != rd.ResultCode.Succeeded:
            raise RuntimeError(str(result))
        if controller.GetAPIProperties().pipelineType != rd.GraphicsAPI.Vulkan:
            raise ValueError("Capture did not use Vulkan")
        structured = controller.GetStructuredFile()
        ops = []
        draws = []
        barriers = []
        for action in flatten(controller.GetRootActions()):
            for event in action.events:
                name = structured.chunks[event.chunkIndex].name
                if name == "vkCmdPipelineBarrier":
                    chunk = structured.chunks[event.chunkIndex]
                    fields = {}
                    for key in ("srcStageMask", "dstStageMask", "dependencyFlags", "memoryBarrierCount"):
                        value = chunk.FindChild(key)
                        if value is not None:
                            fields[key] = value.AsInt()
                    barriers.append({"event": int(event.eventId), **fields})
                if name.startswith(("vkCmdBeginRender", "vkCmdEndRender", "vkCmdNextSubpass",
                                    "vkCmdSetRendering", "vkCmdPipelineBarrier", "vkCmdDraw", "vkCmdDispatch")):
                    ops.append([int(event.eventId), name])
            if action.flags & rd.ActionFlags.Drawcall:
                draws.append([action.eventId, action.numIndices, action.numInstances,
                              bool(action.flags & rd.ActionFlags.Indexed)])
        detail = inspect_commands(controller, structured, ops, draws, barriers)
        return {"operations": sorted(ops), "draws": draws, **detail,
                "events": len(structured.chunks), "sha256": sha(path)}
    finally:
        if controller:
            controller.Shutdown()
        handle.Shutdown()


def main():
    request = json.loads(Path(os.environ["AZURE_NPR_REVIEW_REQUEST"]).read_text(encoding="utf-8"))
    output = Path(request["output"])
    receipt = {"status": "failed"}
    try:
        receipt["version"] = rd.GetVersionString()
        if request["operation"] == "capture":
            capture(request, receipt)
        elif request["operation"] == "replay":
            receipt["traces"] = []
            for name in request["files"]:
                record = scan(Path(name))
                record["file"] = Path(name).name
                receipt["traces"].append(record)
                (output / "partial.json").write_text(json.dumps(receipt, indent=2), encoding="utf-8")
        else:
            raise ValueError("Unknown operation")
        receipt["status"] = "passed"
    except Exception:
        receipt["error"] = traceback.format_exc()
    (output / (request["operation"] + ".json")).write_text(
        json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
    os._exit(0 if receipt["status"] == "passed" else 1)


main()
