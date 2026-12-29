"""Observe reflection history at analytic occlusion changes in original Player scenes."""
import argparse
import json
from pathlib import Path
import re
import subprocess

import numpy as np
from PIL import Image

import test_reflection_camera_motion_gpu as mirror
import test_screen_space_reflections_gpu as lab


BLUE = (.02, .05, .8)
HALF_WIDTH = .54
HALF_HEIGHT = .34
DEPTH_OFFSET = .28
START = .13
TRAVEL = 1.65
MOVE_START = 3
MOVE_END = 7
GEOMETRY_MARGIN = .035
COLOR_THRESHOLD = .005
REVEAL_FRAMES = tuple(range(4, mirror.FRAMES))


def local(layout, values):
    points = np.asarray(values, dtype=float)
    if layout == 'wall':
        points = points[..., [1, 0, 2]].copy()
        points[..., 0] *= -1
    return points


def center_x(frame):
    # The 60 Hz simulation interpolates one tick earlier than the 24 Hz capture.
    sampled_frame = max(frame-mirror.FPS/60,0)
    blend = np.clip((sampled_frame-MOVE_START)/(MOVE_END-MOVE_START),0,1)
    return START+TRAVEL*blend


def receiver_points(layout, camera, direction, width=lab.WIDTH, height=lab.HEIGHT):
    forward, right, up = mirror.basis(layout,np.asarray(direction))
    y,x = np.indices((height,width),dtype=float)
    focal = height/(2*np.tan(lab.FOV/2))
    ray = forward+((x+.5-width/2)/focal)[...,None]*right-((y+.5-height/2)/focal)[...,None]*up
    origin = local(layout,camera)
    ray = local(layout,ray)
    with np.errstate(divide='ignore',invalid='ignore'):
        distance = -origin[1]/ray[...,1]
        points = origin+distance[...,None]*ray
    valid = (distance>0)&(abs(points[...,0])<3.9)&(abs(points[...,2])<3.9)
    for edge in mirror.EDGES[1:-1]:
        valid &= abs(points[...,0]-edge)>GEOMETRY_MARGIN
    points[~valid] = 0
    return points,valid


def reflected_contacts(layout, points, camera):
    data = mirror.LAYOUTS[layout]
    direction = (points-local(layout,camera))*[1,-1,1]
    with np.errstate(divide='ignore',invalid='ignore'):
        t_red = (data['depth']-points[...,2])/direction[...,2]
        t_blue = (data['depth']+DEPTH_OFFSET-points[...,2])/direction[...,2]
        red = points+t_red[...,None]*direction
        blue = points+t_blue[...,None]*direction
    red_inner = ((t_red>0)&(abs(red[...,0])<data['half_width']-.09)
                 &(abs(red[...,1]-data['height'])<data['half_height']-.07))
    return red_inner,blue,(t_blue>0)&(t_blue<t_red)


def samples(layout, cameras, directions, frame, width=lab.WIDTH, height=lab.HEIGHT):
    """Classify reveal age by reusing the current receiver's 3D position in earlier cameras."""
    data = mirror.LAYOUTS[layout]
    points, valid = receiver_points(layout,cameras[frame],directions[frame],width,height)
    target, blue, in_front = reflected_contacts(layout,points,cameras[frame])
    y_distance = abs(blue[...,1]-data['height'])
    current_blue = ((abs(blue[...,0]-center_x(frame))<HALF_WIDTH-GEOMETRY_MARGIN)
                    &(y_distance<HALF_HEIGHT-GEOMETRY_MARGIN)&in_front)
    clear = ((abs(blue[...,0]-center_x(frame))>HALF_WIDTH+GEOMETRY_MARGIN)
             |(y_distance>HALF_HEIGHT+GEOMETRY_MARGIN)|~in_front)
    eligible = valid&target&clear&(points[...,0]<mirror.EDGES[-2]-GEOMETRY_MARGIN)
    ages = np.zeros(eligible.shape,dtype=np.int8)
    for previous in range(frame-1,-1,-1):
        old_target, old_blue, old_in_front = reflected_contacts(layout,points,cameras[previous])
        blocked = ((abs(old_blue[...,0]-center_x(previous))<HALF_WIDTH-GEOMETRY_MARGIN)
                   &(abs(old_blue[...,1]-data['height'])<HALF_HEIGHT-GEOMETRY_MARGIN)&old_in_front)
        ages[eligible&old_target&blocked&(ages==0)] = frame-previous
    return ages,valid&target&current_blue,eligible&(ages==0)


