"""以岩石三角面为附着基准生成礁区生物。"""
import numpy as np

from marine_gltf import Gltf
from marine_geometry import Model, SEED, X, Y, Z, angles, axes, patch, smooth, surface, unit
from reef_bed import STARS, benthic_maps, meadow_sites, reef_height, sand_surface


# 每个图带沿生长方向排列根部、主体和生长缘的颜色。
TINTS = (
    ((25, 56, 47), (115, 186, 38), (245, 241, 88)),    # 黄绿色带藻
    ((13, 62, 77), (31, 171, 112), (153, 247, 152)),    # 鳗草
    ((178, 35, 54), (255, 92, 49), (255, 222, 97)),     # 橙红叶片珊瑚
    ((119, 29, 92), (251, 74, 135), (255, 203, 204)),  # 品红叶片珊瑚
    ((166, 63, 21), (255, 163, 9), (255, 244, 129)),    # 金色管海绵
    ((190, 44, 67), (255, 116, 92), (255, 230, 172)),   # 鹿角珊瑚
    ((73, 43, 131), (179, 126, 236), (255, 210, 244)),
    ((122, 31, 49), (247, 64, 68), (255, 160, 86)),     # 柳珊瑚
    ((22, 74, 143), (28, 201, 209), (175, 255, 227)),   # 枝状珊瑚
    ((157, 39, 15), (255, 121, 16), (255, 224, 72)),    # 金色海扇
    ((144, 24, 64), (244, 58, 98), (255, 176, 115)),    # 桃红管海绵
    ((171, 38, 31), (255, 79, 20), (255, 141, 62)),     # 海星
)


BANDS = len(TINTS)+4


