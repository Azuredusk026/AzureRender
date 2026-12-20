"""记录验证模式与普通渲染之间的原始像素差，保留失败帧。"""
import hashlib
from audit import check, read, viewport
from evidence import metadata, validation
from validation_control import sequence, ORDERS

CASES = {"valid":"repeat",**{"validate-"+k:k for k in ORDERS}}
SAMPLES = [22,26,30,33]


def digest(pixels):
    return hashlib.sha256(pixels.tobytes()).hexdigest()


def compare(root,case):
    import numpy as np
    order = CASES[case]
    folder = root/case
    report = metadata(folder)
    study,box,image,_ = viewport(folder)
    normal,view,reference,_ = viewport(root/"images")
    _,third,matrix,_ = viewport(root/"matrix")
    check(box==view==third and report["mode"]=="validate","Unexpected comparison area")
    actions = read(folder/"actions.json")
    check(actions==sequence(order),"Unexpected action sequence")
    draws = [32,0,0]
    for n in ORDERS[order][:2]:
        draws[n] += 4
    check(study["lightingDraws"]==draws and study["recordedFrames"]==normal["recordedFrames"]==40,
          "Lighting draw sequence")
    # Use the frozen shot's own depth and normals to locate changes. Never mask them from the count.
    depth,normals = matrix(27),matrix(15)
    background = (depth==0).all(axis=2) & (normals==normals[0,0]).all(axis=2)
    reference_hashes = []
    frames = []
    for i in range(40):
        actual,expected = image(i),reference(i)
        reference_hashes.append(digest(expected))
        yy,xx = np.where((actual!=expected).any(axis=2))
        mask = 20 <= i <= 33
        example = [dict(x=int(x),y=int(y),reference=expected[y,x].tolist(),actual=actual[y,x].tolist())
                   for x,y in zip(xx[:32],yy[:32])]
        maximum = int(np.abs(actual[yy,xx].astype(np.int16)-expected[yy,xx]).max()) if len(xx) else 0
        frames.append(dict(frame=i,sha256=digest(actual),changed=len(xx),maxChannelError=maximum,
                      outsideBackground=int((~background[yy,xx]).sum()) if mask else None,examples=example))
    return dict(order=order,run=report,validation=validation(folder),actions=actions,lighting=draws,viewport=box,
                depth=digest(depth),normals=digest(normals),backgroundNormal=normals[0,0].tolist(),
                reference=reference_hashes,frames=frames)


def assess(data,identity,matrix):
    check(set(data)==set(CASES),"Missing validation control")
    results = {}
    for name,order in CASES.items():
        record = data[name]
        run = record["run"]
        check(run["mode"]=="validate" and run["exitCode"]==0 and record["order"]==order and record["actions"]==sequence(order) and
              all(run[k]==identity[k] for k in ("editorSha256","bundleSha256","settingsSha256","inputsSha256",
                                                 "studySha256","levels")), "Control identity or actions")
        check(record["reference"]==data["valid"]["reference"] and
              record["depth"]==matrix["cases"][4]["sha256"] and record["normals"]==matrix["cases"][2]["sha256"],
              "Reference image drift")
        draws = [32,0,0]
        for n in ORDERS[order][:2]:
            draws[n] += 4
        check(record["lighting"]==draws, "Lighting count")
        log = record["validation"]
        check(log["synchronization"] and not log["errors"] and not log["warnings"],"Control validation")
        frames = record["frames"]
        check([f["frame"] for f in frames]==list(range(40)),"Frame coverage")
        for f in frames:
            check((f["changed"]==0)==(f["sha256"]==record["reference"][f["frame"]]) and
                  len(f["examples"])==min(f["changed"],32) and
                  (f["changed"]==0)==(f["maxChannelError"]==0),"Pixel count or digest")
            if f["changed"]<=32:
                errors=[abs(x-y) for p in f["examples"] for x,y in zip(p["actual"],p["reference"],strict=True)]
                check(max(errors,default=0)==f["maxChannelError"],"Channel delta")
        results[name] = dict(frames=[f["frame"] for f in frames if f["changed"]],
                             peak=max(f["changed"] for f in frames),
                             maxChannelError=max(f["maxChannelError"] for f in frames),
                             pathErrors=[frames[i]["changed"] for i in SAMPLES],
                             perShotMaxOutside=max(f["outsideBackground"] for f in frames[20:34]))
    return results
