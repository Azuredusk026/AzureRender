-- 暮林小熊猫。交互、分层对照与拍摄共用相机和毛发组件。
local transform, fur = "azure.transform", "azure.mesh-strands"
local head, tail, eyes, lids, parts
local sin, cos, exp, rad = math.sin, math.cos, math.exp, math.rad
local function clamp(x, a, b) return math.max(a, math.min(b, x)) end
local function smooth(a, b, t)
    local u = clamp((t-a)/(b-a), 0, 1)
    return u*u*(3-2*u)
end
local function copy(a) return {a[1],a[2],a[3],a[4],a[5],a[6]} end
local function mix(a,b,t)
    local p = {}
    for i=1,6 do p[i] = a[i]+(b[i]-a[i])*t end
    return p
end

-- 注视点、方位角、仰角和距离。垂直视场角固定为 30 度。
local home = {.28,1.15,.12,9,8,5.85}
local face = {0,1.611,.36,-8,5,3.68}
local ear = {-.578,2.146,.144,-17,3,1.58}
local ring = {1.305,.732,.004,29,11,3.29}
local current, target, lens = copy(home), copy(home), home
local previousX, previousY, previousWheel, gesture
local film, elapsed, pet, sweep = nil, 0, 0, nil
local spin, show, help, gale = false, true, false, false
local layer, paint, quality = 1, 1, 2
local controls = {"release","roots","guides","base","matte","tangent"}
local layers = {"成片","底模","引导丝","固有色","漫反射","切线"}
local views = {0,0,1,2,3,4}
local labels = {"枫糖","赤霞","桂蜜"}
local colors = {{1,1,1},{1.14,.4,.62},{1.09,1.64,.96}}
local tips = {{1.14,1.11,1.08},{1.53,1.48,1.19},{1.45,1.88,1.5}}
local counts = {"131,072","262,144","524,288"}
local fractions = {.25,.5,1}
local writes = {}
local dirty = true

local function apply(key,value)
    local old = writes[key]
    if old == value then return end
    if type(value) == "table" and old and old[1]==value[1] and old[2]==value[2] and old[3]==value[3] then return end
    for _,part in ipairs(parts) do part:set(fur,key,value) end
    writes[key] = value
end

local function display()
    local visible = show and not film
    self:ui_visible("overlay",visible)
    dirty = false
    if not visible then return end
    self:ui_visible("guide",help)
    self:ui_text("total",layer==2 and "GLB" or (layer==3 and "2,560" or counts[quality]))
    self:ui_text("pass",layers[layer])
    self:ui_text("hue",labels[paint])
    self:ui_class("wind","on",gale)
    self:ui_class("orbit","on",spin)
    self:ui_class("help","on",help)
end

local function camera(p)
    local a, h, d = rad(p[4]), rad(p[5]), p[6]
    local x, y, z = d*cos(h)*sin(a),d*sin(h),d*cos(h)*cos(a)
    local pitch = math.atan(y,z)
    local yaw = math.asin(clamp(x/d,-1,1))
    local roll = math.atan(-sin(pitch)*sin(yaw),cos(pitch))
    self:set(transform,"translation",{p[1]+x,p[2]+y,p[3]+z})
    self:set(transform,"rotation",{math.deg(pitch),math.deg(yaw),math.deg(roll)})
end

local function preset(p)
    lens = p
    target = copy(p)
    local delta = (target[4]-current[4]+180)%360-180
    current[4] = target[4]-delta
    spin = false
    dirty = true
end

local function reset()
    film, sweep, pet = nil,nil,0
    previousX,previousY,previousWheel,gesture = nil,nil,nil,nil
    layer,paint,quality,gale,help = 1,1,2,false,false
    preset(home)
end

local function buttons()
    if self:pressed("play") then
        if film then reset() else reset() film = 0 end
    elseif self:pressed("reset") then reset() end
    if film then return end
    if self:pressed("hide") then show = not show dirty = true end
    if self:pressed("help") then help = not help show = true dirty = true end
    if self:pressed("portrait") then preset(face) end
    if self:pressed("macro") then preset(ear) end
    if self:pressed("tail") then preset(ring) end
    if self:pressed("spin") then
        if not spin and target[6]<2.6 then preset(face) end
        spin = not spin
        dirty = true
    end
    if self:pressed("gust") then gale = not gale dirty = true end
    if self:pressed("density") then quality = quality%3+1 dirty = true end
    if self:pressed("coat") then paint = paint%#labels+1 dirty = true end
    if self:pressed("wipe") then layer,sweep,dirty = 1,0,true end
    if self:pressed("layer") then layer,sweep,dirty = layer%#views+1,nil,true end
    for i,key in ipairs(controls) do
        if self:pressed(key) then layer,sweep,dirty = i,nil,true end
    end
