"""Measure reflection hit, footprint and roughness against captured Player stages."""
import argparse
import hashlib
import json
from pathlib import Path
import sys
import zlib

import numpy as np

TOOLS = str(Path(__file__).resolve().parents[1])
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)
from fixtures import reflection_camera as fixture

PROJECTED = 'projected_reflection_trace.comp.spv'
PREPARE = 'projected_reflection_prepare.comp.spv'
FILTER = 'reflection_spatial_filter.comp.spv'


def attachment(directory, row, binding, dtype, components=1):
    desc = row['resources'][binding]
    data = zlib.decompress((directory/desc['file']).read_bytes())
    assert hashlib.sha256(data).hexdigest() == desc['sha256'], (directory, binding)
    return np.frombuffer(data, dtype=dtype).reshape(desc['height'],desc['width'],components)


def unpack_unsigned_float(bits, mantissa_size):
    exponent = bits >> mantissa_size
    mantissa = (bits & ((1 << mantissa_size)-1))/(1 << mantissa_size)
    assert not (exponent == 31).any()
    return np.ldexp(np.where(exponent == 0,mantissa,1+mantissa),np.maximum(exponent,1).astype(int)-15)


def read_projected(directory):
    report = json.loads((directory/'stages.json').read_bytes())['programs']
    trace = report[PROJECTED]
    frame = np.frombuffer(bytes.fromhex(trace['constants'][0]),dtype='<f4').reshape(30,4)
    prep = report[PREPARE]
    confidence = attachment(directory,trace,'write:11','u1')[...,0]/255
    packed_color = attachment(directory,trace,'write:9','<u4')[...,0]
    red = unpack_unsigned_float(packed_color & 2047,6)
    green = unpack_unsigned_float((packed_color >> 11) & 2047,6)
    blue = unpack_unsigned_float(packed_color >> 22,5)
    footprint = attachment(directory,trace,'write:10','<u2',2)/65535*frame[29,1]
    normal_roughness = attachment(directory,prep,'write:2','<f4',4)
    eligibility = attachment(directory,prep,'write:4','u1')[...,0]/255
    current_depth = attachment(directory,trace,'read:4','<f4')[...,0]
    prior_depth = attachment(directory,trace,'read:3','<f4')[...,0]
    final = attachment(directory,report[FILTER],'write:4','<f4',4)
    mask = (confidence > 0) & (red > .10) & (red > 2*np.maximum(green,blue))
    return dict(frame=frame, target=mask, confidence=confidence, footprint=footprint, filtered=final,
                roughness=normal_roughness[...,2], eligibility=eligibility, currentDepth=current_depth,
                priorDepth=prior_depth)


def mean(array):
    return float(np.mean(array)) if array.size else None


def measure(scene, moving, fixed):
    a,b = moving['frame'],fixed['frame']
    assert np.allclose(a[22,:3], b[22,:3], atol=2e-5), (scene,a[22,:3], b[22,:3])
    assert a[26,0] == b[26,0], (scene,a[26],b[26])
    assert a[27,2] == b[27,2] == 0, (a[27],b[27])
    # Reconstructing a static camera from a captured direction can round its Euler angle.
    current, reference = moving['currentDepth'], fixed['currentDepth']
    assert np.array_equal(current>0,reference>0), scene
    depth_delta = np.abs(current-reference)
    assert np.all(depth_delta<=8*np.spacing(np.maximum(current,reference))), scene
    assert np.array_equal(moving['roughness'],fixed['roughness']), scene
    height,width = moving['confidence'].shape
    forward = -a[:3,2].astype(float)
    assert np.allclose(forward,-b[:3,2],atol=2e-5), scene
    masks = fixture.oracle(scene,a[22,:3],width,height,forward=forward)
    rows = []
    for roughness,mask in zip(fixture.ROUGHNESS,masks):
        assert mask.any(), (scene,roughness)
        raw_a = moving['target'][mask]
        raw_b = fixed['target'][mask]
        common = mask & moving['target'] & fixed['target']
        footprint = moving['footprint'][common]-fixed['footprint'][common]
        rows.append(dict(roughness=roughness,pixels=int(mask.sum()),
            sampledRoughnessRange=[float(moving['roughness'][mask].min()),float(moving['roughness'][mask].max())],
            eligible=int(np.count_nonzero(moving['eligibility'][mask])),
            motionOnly=int((raw_a & ~raw_b).sum()),fixedOnly=int((raw_b & ~raw_a).sum()),
            motionHits=int(raw_a.sum()),fixedHits=int(raw_b.sum()),
            motionConfidenceMean=mean(moving['confidence'][mask]),fixedConfidenceMean=mean(fixed['confidence'][mask]),
            motionFilteredConfidenceMean=mean(moving['filtered'][...,3][mask]),
            fixedFilteredConfidenceMean=mean(fixed['filtered'][...,3][mask]),
            motionFootprintLodMean=mean(moving['footprint'][...,1][common]),
            fixedFootprintLodMean=mean(fixed['footprint'][...,1][common]),
            commonHitFootprintLodMeanAbsoluteDifference=mean(np.abs(footprint[...,1])),
            commonHitFootprintLodMaxAbsoluteDifference=float(np.abs(footprint[...,1]).max()) if footprint.size else None))
    return dict(camera=a[22,:3].tolist(), forward=forward.tolist(), jitterSeed=float(a[26,0]),
                maximumCurrentDepthDifference=float(depth_delta.max()),
                previousDepthChangedPixels=int((moving['priorDepth']!=fixed['priorDepth']).sum()),
                bands=rows)