def setup(root, layout, rotate, algorithm):
    pose = None if rotate else mirror.position(layout,0)
    project = mirror.setup(root,layout,algorithm,pose,rotate=rotate)
    assets = root/'assets'
    path = assets/'scene.azurelevel'
    level = json.loads(path.read_bytes())
    data = mirror.LAYOUTS[layout]
    beta = data['height']
    depth = data['depth']+DEPTH_OFFSET
    corners = [[-HALF_WIDTH,beta-HALF_HEIGHT,depth],[HALF_WIDTH,beta-HALF_HEIGHT,depth],
               [HALF_WIDTH,beta+HALF_HEIGHT,depth],[-HALF_WIDTH,beta+HALF_HEIGHT,depth]]
    material = dict(emissiveFactor=BLUE,pbrMetallicRoughness=dict(
        baseColorFactor=[0,0,0,1],metallicFactor=0,roughnessFactor=1))
    lab.gltf(assets/'moving-occluder.gltf',mirror.world(layout,corners),[0,0,1],material)
    level['resources'].append(dict(id='moving-occluder',asset='assets:/moving-occluder.gltf'))
    level['nodes'].append(dict(id='moving-occluder',resourceId='moving-occluder',components={
        'azure.transform':lab.component('azure.transform',dict(translation=mirror.world(layout,[START,0,0]).tolist())),
        'azure.script':lab.component('azure.script',dict(asset='assets:/occluder.lua',enabled=True))}))
    direction = mirror.world(layout,[1.,0.,0.])
    xyz = ','.join(f'{axis}*x' for axis in direction)
    (assets/'occluder.lua').write_text(
        'function init() self.elapsed=0 end\nfunction update(dt)\nself.elapsed=self.elapsed+dt\n'
        f'local t=math.max(0,math.min(1,(self.elapsed*{mirror.FPS}-{MOVE_START})/{MOVE_END-MOVE_START}))\n'
        f"local x={START}+{TRAVEL}*t\nself:set('azure.transform','translation',{{{xyz}}})\nend\n",
        encoding='utf-8')
    lab.write_json(path,level)
    return project


def capture(player, root, layout, rotate, variant, resources, reuse=False, *, setup_fixture=setup, active_scripts=None):
    algorithm = variant.removesuffix('-current') if variant!='beauty' else 'off'
    replay = root/'camera-actions.json'
    project = root/'project.azureproject'
    command = [str(player),'--project',str(project),'--width',str(lab.WIDTH),'--height',str(lab.HEIGHT),
        '--capture-dir',str(root/'frames'),'--capture-frames',str(mirror.FRAMES),
        '--capture-fps',str(mirror.FPS),'--fixed-frame-step','--qa-camera','scene','--qa-light','scene',
        '--qa-isolation','beauty' if variant=='beauty' else 'reflection','--resource-root',str(resources),
        '--game-actions',str(replay),'--runtime-report',str(root/'runtime.json')]
    if reuse:
        assert json.loads((root/'command.json').read_bytes())==command,root
    else:
        setup_fixture(root,layout,rotate,algorithm)
        lab.write_json(replay,dict(schemaVersion=1,actions=[]))
        lab.write_json(root/'command.json',command)
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = 0
        with (root/'player.log').open('wb') as log:
            subprocess.run(command,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=90,startupinfo=startup)
    manifest = json.loads((root/'frames/capture_manifest.json').read_bytes())
    state = json.loads((root/'runtime.json').read_bytes())
    assert not state['scriptErrors'] and not state['presentationErrors'],root
    if active_scripts is None:
        active_scripts = 1 + int(rotate)
    assert state['activeScripts']==active_scripts,root
    log = (root/'player.log').read_text(encoding='utf-8',errors='replace')
    assert not re.search(r'VUID-|Validation (?:Error|Warning)|\[error\]',log,re.I),root
    assert 'Allocator after unload: buffers=0 images=0' in log,root
    assert manifest['antiAliasing']==0 and (manifest['sceneRenderWidth'],manifest['sceneRenderHeight'])==(lab.WIDTH,lab.HEIGHT)
    if algorithm!='off':
        assert manifest['screenReflectionAlgorithm']==algorithm and manifest['screenReflectionComputeActive']
        assert manifest['screenReflectionHistoryInputSubmission']==mirror.FRAMES-1
    route = state['routeFrames']
    assert [row['frame'] for row in route]==list(range(1,mirror.FRAMES+1)),root
    camera = np.asarray([entry['camera'] for entry in route])
    directions = np.asarray([entry['target'] for entry in route])-camera
    assert np.allclose(camera,mirror.position(layout,0),atol=2e-5),root
    expected = np.array([mirror.direction(layout,frame,rotate) for frame in range(mirror.FRAMES)])
    one_step = np.deg2rad(abs(mirror.LAYOUTS[layout]['turn']))*mirror.FPS/(5*60) if rotate else 0
    assert np.linalg.norm(directions-expected,axis=1).max()<=one_step+2e-5,root
    paths = sorted((root/'frames').glob('frame_*.png'))
    assert len(paths)==mirror.FRAMES,root
    return np.array([np.asarray(Image.open(path).convert('RGB')) for path in paths]),camera,directions


def blue_strength(value):
    return value[...,2]-.5*(np.maximum(value[...,0],0)+np.maximum(value[...,1],0))


