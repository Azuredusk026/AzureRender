"""银蓝色黄尾鱼。局部 +X 朝前、+Y 向上，体长约 42 厘米。"""
import argparse
import hashlib
from pathlib import Path

import numpy as np

from marine_geometry import Model, SEED, X, Y, Z, angles, patch, smooth, unit
from marine_gltf import Gltf


VERSION = "OceanCloudsMesh fusilier 1"
PERIOD = .52
# 脊柱从鳃盖延伸到尾柄。两根胸鳍骨挂在第一节上。
BONES = ((.078, 0., 0.), (.011, 0., 0.), (-.055, 0., 0.),
         (-.115, 0., 0.), (-.158, 0., 0.), (.042, -.013, .034), (.042, -.013, -.034))
PARENTS = (-1, 0, 1, 2, 3, 0, 0)
LABEL = "yellowtail"


def atlas():
    """侧线、覆瓦状鳞片、鳃盖、鳍条和眼球分区。"""
    v, u = (np.indices((512, 512))+.5)/512
    theta = (v-.024)/.64*2*np.pi
    y = np.cos(theta)
    t = (u-.02)/.96
    # 银白色腹侧过渡到钴蓝背部，中间留一条有深色衬边的金色侧线。
    belly = smooth(-.85, .22, y)
    back = smooth(.15, .98, y)
    body = [246, 232, 202]+belly[..., None]*[-129, -46, 11]+back[..., None]*[-99, -108, -83]
    distance = abs(y-.21-.097*np.sin(t*3.2))
    line = 1.-smooth(.086, .16, distance)
    border = 1.-smooth(.155, .23, distance)
    body *= (1.-.33*border[..., None])
    gold = np.array([254, 196, 39])
    body += (gold-body)*(line*smooth(-.02, .07, t)*(1.-smooth(.80, .91, t)))[..., None]
    body += (gold-body)*(1.-smooth(.045, .24, t-.062*y))[..., None]
    row = (v-.024)*91.
    scale = (t*36.+.5*(np.floor(row)%2)+.54*((row%1)-.5)**2)%1
    cover = (1.-smooth(.62,.74,t))*(1.-line)
    rim = np.exp(-180.*(scale-.2)**2)-np.exp(-105.*(scale-.04)**2)
    gill = np.exp(-36000.*(t-.73-.078*y*y)**2)
    lip = np.exp(-1200.*(y+.09)**2)*smooth(.852,.966,t)
    spots = np.exp(-2600.*(t-.655)**2-56.*(y+.13)**2)
    grain = np.random.default_rng(SEED+29).normal(size=u.shape)
    body += (cover*rim*24.+grain*3.-85.*gill-123.*lip-118.*spots)[..., None]
    height = cover*rim*.052-.14*gill-.16*lip
    rough = .34+.062*rim*cover+.034*grain
    metal = .13+.13*cover
    # 淡色的鳍膜向外缘逐渐变成金色，末端包深边。
    rib = .5+.5*np.cos(2*np.pi*(u*42.+v*.17))
    warp = smooth(.708, .94, v)
    fins = [185, 133, 36]+rib[..., None]*[33.,37.,13.]+warp[..., None]*[45.,40.,8.]
    tint = smooth(.34, .40, u)
    silver = [31., 74., 105.]+rib[..., None]*[32.,42.,32.]+warp[...,None]*[54., 84., 66.]
    fins += (silver-fins)*(tint*(1.-.79*smooth(.85,.98,v)))[...,None]
    fins *= (1.-.62*smooth(.931, .96, v))[...,None]
    fin = v>.68
    body[fin], height[fin] = fins[fin], .064*rib[fin]
    rough[fin], metal[fin] = .47, .06
    # 圆形虹膜和瞳孔贴在两侧独立的凸面上。
    eye = (u>.747) & fin
    qx, qy = (u-.87)/.103, (v-.837)/.104
    rad = np.hypot(qx, qy)
    iris = smooth(.47,.52,rad)*(1.-smooth(.75,.82,rad))
    pupil = [7, 17, 27]+iris[..., None]*[179, 150, 65]
    pupil += np.exp(-72.*((qx-.27)**2+(qy-.33)**2))[...,None]*[225,236,225]
    body[eye], height[eye], rough[eye], metal[eye] = pupil[eye], 0., .19, .21
    du = np.roll(height,1,1)-np.roll(height,-1,1)
    dv = np.roll(height,1,0)-np.roll(height,-1,0)
    n = unit(np.stack((du,dv,np.ones_like(du)), axis=2))
    return body, (n+1.)*127.5, np.stack([np.ones_like(rough),rough,metal], axis=2)*255.