end

local function axis(a,b)
    return (self:action(a) and 1 or 0)-(self:action(b) and 1 or 0)
end

-- 这些椭球覆盖主轮廓，分别用于指针命中与近景环绕时的镜头避让。
local volumes = {
    {0,1.46,.11,.99,.77,.88},
    {-.58,2,-.01,.335,.42,.33},{.58,2,-.01,.335,.42,.33},
    {0,.52,.014,.79,.75,.76},
    {1,.44,-.15,.88,.52,.62},{1.43,.76,.18,.49,.82,.57}
}
local function farSide(ox,oy,oz,dx,dy,dz)
    local far = 0
    for _,e in ipairs(volumes) do
        local x,y,z = (ox-e[1])/e[4],(oy-e[2])/e[5],(oz-e[3])/e[6]
        local vx,vy,vz = dx/e[4],dy/e[5],dz/e[6]
        local a,b = vx*vx+vy*vy+vz*vz, x*vx+y*vy+z*vz
        local disc = b*b-a*(x*x+y*y+z*z-1)
        if disc>0 then far = math.max(far,(math.sqrt(disc)-b)/a) end
    end
    return far
end

-- 引导丝在 GPU 上逐根计算离画笔的距离。
local function contact(p, u, v, aspect)
    local a, h = rad(p[4]),rad(p[5])
    local x, y = (2*u-1)*aspect*.26794919243, (1-2*v)*.26794919243
    local sa, ca, sh, ch = sin(a), cos(a), sin(h), cos(h)
    local ox, oy, oz = p[1]+p[6]*ch*sa, p[2]+p[6]*sh, p[3]+p[6]*ch*ca
    local dx, dy, dz = x*ca-(ch+y*sh)*sa, y*ch-sh, -x*sa-(ch+y*sh)*ca
    return farSide(ox,oy,oz,dx,dy,dz)>0
end

local function interactive(dt, pointer)
    local brush = {.5,.5,0}
    -- 由按下位置决定本次手势，越过轮廓后仍沿用最初的操作。
    local held = pointer.valid and pointer.down
    if not held then
        gesture = nil
    elseif not gesture then
        local hit = contact(current,pointer.x,pointer.y,pointer.aspect)
        gesture = (self:action("orbit-drag") or not hit) and "orbit" or "stroke"
        if spin then spin,dirty = false,true end
    end
    local drag = gesture=="orbit"
    local dx = dt*axis("orbit-right","orbit-left")*62
    local dy = dt*axis("look-up","look-down")*37
    if drag and previousX then
        dx = dx-(pointer.x-previousX)*214
        dy = dy+(pointer.y-previousY)*132
    end
    if dx~=0 or dy~=0 then
        if spin then spin,dirty = false,true end
        target[4] = target[4]+dx
        target[5] = clamp(target[5]+dy,-8,42)
    end
    if spin then target[4] = target[4]+dt*29 end
    local scroll = pointer.valid and previousWheel and clamp(pointer.wheel-previousWheel,-5,5) or 0
    -- 从全景推进时，观察点逐步靠近脸部。
    local zoom = dt*axis("zoom-out","zoom-in")*.9-scroll*.115
    if zoom~=0 then
        target[6] = clamp(target[6]*exp(zoom),1.34,7.2)
        local focus = lens==home and face or lens
        local q = smooth(home[6],focus[6],target[6])
        for i=1,3 do target[i] = home[i]+(focus[i]-home[i])*q end
    end
    previousWheel = pointer.wheel
    previousX,previousY = drag and pointer.x or nil,drag and pointer.y or nil
    current = mix(current,target,1-exp(-dt*10.2))
    if current[6]<3.2 then
        local a,h = rad(current[4]),rad(current[5])
        local reach = farSide(current[1],current[2],current[3],sin(a)*cos(h),sin(h),cos(a)*cos(h))
        current[6] = math.max(current[6],reach+.24)
    end
    if gesture=="stroke" and contact(current,pointer.x,pointer.y,pointer.aspect) then
        brush = {pointer.x,pointer.y,1}
    end
    local reveal = 1
    if sweep then
        sweep = sweep+dt
        reveal = smooth(.18,2.44,sweep)
        if sweep>2.45 then sweep = nil end
    end
    return brush,reveal,gale and 1 or 0
