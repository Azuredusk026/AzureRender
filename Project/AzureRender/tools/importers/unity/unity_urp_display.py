"""Resolve camera-specific URP passes before lowering the linear grade."""
from unity_source import local
from unity_volume_types import volume_type


def _component(project, owner, ref):
    if local(ref) == "0":
        return None
    guid = ref.get("guid", "").lower()
    if guid and guid not in project.paths:
        return None
    path = project.resolve(ref) if guid else owner.path
    return project.objects(path).get(local(ref))


def _beautify_event(project, pipeline, index):
    renderers = pipeline.data.get("m_RendererDataList", [])
    if index == -1:
        index = int(pipeline.data.get("m_DefaultRendererIndex", 0))
    if not 0 <= index < len(renderers):
        return None
    renderer = _component(project, pipeline, renderers[index])
    if not renderer:
        return None
    events = []
    for ref in renderer.data.get("m_RendererFeatures", []):
        feature = _component(project, renderer, ref)
        if not feature or not int(feature.data.get("m_Active", 1)):
            continue
        if volume_type(project, feature) == "BeautifyRendererFeature" and "renderPassEvent" in feature.data:
            events.append(int(feature.data["renderPassEvent"]))
    return events[0] if len(events) == 1 else None


def camera_output(lights, name):
    c = lights.compiler
    active = set()
    for obj in c.docs.values():
        if obj.kind != "Camera" or not int(obj.data.get("m_Enabled", 1)):
            continue
        owner = local(obj.data.get("m_GameObject"))
        if (owner in c.owners and c.objects[owner].data.get("m_TagString") == "MainCamera" and
                local(obj.data.get("m_TargetTexture")) == "0" and lights.active(c.owners[owner], name)):
            active.add(owner)
    if len(active) != 1:
        return {}
    cameras = [o for o in c.docs.values() if o.kind == "MonoBehaviour" and
               local(o.data.get("m_GameObject")) in active and int(o.data.get("m_Enabled", 1)) and
               volume_type(c.project, o) == "UniversalAdditionalCameraData"]
    if len(cameras) != 1 or int(cameras[0].data.get("m_CameraType", 0)):
        return {}
    camera = cameras[0]
    if not int(camera.data.get("m_RenderPostProcessing", 0)):
        return {}
    result = {"component": camera.source_id, "antiAliasing": int(camera.data.get("m_Antialiasing", 0))}
    if "source" in lights.pipeline:
        pipe = c.project.objects(c.project.root / lights.pipeline["source"])[lights.pipeline["fileID"]]
        event = _beautify_event(c.project, pipe, int(camera.data.get("m_RendererIndex", -1)))
        if event is not None:
            result["beautifyEvent"] = event
    return result


def compose_early_contrast(grade, camera):
    # URP schedules BeforeRenderingPostProcessing at 550. Preserve unknown,
    # nonlinear and spatial stacks where a single affine transform cannot match.
    if (camera.get("beautifyEvent", 550) >= 550 or grade.get("toneMapping") or
            "gradeGamma" not in grade or grade.get("contrast", 1) == 1):
        return False
    contrast = grade["contrast"]
    lift = grade.get("gradeLift", [0.] * 3)
    gain = [v * (1 - b) for v, b in zip(grade.get("tint", [1.] * 3), lift)]
    # Beautify applies contrast before brightness. The native EV already
    # scales the input, so the constant term must receive the same scale.
    pivot = .5 * 2 ** grade.get("exposure", 0)
    bias = [b + pivot * (1 - contrast) * v for b, v in zip(lift, gain)]
    if not all(-1 <= b < 1 for b in bias):
        return False
    tint = [v * contrast / (1 - b) for v, b in zip(gain, bias)]
    if not all(0 <= v <= 2 for v in tint):
        return False
    grade.update(tint=tint, gradeLift=bias, contrast=1.)
    return True