def packed_signal(value):
    red = unpack_unsigned_float(value & 2047,6)
    green = unpack_unsigned_float((value >> 11) & 2047,6)
    blue = unpack_unsigned_float(value >> 22,5)
    return (red>.01) & (red>2*np.maximum(green,blue))


def read_linear(directory, scene):
    report = json.loads((directory/'stages.json').read_bytes())['programs']
    trace = report['reflection_trace_packed.comp.spv']
    temporal = report['reflection_temporal_packed.comp.spv']
    filtering = report[FILTER]
    trace_constants = np.frombuffer(bytes.fromhex(trace['constants'][0]),dtype='<f4').reshape(12,4)
    filter_constants = np.frombuffer(bytes.fromhex(filtering['constants'][0]),dtype='<f4').reshape(4,4)
    camera = trace_constants[4,:3]
    forward = trace_constants[7,:3].astype(float)
    depth = attachment(directory,trace,'read:0','<f4',4)[1::2,1::2]
    raw_color = attachment(directory,trace,'write:2','<u4')[...,0]
    raw_confidence = attachment(directory,trace,'write:3','u1')[...,0]
    history_color = attachment(directory,temporal,'write:6','<u4')[...,0]
    history_confidence = attachment(directory,temporal,'write:7','u1')[...,0]
    pyramid_base = attachment(directory,filtering,'read:6','u1')[...,0]
    filtered = attachment(directory,filtering,'write:4','<f4',4)
    found = fixture.oracle(scene,camera,*raw_confidence.shape[::-1],forward=forward)
    assert np.array_equal(history_confidence,pyramid_base), scene
    assert filter_constants[3,1] == 3, filter_constants[3]
    inspected = found[-1]
    assert inspected.any()
    values = depth[...,3][inspected]
    assert (values > trace_constants[10,1]).all()
    filtered_red = ((filtered[...,0]>.01)
                    & (filtered[...,0]>2*np.maximum(filtered[...,1],filtered[...,2])))
    return dict(camera=camera.tolist(), forward=forward.tolist(), samples=int(inspected.sum()),
                roughnessRange=[float(values.min()),float(values.max())],
                traceRoughnessLimit=float(trace_constants[10,1]),
                filterRoughnessLimit=float(filter_constants[3,3]),
                rawTraceConfidence=int(np.count_nonzero(raw_confidence[inspected])),
                rawTraceSignal=int(np.count_nonzero(packed_signal(raw_color)[inspected])),
                afterTemporalConfidence=int(np.count_nonzero(history_confidence[inspected])),
                afterTemporalSignal=int(np.count_nonzero(packed_signal(history_color)[inspected])),
                spatialConfidence=int(np.count_nonzero(filtered[...,3][inspected])),
                spatialSignal=int(np.count_nonzero((filtered_red & (filtered[...,3]>0))[inspected])),
                spatialMaximumAbsRgba=float(np.abs(filtered[inspected]).max()),
                filterLod=[float(values.min()*filter_constants[0,2]),float(values.max()*filter_constants[0,2])])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stages', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--require-linear-cutoff', action='store_true',
                        help='Require zero filtered color and confidence above the linear trace limit')
    args = parser.parse_args()
    raw = args.stages
    evidence = {}
    for scene in fixture.LAYOUTS:
        projected = raw/scene/'projected'
        linear = raw/scene/'linear'
        result = measure(scene,read_projected(projected/'motion'),read_projected(projected/'fixed-5'))
        result['linear'] = {kind:read_linear(linear/kind,scene) for kind in ('motion','fixed-5')}
        assert all(np.allclose(row['camera'], result['camera'], atol=2e-5)
                   and np.allclose(row['forward'], result['forward'], atol=2e-5)
                   for row in result['linear'].values()), scene
        evidence[scene] = result
    args.output.write_text(json.dumps(evidence, indent=2)+'\n', encoding='utf-8')
    for scene,report in evidence.items():
        print(scene, sum(row['motionHits'] for row in report['bands']),
              report['linear']['motion']['spatialSignal'])
    if args.require_linear_cutoff:
        leaking = [(scene, take, row['spatialConfidence'], row['spatialMaximumAbsRgba'])
                   for scene, report in evidence.items() for take, row in report['linear'].items()
                   if row['spatialMaximumAbsRgba'] != 0.
                   or row['filterRoughnessLimit'] != row['traceRoughnessLimit']]
        if leaking:
            parser.exit(1, f'Linear reflection escaped the receiver roughness limit: {leaking}\n')


if __name__ == '__main__':
    main()