def brain_pattern(size=512):
    """在闭合纹理上反复筛选固定波长，得到宽度接近的分叉骨沟。"""
    rng = np.random.default_rng(SEED+41)
    x = np.fft.fftfreq(size)
    f = np.hypot(x[None, :size//2+1], x[:, None])
    ring = np.exp(-.5*((f-1./9.85)*24.)**2)
    field = rng.normal(size=(size, size))
    for _ in range(32):
        value = np.fft.irfft2(np.fft.rfft2(field)*ring)
        field = np.tanh(value*2.63)
    # 沟边有成排钙质细肋，沟底藏在珊瑚虫之间。
    y, x = np.indices(field.shape)
    y = 2.*np.pi*y/size
    x = 2.*np.pi*x/size
    dy, dx = np.gradient(value)
    slope = np.arctan2(dy, dx)
    a = np.sin(143.*x+2.8*np.cos(7.*y)+2.*value)
    b = np.cos(153.*y+2.*np.sin(9.*x)+2.*value)
    ribs = (a*np.sin(slope)**2+b*np.cos(slope)**2)*np.exp(-1.8*value**2)
    grain = rng.normal(size=field.shape)
    camo = np.sin(5.*x-4.*y+1.6*np.sin(3.*x+2.*y))+.51*np.cos(2.*x+9.*y)
    ridge = smooth(-.66, .47, value)
    rim = np.exp(-18.*(value+.06)**2)
    spot = smooth(.58, .95, -value)*(.46+.54*np.cos(57.*x+1.4*np.sin(21.*y))**2)
    mark = 16.*rim+31.*ribs-26.*spot+6.8*grain
    color = [170., 85., 29.]+ridge[..., None]*[83., 114., 48.]
    color += mark[..., None]+camo[..., None]*[-19., 7., 12.]
    height = .343*value+.136*ridge+.095*ribs+.046*grain-.109*spot
    return color, height, .74+.05*grain, .72+.27*ridge-.06*spot


def life_maps():
    """图带两端预留滤波区。叶脉、珊瑚杯和海绵孔具有各自的法线与遮蔽。"""
    rng = np.random.default_rng(SEED+10)
    y, x = np.mgrid[:128, :512]
    u, v = x/512., np.clip((y-11.)/105., 0., 1.)
    colors, relief, occlusion, roughness = [], [], [], []
    for tint, (base, body, tip) in enumerate(TINTS):
        grain = rng.normal(size=x.shape)
        mix = smooth(.04, .51, v)[..., None]
        rim = smooth(.72, .94, v)[..., None]
        color = ((1.-mix)*base+mix*body)*(1.-rim)+rim*tip
        if tint < 2:
            a = .5+.5*np.cos(2*np.pi*(u*17.+.2*np.sin(v*3.)))
            rib = np.exp(-640.*(u-.5)**2)
            h = .051*a+.52*rib+.015*grain
            mark = 12.*a+36.*rib-18.*abs(u-.5)
        elif tint == 11:
            # 橙色腕足边缘有成列的白色突起。
            q = np.hypot((u*60.+.5*(np.floor(v*9.)%2))%1.-.5, v*9.%1.-.5)
            bumps = 1.-smooth(.055, .27, q)
            h = .49*bumps+.042*grain
            color += bumps[..., None]*[31., 117., 69.]
            mark = 6.*grain
        else:
            # 每排错开半格，凹陷处的散射较暗。
            t = v*9.+.17*np.sin(u*41.)
            s = u*34.+.5*(np.floor(t)%2)+.13*np.sin(v*17.+u*6.28)
            radius = np.hypot(s%1.-.5, t%1.-.5)+grain*.034
            cups = np.exp(-93.*(radius-.29)**2)
            pores = 1.-smooth(.08, .24, radius)
            if tint in (2, 3):
                ridges = np.sin(242.*u+.8*np.sin(80.*u+6.*v))
            else:
                ridges = np.cos(105.*u+.3*np.sin(23.*v))
            h = .083*cups-.14*pores+.027*grain+.058*ridges
            mark = 12*cups-36*pores+8*ridges
        colors.append(color+(mark*.75+grain*3.)[..., None])
        relief.append(h)
        occlusion.append(.62+.38*smooth(.04, .62, v)+np.minimum(.0, .62*h))
        roughness.append(.69+.066*grain)
    # 最后四个图带组成一块正方形，不在珊瑚顶部挤压沟纹。
    for rows, layer in zip((colors, relief, roughness, occlusion), brain_pattern()):
        rows.append(layer)
    return benthic_maps(np.vstack(colors), np.vstack(relief), np.vstack(roughness), np.vstack(occlusion), .91)


def skin(m, p, tint, *, growth=None, closed=True, reverse=False):
    rows, cols = p.shape[:2]
    if growth is None:
        growth = np.linspace(0., 1., rows)
    uv = np.stack(np.meshgrid(np.linspace(.006, .994, cols), (tint+.093+.81*growth)/BANDS), axis=-1)
    patch(m, "reef-life", p, uv, closed=closed, reverse=reverse)


def ribbon_grass(m, rng, root, height, tint):
    """折起中脊，尖端逐渐随流扭转。叶片在同一根茎周围错开生长。"""
    v = np.linspace(0., 1., 9)[:, None]
    u = np.array([-1., 0., 1.])[None, :]
    for j in range(rng.integers(8, 14)):
        a = 2.39996*j+rng.uniform(-.2, .2)
        spread = rng.uniform(.16, .93)
        r = np.cos(a)*X+np.sin(a)*Z
        h = rng.uniform(.7, 1.21)*height
        yaw = a+v*rng.uniform(-1.2, 1.25)+.11*np.sin(v*8.)
        across = np.cos(yaw)*Z-np.sin(yaw)*X
        facing = np.cos(yaw)*X+np.sin(yaw)*Z
        w = (.94 if tint else 1.33)*rng.uniform(.031, .067)
        blade = h*w*(.64+.36*np.sin(3.2*v))*(1.-.968*v**3)*(.058+.942*smooth(0., .13, v))
        mid = root+h*((v-.10-.52*spread**2*v**2)*Y+(.034*smooth(0., .13, v)+spread*v**1.56)*r
                      +(.22*v*v+.048*v*np.sin(v*8.+a))*X+.10*v**2*Z)
        offset = across[:, None]*u[..., None]+.35*(1.-u**2)[..., None]*facing[:, None]
        skin(m, mid[:, None]+blade[:, None]*offset, tint, closed=False)


def kelp(m, rng, root, height):
    """厚叶卷曲的褐藻。波纹从中肋传到叶缘，叶柄在根部收细。"""
    v = np.linspace(0., 1., 17)[:, None]
    u = np.array([-1., -.49, -.096, 0., .096, .49, 1.])[None, :]
    for j in range(5):
        a = 2.39996*j+rng.uniform(-.28, .28)
        r = np.cos(a)*X+np.sin(a)*Z
        h = height*rng.uniform(.79, 1.28)
        bend = rng.uniform(.24, .71)
        center = root+h*((v-.066-.58*bend*v**2)*Y+bend*v**1.61*r+.27*v**2*X)
        angle = a+v*rng.uniform(-1.7, 1.7)+.16*np.sin(6.*v)
        across = np.cos(angle)*Z-np.sin(angle)*X
        front = np.cos(angle)*X+np.sin(angle)*Z
        half = h*.087*(.072+.928*smooth(0., .31, v))*(1.-.96*v**6)
        phase = (24.+j)*v+1.23*u+2.1*a
        width = half*u*(1.+.18*np.cos(phase)+.084*np.sin(2.*phase))
        warp = half*(.39*u**2*np.sin(phase)+.14*np.exp(-85.*u**2)-.27*u**2)
        points = center[:, None]+width[..., None]*across[:, None]+warp[..., None]*front[:, None]
        skin(m, points, 0, closed=False)


def feather(m, rng, root, height):
    """羽状绿藻的两侧小叶朝上错开。叶柄共享主轴的生长高度和骨权重。"""
    u = np.array([-1., 0., 1.])[None, :]
    v = np.linspace(0., 1., 13)[:, None]
    for j in range(3):
        angle = j*2.4+rng.uniform(-.4, .4)
        across = np.cos(angle)*X+np.sin(angle)*Z
        front = np.cross(across, Y)
        h = height*rng.uniform(.76, 1.18)
        c = root+h*((v-.061)*Y+(.15*v+.17*v**2)*front+(.09*v+.10*v**2)*X)
        widths = .009*(1.-.58*v)*u
        p = c[:, None]+h*(widths[..., None]*across+.004*(1.-u**2)[..., None]*front)
        skin(m, p, 1, closed=False)
        for side in (-1, 1):
            for k in range(3, 12):
                d = v[k, 0]
                base = p[k, 1]
                span = h*(.044+.126*np.sin((d-.1)*np.pi))
                t = np.array([0., .43, .84, 1.])[:, None]
                mid = base+span*(side*t*across+(.54*t+.39*t*t)*Y+.21*t*t*front)
                rib = .116*span*np.array([.48, 1., .66, .09])[:, None]
                cross = u[..., None]*(Y-.46*side*across)+.27*(1.-u**2)[..., None]*front
                skin(m, mid[:, None]+rib[..., None]*cross, 1, growth=d+(1.-d)*.24*t.ravel(), closed=False)


def cups(m, rng, root, size):
    """管海绵沿共用基部向外倾斜，翻卷的厚唇向内收至暗色空腔。"""
    a = angles(20 if size >= .40 else 16, True)[None, :]
    v = np.array([-.16, .07, .56, .88, .97, 1., .94, .76, .47, .31])[:, None]
    radius = np.array([.083, .14, .115, .146, .16, .137, .103, .093, .058, .002])[:, None]
    tint = 10 if np.sin(2.64*root[0]-4.84*root[2]) < -.53 else 4
    for theta in angles(rng.integers(4, 8)):
        outward = np.sin(theta)*X+np.cos(theta)*Z
        h = rng.uniform(.58, 1.15)
        axis = unit(h*Y+.25*outward)
        right, side = axes(axis)
        mid = root+size*((.10+.34*v)*outward+v*h*Y)
        r = radius*(1.+.06*np.cos(5.*a+theta)+.064*np.sin(a*3.-5.*v))
        offset = r[..., None]*(np.cos(a)[..., None]*right+np.sin(a)[..., None]*side)
        rim = .021*np.sin(3.*a+theta)+.018*np.cos(5.*a-.43*theta)
        mid = mid[:, None]+size*axis*(smooth(.68, 1., v)*rim)[..., None]
        skin(m, mid+size*offset, tint, growth=np.array([0., .18, .61, .79, .94, 1., .72, .24, .05, .01]))


def plates(m, rng, root, size, tint):
    """层叠杯盘自中心向外分叉，向光侧长出扇形薄缘。"""
    # 以真实尺寸分配弧段。长周期褶皱向外缘分裂为两列细波。
    a = angles(70 if size > .40 else 54, True)[None, :]
    v = np.array([.031, .19, .38, .55, .73, .86, .95, .991, 1., .96])[:, None]
    morph = np.sin(root[0]*4.19+root[2]*6.28)
    petals = 4+int(1.49*morph)
    # 多片叶状骨骼共用附着部和短轴，盘口底部与短轴重叠。
    track = np.array([-.18, .11, .28, .39, .428])
    branch(m, root+size*track[:, None]*Y, size*np.array([.147,.117,.091,.076,.012]),
           tint, np.array([.0, .2, .3, .33, .38]), 12)
    for j in range(4):
        angle = j*2.4+rng.uniform(-.35, .35)
        h = 1.-j*.144
        fold = 2.*a-angle+v*.53
        seam = petals*a+angle+.39*np.cos(fold)
        scallop = np.cos((petals+3)*a-2.1*angle+.68*v)
        outer = 1.+.116*np.sin(seam)+.082*scallop+.024*np.sin(13.*a+angle)
        r = h*v*(1.+.47*np.cos(a-angle))*outer
        y = -.09+j*.161+h*((.363+.042*morph)*v**1.81+.061*np.sin(seam)*v)
        y += h*(.071*np.sin(fold)*v+.048*scallop*v**2+.021*np.sin(13.*a-angle)*v**4)
        y[-2:] -= np.array([[.021],[.039]])
        p = root+size*np.stack((r*np.cos(a), y, r*np.sin(a)), axis=-1)
        skin(m, p, tint, growth=np.array([.02,.15,.32,.48,.61,.707,.80,.982,1.,.63]))


def branch(m, points, radii, tint, growth, sides):
    """沿枝干平行移动截面，避免竖直分叉处的坐标突变。"""
    axis = unit(np.gradient(points, axis=0))
    right = [axes(axis[0])[0]]
    for d in axis[1:]:
        right.append(unit(right[-1]-d*np.dot(right[-1], d)))
    right = np.array(right)
    up = np.cross(axis, right)
    a = angles(sides, True)[:, None]
    n = np.cos(a)*right[:, None]+np.sin(a)*up[:, None]
    skin(m, points[:, None]+radii[:, None, None]*n, tint, growth=growth)


def antlers(m, rng, base, size, tint):
    """鹿角珊瑚主枝先向外伸展，再转向光源。短枝和生长端保持圆截面。"""
    t = np.array([0., .31, .57, .84, .976, .993, 1.])[:, None]
    for j in range(8):
        a = 2.4*j+rng.uniform(-.17, .17)
        radial = np.cos(a)*X+np.sin(a)*Z
        up = rng.uniform(.62, 1.03)
        reach = rng.uniform(.32, .91)
        points = base+size*((up*t-.11)*Y+(reach*t**.69)*radial+.083*t*np.sin(t*6.+a)*X)
        branch(m, points, size*np.array([.103, .068, .052, .039, .027, .019, .0007]), tint, t.ravel(), 9)
        for k, start in enumerate((points[1], points[2], points[2])):
            angle = a+2.24*k+rng.uniform(-.44, .44)
            axis = np.sin(angle)*X+np.cos(angle)*Z
            distance = rng.uniform(.22, .48)
            v = np.array([0., .4, .8, .95, .988, 1.])[:, None]
            bud = start+size*(v*distance*Y+v**.72*axis*rng.uniform(.13, .32))
            branch(m, bud, size*np.array([.048, .037, .029, .019, .013, .0007]), tint, .29+.71*v.ravel(), 7)


def sea_fan(m, rng, root, size, yaw, tint):
    """主脉由下而上分叉。相邻枝条在扇面上以弧形横脉连通。"""
    right = np.cos(yaw)*X+np.sin(yaw)*Z
    front = np.cross(right,Y)
    center = root-.059*size*Y
    branch(m, np.array([center, root+.09*size*Y, root+.21*size*Y]), size*np.array([.047,.026,.021]),
           tint, np.array([.0,.18,.27]), 8)
    # 用独立的枝脉相位打散重复分叉。脉络在两条主枝之间重新汇合。
    def twig(start, end, sag, radius, base, tip):
        span = np.linalg.norm(start-end)
        if span < .024*size:
            return start
        u = np.array([0., .28, .57, .81, 1.])
        offset = 4.*u*(1.-u)*min(1., span/(.104*size))
        arc = start+u[:, None]*(end-start)+size*offset[:, None]*sag
        branch(m, arc, size*radius*(1.-.67*u), tint, base+u*(tip-base), 5)
        return arc[2]

    rails = []
    v = np.linspace(0., 1., 12)[:, None]
    for i, angle in enumerate(np.linspace(-1.25, 1.25, 11)):
        h = rng.uniform(.79, 1.02)
        a = angle+.067*np.sin(i*3.17+12.*yaw+v*6.)
        dx = .82*np.sin(a)*(1.21*v-.21*v**3)
        dy = .145+(.39+.61*np.cos(a))*v
        skew = .106*np.sin(a*4.+3.*v)*v+.047*np.cos(i+v*6.)*v
        p = root+size*h*((dx+.026*v*np.sin(a+11.*v))*right+dy*Y+skew*front)
        width = .021*(1.-v.ravel())**1.4+.0028
        branch(m, p, size*width, tint, .13+.84*v.ravel(), 7)
        if i:
            for j in (4, 6, 8, 10):
                f = np.sin(5.12*i+3.43*j+7.*yaw)
                left = rails[-1]
                start = left[j-1]+(.48+.4*f)*(left[j]-left[j-1])
                end = p[j]+(.57-.31*f)*(p[j+1]-p[j])
                mid = .5*(start+end)+size*((.065+.03*f)*Y+.015*front)
                twig(start, mid, .019*Y+.016*f*right, .007, .38, .74)
                twig(end, mid, .018*Y-.012*f*front, .006, .56, .74)
                if j < 10:
                    tip = .49*p[j+1]+.51*left[j+2]+size*(.041*Y+.013*f*front)
                    twig(mid, tip, .019*f*right+.015*front, .005, .68, .94)
        for j in (4, 7, 9):
            q = p[j]
            drift = (.097 if (i+j)%2 else -.088)+.031*np.sin(12.*yaw-j)
            end = q+size*(right*drift+rng.uniform(.121,.24)*Y+.024*front)
            sprout = twig(q, end, .024*np.cos(i*1.88+j)*right+.012*Y, .009, .51, 1.)
            twig(sprout, end+size*(.064*Y-.8*drift*right), .019*front, .005, .69, .94)
        # 主枝的末段由更细的侧枝合拢，隙孔随高度逐渐变窄。
        for j in (6, 8, 10):
            r = np.cos(i*5.8+2.*j+yaw)
            edge = p[j]
            stem = edge+size*((.11+.018*r)*Y+(.069*r+.025)*right+.019*front)
            tip = twig(edge, stem, .022*r*right-.01*front, .0056, .58, .95)
            twig(tip, stem+size*(-.059*right+.018*Y), .008*front, .0037, .72, 1.)
        rails.append(p)


def crown(m, edge, center, *, upward=True, disk=None):
    """用三角扇封合顶端，最内环的纹理按平面投影。"""
    k = np.arange(len(edge)-1)
    p = np.vstack([center, edge[:-1]])
    faces = np.column_stack((k*0, k+1, (k+1)%len(k)+1))
    if disk is None:
        # 海星的腕盘位于橙色图带内，沿顶面径向展开。
        delta = p[:, [0, 2]]-center[[0, 2]]
        u, v = (.46*delta/np.linalg.norm(delta, axis=1).max()).T
        uv = np.column_stack((.5+u, (11.+.093+.81*.99+.061*v)/BANDS))
    else:
        uv = np.vstack((disk[:-1].mean(0), disk[:-1]))
    surface(m, "reef-life", p, uv, faces[:, ::-1] if upward else faces)


def brain_coral(m, base, size, angle):
    """底部收拢到附着点下方，坡上的悬挑处有完整的石灰质骨骼。"""
    t = np.r_[np.linspace(.012, .558*np.pi, 15), np.linspace(.64*np.pi, np.pi-.014, 6)][:, None]
    a = angles(48, True)[None, :]
    crest = .064*np.sin(3.*a+angle+.87*t)+.034*np.cos(7.*a+3.*t-angle)
    ridge = np.exp(-17.*(np.sin(2.*a+.5*angle+t)+.41*np.cos(4.*a))**2)
    bulge = .952+.064*np.sin(4.*a+t)+.032*np.cos(9.*a-3.*t)+crest-.058*ridge
    u = size*np.sin(t)*bulge
    x, z = u*np.cos(a), .78*u*np.sin(a)
    y = .81*size*np.cos(t)*(.99+.06*np.sin(2.*a)*np.sin(t))-.08*size
    y += size*(.81*crest-.103*ridge+.062*np.cos(a+angle))*np.sin(t)
    dx = np.cos(angle)*x-np.sin(angle)*z
    dz = np.cos(angle)*z+np.sin(angle)*x
    p = base+np.stack([dx, y, dz], axis=2)
    # 方位等积投影。每个群体取不同的生长中心和方向。
    radius = (.31+.224*size)*np.sin(t*.5)
    u = .5+.31*np.sin(5.*angle)+radius*np.cos(a+angle)
    v = .5+.034*np.cos(3.*angle)+radius*np.sin(a+angle)
    uv = np.stack((u, (len(TINTS)+4.*v)/BANDS), axis=2)
    patch(m, "reef-life", p, uv, closed=True)
    crown(m, p[0], base+size*.722*Y, disk=uv[0])
    crown(m, p[-1], base-size*.882*Y, upward=False, disk=uv[-1])


def sea_star(m, x, z, size, yaw):
    """五腕海星贴地伸展，侧缘沉入沙面。"""
    t = angles(70, True)[None, :]
    a = t+yaw
    lobes = (.5+.5*np.cos(5.*t))**3
    radius = size*(.32+.68*lobes)*(.95+.059*np.sin(3.*a))
    v = np.array([.031, .26, .51, .72, .85, .94, .993, 1.])[:, None]
    r = radius*v
    angle = a+.17*v*v*np.cos(3.*a)
    u, w = x+r*np.cos(angle), z+r*np.sin(angle)
    y = sand_surface(u, w)+size*((.31-.117*v*lobes)*np.sqrt(1.-v**4)-.091)-.005*v**6
    p = np.stack([u, y, w], axis=2)
    skin(m, p, 11, growth=.99-.94*v.ravel())
    crown(m, p[0], np.array([x, sand_surface(x, z)+.221*size, z]))


def colonize(m):
    """在已完成的岩面种植。盘缘、枝角、海扇和海绵在不同高度展开。"""
    at = reef_height(m)
    rng = np.random.default_rng(SEED+9)
    for x, z, r, yaw in (
            (-2.04, 2.69, .33, .65), (-.28, 3.68, .27, 2.), (-3.49, -.4, .56, 1.23),
            (3.32, 2.13, .42, -.53), (4.472, .464, .59, .14), (1.12, -3.45, .35, -.25),
    ):
        brain_coral(m, at(x, z), r, yaw)
    for star in STARS:
        sea_star(m, *star)
    for x, z, h, yaw, tint in (
            (-2.76, 2.38, 1.18, -.25, 7), (-3.81, 1.05, .93, -.63, 9),
            (3.74, 2.47, .99, -.62, 9), (4.99, .97, 1.25, -.91, 7),
            (-1.03, -3.93, .95, .21, 9), (3.44, -3.52, 1.32, -.45, 7),
            (-4.93, -.11, 1.23, .26, 7),
    ):
        sea_fan(m, rng, at(x, z), h, yaw, tint)
    for x, z, h, tint in (
            (-1.192, 2.89, .4365, 2), (-2.292, 2.081, .32, 3), (-2.722, 2.877, .26, 2),
            (-3.5, 1.586, .49, 2), (-4.147, .69, .3007, 2), (-.864, 3.92, .25, 3),
            (2.51, 1.51, .31, 2), (-2.666, -1.071, .34, 2), (.36, 3.617, .34, 2),
            (3.512, 3.125, .37, 2), (4.055, 1.508, .57, 3), (4.784, 1.939, .39, 3),
            (3.967, .249, .4094, 2), (-.364, -4.082, .52, 2), (-1.815, -3.875, .43, 3),
            (2.628, -3.3, .456, 2), (3.214, -2.693, .39, 2),
    ):
        plates(m, rng, at(x, z), h, tint)
    for x, z, h, tint in (
            (-2.715, 1.627, .54, 6), (-1.281, 3.666, .41, 5), (-.709, 3.493, .31, 8),
            (-3.53, .77, .72, 5), (-4.226, .166, .5751, 6), (2.847, 2.651, .52, 5),
            (4.187, 2.529, .48, 8), (4.346, -.235, .75, 6), (5.61, .16, .82, 5),
            (.28, -3.52, .54, 6), (-2.809, -4.006, .67, 5), (-3.41, -1.51, .61, 6),
            (3.119, 1.094, .44, 6), (1.826, -3.843, .71, 8), (3.078, -4.126, .53, 5),
            (3.91, -2.83, .79, 6),
    ):
        antlers(m, rng, at(x, z), h, tint)
    for x, z, h in (
            (-1.772, 3.155, .3185), (-3.067, 2.161, .405), (-.157, 4.087, .32),
            (2.104, 1.129, .29), (-2.819, -1.178, .46), (-4.163, -.649, .57),
            (2.718, 2.164, .32), (3.41, 1.607, .44), (4.043, -.635, .51),
            (-.38, -3.24, .47), (2.27, -2.74, .52),
    ):
        cups(m, rng, at(x, z), h)


def meadow(m):
    """锚定每株根茎，把水流作用点从叶根逐步过渡到叶尖。"""
    at = reef_height(m)
    positions = [[0.,0.,0.]]
    parents, tracks = [-1], [None]
    times = np.linspace(0., 9., 73)
    clock = 2.*np.pi*times/9.
    first, batches = 0, []
    for index, (x, z, height, k) in enumerate(meadow_sites()):
        origin = at(x, z)
        rng = np.random.default_rng([SEED, 14, index])
        tuft = Model()
        h = height*rng.uniform(.62, 1.19)
        if k == 0 and height >= .42:
            kelp(tuft, rng, origin, h)
        elif k == 4:
            feather(tuft, rng, origin, .69*h)
        else:
            ribbon_grass(tuft, rng, origin, h, int(k < 3))
        _,p,n,uv,f = next(tuft.batches())
        joints = np.zeros((len(p),4), dtype=np.uint16)
        joints[:,1] = len(positions)
        growth = ((uv[:,1]*BANDS)%1.-.093)/.81
        weights = np.zeros((len(p),4))
        weights[:,1] = smooth(.08, 1.17, growth)
        weights[:,0] = 1.-weights[:,1]
        uv[:,1] *= BANDS/2
        batches.append((p,n,uv,f+first,joints,weights))
        first += len(p)
        # 两列缓慢水波有不同传播方向。单个叶簇有轻微的相位差。
        u,_,v = origin
        phase = 1.56*u+.62*v+.23*rng.normal()
        a = .17*np.sin(2.*clock-phase)+.08*np.sin(3.*clock+.92*v)
        axis = unit(Z+.36*X+.17*np.cos(phase)*X)
        tracks.append(np.column_stack((np.sin(.5*a)[:,None]*axis, np.cos(.5*a))))
        positions.append(origin.tolist())
        parents.append(0)
    mesh = Gltf("meadow", "OceanCloudsMesh seagrass 2")
    mesh.rig("current", positions, parents, times, tracks)
    p,n,uv,f,joints,weights = [np.concatenate(seq) for seq in zip(*batches)]
    mat = dict(name="seagrass", doubleSided=True, pbrMetallicRoughness={},
               extras={"azureRenderMaterial": {"schemaVersion": 1, "class": "generic", "features": ["surface-ao"]}})
    maps = tuple(channel[:256] for channel in life_maps())
    mesh.primitive(p,n,uv,f,mat,maps=maps,skin=(joints,weights))
    return mesh.encode()
