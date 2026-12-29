"""固定步长回放的键盘、指针和截图时间线。仅依赖 Python 标准库。"""
import math


ROUTES = {
    "mesh": ["hide", "roots"],
    "low": ["hide","density","density"],
    "default": ["hide"],
    "high": ["hide", "density"],
    "portrait": ["hide", "portrait"],
    "ear": ["hide", "macro", "gust"],
    "interactive": ["spin", "gust"],
    "dense-ear": ["hide","density","macro","gust"],
    "dense-stroke": ["density","portrait","gust"],
    "tour": ["play"],
    "session": [],
}
ROUND = 2400
SESSION = (
    (0, "play"), (1464, "reset"), (1470, "density"), (1482, "portrait"),
    (1550, "gust"), (1570, "coat"), (1590, "macro"), (1668, "guides"),
    (1760, "release"), (1810, "tail"), (1870, "spin"), (1980, "density"),
    (2040, "roots"), (2074, "base"), (2096, "matte"), (2120, "tangent"),
    (2144, "release"), (2190, "wipe"), (2370, "reset"),
)


def schedule(mode, warmup):
    if mode == "session":
        return [(warmup + lap * ROUND + tick, key) for lap in range(3) for tick, key in SESSION]
    return [(warmup if mode == "tour" else 2 + i * 3, key) for i, key in enumerate(ROUTES[mode])]


def script(shots, pointer, width, height):
    steps = []
    # Each ValidationService pump processes one step. A wait and its associated
    # input or screenshot need distinct frames, including the last pointer-up.
    frames = sorted(set(shots) | set(pointer))
    if len(frames) != len(shots)+len(pointer) or any(b-a < 2 for a,b in zip(frames,frames[1:])):
        raise ValueError("截图和指针事件之间须留出等待帧")
    for frame in frames:
        steps.append(dict(op="wait-until", name="engine.frameCount", equals=frame-1, timeoutMs=45000))
        if frame in shots:
            steps.append(dict(op="screenshot",label=shots[frame]))
        else:
            event = dict(pointer[frame])
            if event["action"] == "pointer":
                event.update(x=round(width*event["x"]), y=round(height*event["y"]))
            steps.append(dict(op="input",domain="game-ui",event=event))
    steps.append(dict(op="assert",name="engine.screenshots",equals=len(shots)))
    return dict(schemaVersion=1,steps=steps)


def strokes(start, end):
    # Three passes across the forehead, with releases in between. Use game-ui pointer input
    # so the same hit test, gesture state and face animation run as in the playable demo.
    events={}
    for cycle in range(3):
        a=start+(end-start)*cycle//3
        b=start+(end-start)*(cycle+1)//3
        # Keep the final pointer-up on the same three-frame cadence as the moves.
        length=3*max(2,math.ceil((b-a)*.74/3))
        for i in range(0,length,3):
            t=i/length
            u=t if cycle%2==0 else 1-t
            events[a+i]=dict(action="pointer",x=.32+.33*u,y=.34-.1*math.sin(math.pi*u),down=True)
        events[a+length]=dict(action="pointer",x=.65 if cycle%2==0 else .32,y=.34,down=False)
    return script({},events,1920,1080)
