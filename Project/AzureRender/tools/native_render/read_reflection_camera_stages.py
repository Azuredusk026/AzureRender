"""Find reflected compute bindings in a Player frame and export their mip-zero bytes."""
import hashlib
import json
from pathlib import Path
import zlib


PROGRAMS = (
    'projected_reflection_prepare.comp.spv',
    'projected_reflection_trace.comp.spv',
    'reflection_trace_packed.comp.spv',
    'reflection_trace_float.comp.spv',
    'reflection_temporal_packed.comp.spv',
    'reflection_temporal_float.comp.spv',
    'reflection_spatial_filter.comp.spv',
)

SELECTION = {
    'projected_reflection_prepare.comp.spv': {'read': {0}, 'write': {2, 3, 4}},
    'projected_reflection_trace.comp.spv': {'read': {3, 4, 5, 7}, 'write': {9, 10, 11}},
    'reflection_trace_packed.comp.spv': {'read': {0}, 'write': {2, 3}},
    'reflection_trace_float.comp.spv': {'read': {0}, 'write': {2, 3}},
    'reflection_temporal_packed.comp.spv': {'read': {1, 5}, 'write': {6, 7}},
    'reflection_temporal_float.comp.spv': {'read': {1, 5}, 'write': {6, 7}},
    'reflection_spatial_filter.comp.spv': {'read': {1, 6}, 'write': {4}},
}


def walk(actions):
    for action in actions:
        yield action
        yield from walk(action.children)


def extract(rd, path, shader_directory, output):
    capture = rd.OpenCaptureFile()
    controller = None
    try:
        result = capture.OpenFile(str(path), '', None)
        assert result == rd.ResultCode.Succeeded, result
        result, controller = capture.OpenCapture(rd.ReplayOptions(), None)
        assert result == rd.ResultCode.Succeeded and controller, result
        stage = rd.ShaderStage.Compute
        shaders = {hashlib.sha256((shader_directory/name).read_bytes()).digest():name
                   for name in PROGRAMS if (shader_directory/name).is_file()}
        textures = {str(texture.resourceId):texture for texture in controller.GetTextures()}
        report = dict(frame=controller.GetFrameInfo().frameNumber, programs={})
        for action in walk(controller.GetRootActions()):
            if not action.flags & rd.ActionFlags.Dispatch:
                continue
            controller.SetFrameEvent(action.eventId, True)
            state = controller.GetPipelineState()
            shader = state.GetShaderReflection(stage)
            if not shader:
                continue
            key = shaders.get(hashlib.sha256(bytes(shader.rawBytes)).digest())
            if not key:
                continue
            assert key not in report['programs'], key
            row = dict(event=action.eventId, resources={}, constants=[])
            report['programs'][key] = row
            for index, block in enumerate(shader.constantBlocks):
                buffer = state.GetConstantBlock(stage, index, 0).descriptor
                data = bytes(controller.GetBufferData(buffer.resource, buffer.byteOffset, block.byteSize))
                row['constants'].append(data.hex())
            resource_sets = (
                ('read', state.GetReadOnlyResources(stage), shader.readOnlyResources),
                ('write', state.GetReadWriteResources(stage), shader.readWriteResources),
            )
            for kind, bindings, declarations in resource_sets:
                for binding in bindings:
                    descriptor = binding.descriptor
                    declaration = declarations[binding.access.index]
                    slot = int(declaration.fixedBindNumber)
                    texture = textures.get(str(descriptor.resource))
                    if texture is None:
                        continue
                    resource = dict(name=declaration.name, format=texture.format.Name(),
                                    width=texture.width, height=texture.height, mip=descriptor.firstMip)
                    row['resources'][f'{kind}:{slot}'] = resource
                    if slot in SELECTION[key][kind]:
                        assert descriptor.firstMip == 0, (key, slot, descriptor.firstMip)
                        data = bytes(controller.GetTextureData(texture.resourceId, rd.Subresource(0, 0, 0)))
                        assert data and len(data)%(texture.width*texture.height) == 0
                        name = f'{key}-{kind}-{slot}.bin.zlib'
                        (output/name).write_bytes(zlib.compress(data, 3))
                        resource.update(file=name, sha256=hashlib.sha256(data).hexdigest())
        assert any('trace' in key for key in report['programs']), report
        assert PROGRAMS[-1] in report['programs'], report
        (output/'stages.json').write_text(json.dumps(report, indent=2)+'\n', encoding='utf-8')
        return report
    finally:
        if controller:
            controller.Shutdown()
        capture.Shutdown()