end

-- 24 秒单次连续镜头。分镜之间使用缓入与缓出，循环终点回到开场。
local route = {
    {0,home},{3.2,face},{6.2,{0,1.605,.398,9,7,3.65}},
    {8.9,{-.516,2.117,.154,-16,2,1.77}},{10.4,ear},
    {13.4,{.29,1.19,.085,27,9,5.78}},
    {16.9,{.24,1.08,-.07,196,13,5.79}},
    {20.5,{.25,1.14,.10,357,7,5.54}},
    {22.1,{.04,1.44,.25,371,5.5,4.34}},{24,{.28,1.15,.12,369,8,home[6]}}
}
local function routeView(t)
    local j = 2
    while j < #route and t>route[j][1] do j = j+1 end
    local a,b,c,d = route[math.max(j-2,1)],route[j-1],route[j],route[math.min(j+1,#route)]
    local length = c[1]-b[1]
    local f = clamp((t-b[1])/length,0,1)
    local p = {}
    for i=1,6 do
        local left = (c[2][i]-a[2][i])/(c[1]-a[1])
        local right = (d[2][i]-b[2][i])/(d[1]-b[1])
        if j==2 or (c[2][i]-b[2][i])*(b[2][i]-a[2][i])<=0 then left = 0 end
        if j==#route or (d[2][i]-c[2][i])*(c[2][i]-b[2][i])<=0 then right = 0 end
        p[i] = b[2][i]+smooth(0,1,f)*(c[2][i]-b[2][i])+length*f*(1-f)*(left*(1-f)-right*f)
    end
    return p
end
local function shoot(t)
    current = routeView(t)
    local swipe = smooth(3.6,5.15,t)
    local pressure = smooth(3.35,3.8,t)*smooth(5.5,5.1,t)
    local breeze = smooth(6.1,7.1,t)*smooth(12.4,10.1,t)
    local reveal = 1-smooth(11.4,12.3,t)+smooth(12.7,14.1,t)
    paint = t>=20.3 and t<21.6 and 3 or (t>=21.6 and t<22.76 and 2 or 1)
    return {.286+swipe*.419,.313-.098*sin(math.pi*swipe),pressure},reveal,breeze
end

local function pose(dt,brush,breeze)
    local t = elapsed
    local stroke = brush[3]
    pet = pet+(stroke-pet)*(1-exp(-dt*9))
    local blink = smooth(.093,.022,math.abs((t+.29)%4.23-2.115))
    if film and t>3 and t<7 then blink = 0 end
    local closed = math.max(blink,smooth(.11,.87,pet))
    local scale = (1-.972*closed)*(1+.075*breeze)
    local cover = smooth(.75,.978,closed)
    for i,eye in ipairs(eyes) do
        eye:set(transform,"scale",{1,scale,1})
        eye:set(transform,"translation",{i==1 and -.314 or .314,.002,.648-.242*cover})
    end
    lids:set(transform,"translation",{0,0,.23+.452*smooth(.42,.76,closed)})
    head:set(transform,"translation",{0,1.46+.013*sin(t*2.45),.095})
    head:set(transform,"rotation",{-1.7+1.18*sin(2.45*t)-6*pet,3.8*sin(t*1.15),3.3*sin(.93*t)-5*pet})
    tail:set(transform,"rotation",{3.4*sin(1.72*t),8*sin(1.53*t),1.2+1.36*sin(2.41*t)})
end

function init()
    head,tail = assert(self:find("mask")),assert(self:find("tail"))
    eyes = {assert(self:find("eye-l")),assert(self:find("eye-r"))}
    lids = assert(self:find("lids"))
    parts = {head,tail,assert(self:find("body"))}
    camera(home)
end

function update(dt)
    buttons()
    local brush,reveal,breeze
    if film then
        elapsed = film
        brush,reveal,breeze = shoot(film)
        film = film+dt
        if film>24.0001 then reset() current = copy(home) end
    else
        elapsed = elapsed+dt
        brush,reveal,breeze = interactive(dt,self:service("viewport","pointer",{}))
    end
    camera(current)
    pose(dt,brush,breeze)
    apply("view",views[layer])
    apply("density",layer==2 and 0 or fractions[quality])
    apply("reveal",clamp(reveal,0,1))
    apply("tint",colors[paint])
    apply("tipTint",tips[paint])
    apply("wind",{.18+1.96*breeze,.015+.27*breeze,-.08-.48*breeze})
    apply("brush",brush)
    if dirty then display() end
end
