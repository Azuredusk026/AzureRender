"""Run the actual Player through start, stop, turn, wall, jump and focus input."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import hashlib
import json
import math
from pathlib import Path
import subprocess
import tempfile
from create_third_person_project import create


def run_player(executable, project, root, events, frames, timeout, capture=False, size=(960, 540)):
    root.mkdir(parents=True, exist_ok=True)
    input_path = root / 'input.json'
    input_path.write_text(json.dumps({'schemaVersion': 1, 'actions': events}, indent=2), encoding='utf-8')
    report = root / 'runtime.json'
    command = [str(executable.resolve()), '--project', str(project.resolve()),
               '--width', str(size[0]), '--height', str(size[1]), '--runtime-report', str(report),
               '--game-actions', str(input_path), '--capture-fps', '60']
    if capture:
        command += ['--capture-dir', str(root / 'capture'), '--capture-frames', str(frames)]
    else:
        command += ['--fixed-frame-step', '--smoke-frames', str(frames)]
    info = subprocess.STARTUPINFO()
    info.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    info.wShowWindow = 0
    result = subprocess.run(command, capture_output=True, encoding='utf-8', errors='replace',
                            timeout=timeout, startupinfo=info)
    (root / 'stdout.log').write_text(result.stdout, encoding='utf-8')
    (root / 'stderr.log').write_text(result.stderr, encoding='utf-8')
    assert result.returncode == 0, result.stdout + result.stderr
    assert 'VUID-' not in result.stderr and 'Validation Error' not in result.stderr, result.stderr
    assert 'Allocator after unload: buffers=0 images=0' in result.stdout, result.stdout
    data = json.loads(report.read_text(encoding='utf-8'))
    assert not data['presentationErrors'] and not data['scriptErrors'], data
    assert data['replayedActions'] == len(events), data['replayedActions']
    return data


def hero(frame):
    return next(character for character in frame['characters'] if character['node'] == 'hero')


def check_collision_route(data, spec):
    frames = data['routeFrames']
    assert [frame['frame'] for frame in frames] == list(range(1, spec['frames'] + 1))
    assert data['fixedSteps'] == spec['frames'] - 1
    assert all(not frame['loadError'] and not frame['presentationErrors'] and not frame['scriptErrors']
               for frame in frames)
    positions = [hero(frame)['position'] for frame in frames]
    failures, results = [], {}
    for check in spec['checks']:
        first, last = check['frames']
        samples = frames[first - 1:last]
        assert 0 < first <= last <= len(frames), check
        bounds = {}
        for axis, field in enumerate(('x', 'y', 'z')):
            values = [hero(frame)['position'][axis] for frame in samples]
            bounds[field] = [min(values), max(values)]
        supported = sum(hero(frame)['grounded'] for frame in samples)
        obstructed = sum(frame['cameraObstructed'] for frame in samples)
        boom = [math.dist(frame['camera'], frame['target']) for frame in samples]
        # The report's velocity is Jolt controller input. Positions reflect collision response.
        max_speed = max((60 * math.hypot(positions[i][0] - positions[i - 1][0],
                                         positions[i][2] - positions[i - 1][2])
                         for i in range(max(1, first - 1), last)), default=0.0)
        results[check['name']] = {**bounds, 'grounded': supported, 'cameraObstructed': obstructed,
                                  'boomM': [min(boom), max(boom)], 'maxTravelSpeedMps': max_speed}
        for field, (low, high) in bounds.items():
            if field in check and (low < check[field][0] or high > check[field][1]):
                failures.append(f"{check['name']}: {field} {low:.3f}..{high:.3f} outside {check[field]}")
        if check.get('grounded') and supported != len(samples):
            failures.append(f"{check['name']}: only {supported}/{len(samples)} frames grounded")
        if 'obstructed' in check and obstructed != (len(samples) if check['obstructed'] else 0):
            failures.append(f"{check['name']}: {obstructed}/{len(samples)} obstructed frames")
        if 'maxSpeed' in check and max_speed > check['maxSpeed']:
            failures.append(f"{check['name']}: speed {max_speed:.3f} above {check['maxSpeed']}")
    return results, failures


def run_collision_replay(args):
    root = args.output.resolve()
    spec = json.loads(args.collision_route.read_text(encoding='utf-8'))
    project = args.collision_project.resolve()
    startup = json.loads(project.read_text(encoding='utf-8'))['startupScene']
    level = project.parent / 'assets' / startup.removeprefix('assets:/')
    digest = hashlib.sha256(level.read_bytes()).hexdigest()
    events = spec['actions']
    full = run_player(args.executable, project, root, events, spec['frames'], args.timeout, size=(640, 360))
    assert all(frame['levelReference'] == startup for frame in full['routeFrames']), startup
    results, failures = check_collision_route(full, spec)
    summary = {'levelSHA256': digest, 'frames': spec['frames'], 'actions': len(events),
               'checks': results, 'failures': failures}
    receipt = root / 'summary.json'
    receipt.write_text(json.dumps(summary, indent=2) + '\n', encoding='utf-8')
    assert not failures, '\n'.join(failures)
    count = 30
    initial_events = [action for action in events if action['frame'] < count]
    reopened = run_player(args.executable, project, root / 'cold-reopen', initial_events, count,
                          args.timeout, size=(640, 360))
    assert len(reopened['routeFrames']) == count and reopened['fixedSteps'] == count - 1
    before = full['routeFrames'][:count]
    after = reopened['routeFrames']
    delta = max(math.dist(hero(left)['position'], hero(right)['position']) for left, right in zip(before, after))
    camera_delta = max(math.dist(left['camera'], right['camera']) for left, right in zip(before, after))
    assert delta <= .0001 and camera_delta <= .0001, (delta, camera_delta)
    assert all(hero(left)['grounded'] == hero(right)['grounded'] and left['levelReference'] == right['levelReference']
               for left, right in zip(before, after)), 'Cold reopen changed startup support or level'
    assert hashlib.sha256(level.read_bytes()).hexdigest() == digest, 'Player changed the saved level'
    summary['coldReopen'] = {'frames': count, 'maxPositionDeltaM': delta, 'maxCameraDeltaM': camera_delta}
    receipt.write_text(json.dumps(summary, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(summary), flush=True)


def main():
    parser=argparse.ArgumentParser(__doc__);parser.add_argument('--executable',type=Path,required=True)
    parser.add_argument('--character',type=Path);parser.add_argument('--output',type=Path);parser.add_argument('--capture',action='store_true')
    parser.add_argument('--timeout',type=float,default=300,help='Wall-clock limit for recording, in seconds')
    parser.add_argument('--collision-project', type=Path)
    parser.add_argument('--collision-route', type=Path)
    args=parser.parse_args()
    if args.collision_project or args.collision_route:
        if not (args.collision_project and args.collision_route and args.output):
            parser.error('Collision replay requires --collision-project, --collision-route and --output')
        run_collision_replay(args)
        return
    with tempfile.TemporaryDirectory(prefix='azure_3c_route_') as directory:
        root=args.output.resolve() if args.output else Path(directory);root.mkdir(parents=True,exist_ok=True)
        project=root/'game';create(project,args.character)
        events=[]
        def key(frame,value,down):events.append({'frame':frame,'action':'key','key':value,'down':down})
        key(30,87,True);key(170,87,False);key(200,68,True);key(275,68,False)
        key(290,32,True);key(291,32,False);key(350,65,True)
        events.append({'frame':375,'action':'focus','focused':False});events.append({'frame':400,'action':'focus','focused':True})
        events.append({'frame':410,'action':'camera','x':600,'y':100,'scroll':1})
        key(430,87,True);key(490,87,False)
        data = run_player(args.executable, project/'project.azureproject', root, events, 540, args.timeout, args.capture)
        route=data['routeFrames'];heroes=[hero(frame) for frame in route]
        start=heroes[0]['position'];positions=[h['position'] for h in heroes]
        assert min(p[2] for p in positions)<-3.5,positions[-1]
        assert max(p[0] for p in positions)>1.5,positions[-1]
        assert {'idle','walk'}<={h['state'] for h in heroes}
        assert max(p[1] for p in positions)>start[1]+.8,'Jump did not leave the floor'
        assert all(p[2]>-4.8 and p[0]<3.2 for p in positions),'Character penetrated walls'
        assert any(not r['focused'] for r in route),'Focus loss was not exercised'
        assert heroes[-1]['state']=='idle' and heroes[-1]['grounded'],'Route did not finish at rest'
        summary={'frames':len(route),'actions':len(events),'fixedSteps':data['fixedSteps'],'states':sorted({h['state'] for h in heroes}),
            'finalPosition':positions[-1],'maximumJumpHeight':max(p[1] for p in positions)-start[1],'validationErrors':0}
        (root/'summary.json').write_text(json.dumps(summary,indent=2)+'\n',encoding='utf-8');print(json.dumps(summary))

if __name__=='__main__':main()