def body(m):
    # 半高、半宽分别插值以表现扁圆断面、额头和收细的尾柄。
    profile = np.array([
        (-.164,.010,.007,.003),(-.145,.013,.008,.001),(-.115,.019,.012,-.001),
        (-.092,.027,.016,0.),(-.067,.039,.022,.001),(-.043,.05,.028,.004),
        (-.009,.061,.033,.005),(.028,.066,.036,.004),(.063,.061,.035,.002),
        (.087,.054,.031,.001),(.112,.043,.025,.0),(.135,.032,.019,-.002),
        (.155,.019,.014,-.004),(.167,.013,.01,-.004),(.174,.007,.007,-.005),
        (.177,.001,.001,-.005)])
    x, h, w, center = contour(profile).T
    a = angles(28, True)
    y = center[:,None]+h[:,None]*np.cos(a)
    z = w[:,None]*np.sin(a)
    p = np.stack((np.broadcast_to(x[:,None], y.shape),y,z),axis=2)
    uv = np.stack(np.meshgrid(.024+.64*a/(2*np.pi), .02+.96*(x+.164)/.341), axis=2)
    patch(m, "scales", p, uv[:,:,::-1], closed=True)
    for side in (-1, 1):
        angle = angles(18, True)[None, :]
        r = np.array([.018,.43,.78,1.])[:, None]
        x, y = r*np.cos(angle), r*np.sin(angle)
        p = np.stack([.127+.012*x,.010+.012*y,side*(.022-.006*x+.007*(1.-r*r))], axis=2)
        uv = np.stack([.87+.103*x,.837+.104*y], axis=2)
        patch(m, "scales", p, uv, closed=True, reverse=side>0)


def contour(control):
    """插值鳍缘的端点切线，保持尾叉和背鳍的弧度。"""
    points = np.asarray(control)
    tangent = np.gradient(points, axis=0)
    t = np.arange(3)[:,None]/3.
    pieces = []
    for p,q,a,b in zip(points,points[1:],tangent,tangent[1:]):
        pieces.append(p+(q-p)*t*t*(3.-2.*t)+t*(1.-t)*((1.-t)*a-t*b))
    return np.vstack([*pieces,points[-1]])


def fin(m, name, near, far, ruffle, amber=False):
    """用弯曲的鳍条连接前后缘，沿末端收薄。"""
    v = np.array([0., .31, .63, .91, 1.])[:,None,None]
    if len(near) < 10:
        near, far = contour(near), contour(far)
    u = np.linspace(0., 1., len(near))
    p = np.array(near)[None]*(1.-v)+np.array(far)[None]*v
    p += (np.sin(np.pi*v)*(.65+.35*np.cos(19.*u)[None,:,None]))*ruffle
    uv = np.stack(np.meshgrid((.023 if amber else .408)+u*.305,.71+.248*v.ravel()), axis=2)
    patch(m, name, p, uv)