def measure(layout, takes, cameras, directions):
    data = mirror.LAYOUTS[layout]
    off = lab.linear(takes['off'])
    linear_images = {name:lab.linear(value)-off for name,value in takes.items() if name not in ('beauty','off')}
    rows = []
    witness = []
    for frame in range(mirror.FRAMES):
        x,y,z = center_x(frame),data['height'],data['depth']+DEPTH_OFFSET
        corners = [[x-HALF_WIDTH,y-HALF_HEIGHT,z],[x+HALF_WIDTH,y-HALF_HEIGHT,z],
                   [x+HALF_WIDTH,y+HALF_HEIGHT,z],[x-HALF_WIDTH,y+HALF_HEIGHT,z]]
        polygon = mirror.project(layout,corners,cameras[frame],directions[frame])
        expected = lab.polygon_mask(polygon)
        beauty = takes['beauty'][frame].astype(float)
        is_blue = (beauty[...,2]>30)&(beauty[...,2]>1.5*np.maximum(beauty[...,0],beauty[...,1]))
        assert is_blue.sum()>25,(layout,frame,'blue blocker is missing')
        overlap = (is_blue&expected).sum()/(is_blue|expected).sum()
        assert overlap>.90,(layout,frame,'blue blocker differs from clipped polygon',overlap)
        witness.append(float(overlap))
        if frame not in REVEAL_FRAMES:
            continue
        ages,blocked,steady = samples(layout,cameras,directions,frame)
        control = linear_images['linear-current'][frame]
        current_red = lab.red_signal(takes['linear-current'][frame],takes['off'][frame])
        eligible = (current_red>COLOR_THRESHOLD)&(blue_strength(control)<COLOR_THRESHOLD)
        for age in range(1,frame+1):
            geometric = ages==age
            selected = geometric&eligible
            if not selected.any():
                continue
            row = dict(frame=frame,age=age,geometric=int(geometric.sum()),currentRed=int(selected.sum()),
                       stillBlocked=int(blocked.sum()),alwaysClear=int(steady.sum()),paths={})
            for name,value in linear_images.items():
                color = value[frame]
                blue = blue_strength(color)[selected]
                red = lab.red_signal(takes[name][frame],takes['off'][frame])[selected]
                delta = (color-control)[selected]
                row['paths'][name] = dict(bluePixels=int((blue>COLOR_THRESHOLD).sum()),
                    blueExcessPixels=int((blue_strength(delta)>COLOR_THRESHOLD).sum()),
                    missingRedPixels=int((red<=COLOR_THRESHOLD).sum()),
                    maximumBlueExcess=float(blue_strength(delta).max()))
            rows.append(row)
    assert sum(row['currentRed'] for row in rows if row['age']==1)>20,(layout,'insufficient newly revealed samples')
    return dict(camera=cameras.tolist(),directions=directions.tolist(),minimumBlockerSilhouetteIoU=min(witness),reveal=rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--player',type=Path,required=True)
    parser.add_argument('--resources',type=Path,required=True)
    parser.add_argument('--current-resources',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--require-clean-history',action='store_true')
    mode=parser.add_mutually_exclusive_group()
    mode.add_argument('--measure-existing',action='store_true')
    mode.add_argument('--resume',action='store_true')
    args = parser.parse_args()
    report = dict(playerSha256=lab.sha(args.player),resolution=[lab.WIDTH,lab.HEIGHT],fps=mirror.FPS,
                  threshold=COLOR_THRESHOLD,routes={})
    for name in ('fixed','rotation'):
        report['routes'][name] = {}
        for layout in mirror.LAYOUTS:
            variants = ('off','beauty','linear','linear-current','projected')
            values = {}
            for variant in variants:
                target = args.output/name/layout/variant
                resources = args.current_resources if variant.endswith('-current') else args.resources
                reuse = args.measure_existing or (args.resume and (target/'runtime.json').is_file())
                values[variant] = capture(args.player,target,layout,name=='rotation',variant,resources,reuse)
            _,camera,directions = values['off']
            assert all(np.array_equal(camera,p) and np.array_equal(directions,d) for _,p,d in values.values())
            report['routes'][name][layout] = measure(layout,{variant:take[0] for variant,take in values.items()},camera,directions)
            lab.write_json(args.output/'summary.json',report)
            print(name,layout,len(report['routes'][name][layout]['reveal']),flush=True)
    if args.require_clean_history:
        leaks = [(route,scene,path,row['frame'],row['age'],row['paths'][path]['bluePixels'])
                 for route, scenes in report['routes'].items() for scene,data in scenes.items()
                 for row in data['reveal'] for path in ('linear','projected')
                 if row['paths'][path]['bluePixels']]
        if leaks:
            parser.exit(1,f'Blue reflection on newly visible red receiver paths: {leaks}\n')


if __name__=='__main__':
    main()