def model():
    m = Model()
    body(m)
    # 尾鳍中央内凹，两叶在水平方向有少量弯曲。
    t = np.linspace(-1.,1.,21)
    near = np.stack([-.151-.013*t*t,.012*t+.002,.001*t], axis=1)
    far = np.stack([-.194-.052*abs(t)**1.32,.077*t+.003,.003*t*t], axis=1)
    fin(m,"scales",near,far,.006*Z,amber=True)
    fin(m,"scales",[(.074,.053,0.),(.044,.060,0.),(.017,.060,0.),(-.019,.055,0.),
                    (-.044,.047,0.),(-.073,.033,0.),(-.113,.013,0.)],
        [(.066,.062,0.),(.012,.096,0.),(-.016,.084,0.),(-.044,.074,0.),
         (-.068,.061,0.),(-.099,.046,0.),(-.134,.021,0.)], .003*Z)
    fin(m,"scales",[(.004,-.054,0.),(-.032,-.046,0.),(-.066,-.033,0.),(-.108,-.013,0.)],
        [(-.043,-.077,0.),(-.068,-.063,0.),(-.097,-.045,0.),(-.127,-.021,0.)], -.002*Z)
    for side in (-1,1):
        h = np.array([.042,-.013,side*.034])
        t = np.linspace(0.,1.,12)
        start = h+np.stack([-.007*t,.012-.018*t,-side*.004*t],1)
        end = h+np.stack([-.095+.056*t**1.35,.019-.046*t,side*(.034+.009*np.sin(t*np.pi))],1)
        fin(m,"port" if side==1 else "starboard",start,end,side*.005*Z)
        fin(m,"scales",[(.05,-.032,side*.012),(.031,-.039,side*.012),(.01,-.043,side*.009)],
            [(.003,-.078,side*.033),(-.007,-.074,side*.028),(-.023,-.069,side*.021)], side*.003*Z)
    return m


def skin(label, p):
    joints = np.zeros((len(p), 4), dtype=np.uint16)
    weights = np.zeros((len(p), 4))
    if label == "scales":
        # 相邻两个椎节平滑混合，头部保持刚性。
        spine = np.array(BONES[:5])[:, 0]
        k = np.clip(np.searchsorted(-spine, -p[:,0]),1,4)
        blend = smooth(0., 1., (p[:,0]-spine[k-1])/(spine[k]-spine[k-1]))
        joints[:,0], joints[:,1] = k-1, k
        weights[:,0], weights[:,1] = 1.-blend, blend
    else:
        joints[:,1] = 5 if label == "port" else 6
        weights[:,1] = smooth(.002,.029,abs(p[:,2])-.034)
        weights[:,0] = 1.-weights[:,1]
    return joints, weights


def skeleton(mesh):
    times = np.linspace(0., PERIOD, 25)
    tracks = []
    for i in range(len(BONES)):
        # 一个波沿鱼身向后传播。胸鳍以相反的轴向拍动。
        axis = Y if i < 5 else X
        amplitude = (.043,.086,.164,.264,.36,.26,-.26)[i]
        phase = (1.21,.69,-.16,-.94,-1.79,.48,.48)[i]
        a = .5*amplitude*np.sin(times*(2*np.pi/PERIOD)+phase)
        tracks.append(np.column_stack((np.sin(a)[:,None]*axis, np.cos(a))))
    mesh.rig("cruise", BONES, PARENTS, times, tracks)


def encode():
    mesh = Gltf(LABEL, VERSION)
    skeleton(mesh)
    values = []
    first = 0
    for name, p, n, uv, f in model().batches():
        values.append((p, n, uv, f+first, *skin(name,p)))
        first += len(p)
    p,n,uv,f,joints,weights = [np.concatenate(seq) for seq in zip(*values)]
    material = dict(name=LABEL,pbrMetallicRoughness={},doubleSided=True)
    mesh.primitive(p,n,uv,f,material,maps=atlas(),skin=(joints,weights))
    return mesh.encode()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output",type=Path,required=True,help="黄尾鱼模型路径")
    output = parser.parse_args().output
    payload = encode()
    if output.exists() and output.read_bytes() != payload:
        raise FileExistsError(f"请指定新的输出文件，保留已有文件 {output}")
    if not output.exists():
        with output.open("xb") as handle:
            handle.write(payload)
    print(output.name,len(payload),hashlib.sha256(payload).hexdigest())
