-- 单次拍摄共用一条模拟时钟。前 36 个固定步留给海面与云层预热。
local elapsed = -0.6
local beacon, buoy
local transform = "azure.transform"

-- 秒、相机位置、注视点、垂直视场角。相邻段共享端点速度。
local keys = {
    { 0,    3.90,  2.56, 7.60,  -1.70,   .88,   0,    52 },
    { 1.6,  2.78,  2.04, 6.04,  -1.02,  1.00,   0,    51 },
    { 2.7,  1.46,  1.56, 4.98,   -.45,  1.03,   0,    50 },
    { 3.4,   .63,  1.25, 3.99,   -.06,   .70,   0,    51 },
    { 4,     .1,    .39, 3.25,    .10,   .08,   0,    54 },
    { 4.7,  -.48, -1.53, 3.03,    .19, -1.39,   0,    58 },
    { 5.6,  -.99, -2.92, 3.24,    .38, -2.03,   0,    62 },
    { 7.3, -1.36, -4.30, 3.48,    .60, -3.57,   0,    64 },
    { 9,   -1.26, -5.41, 3.94,    .45, -6.32,  -.09,  62 },
    {11.5,  -.21, -6.54, 5.01,    .24, -9.07,  -.14,  60 },
    {14,    1.43, -7.57, 5.88,    .19, -9.26,  -.12,  58 },
    {16,    2.16, -8.78, 5.67,    .03, -9.45,   .20,  59 },
    {18.2,   .96, -9.49, 5.01,   -.47, -9.11,   .58,  63 },
    {19.2,   .02, -9.65, 4.59,   -.96, -9.24,   .81,  65 },
    {20.1,  -.52, -9.44, 4.08,  -1.01, -7.52,   .34,  70 },
    {21.1,  -.65, -9.08, 3.56,   -.68, -3.88,   .72,  88 },
    {22.1,  -.47, -8.88, 3.25,   -.47,   .25,  2.45, 108 },
    {22.9,  -.18, -8.76, 3.13,   -.18,  1.67,  2.60, 114 },
    {24,     .32, -8.76, 3.05,    .32,  2.06,  2.65, 115 }
}

local function spline(t)
    local j = 2
    while j < #keys and t > keys[j][1] do j = j+1 end
    local a, b = keys[j-1], keys[j]
    local previous, following = keys[math.max(1,j-2)], keys[math.min(#keys,j+1)]
    local span = b[1]-a[1]
    local x = math.max(0, math.min(1, (t-a[1])/span))
    local value = {}
    for k=2,8 do
        local u = (b[k]-previous[k])*span/(b[1]-previous[1])
        local v = (following[k]-a[k])*span/(following[1]-a[1])
        if j == 2 then u = 0 end
        if j == #keys then v = 0 end
        value[k] = a[k] + (b[k]-a[k])*x*x*(3-2*x)
                    + x*(1-x)*((1-x)*u - x*v)
    end
    return value
end

local function orientation(x, y, z, level)
    local pitch = math.atan(-y,-z)
    local yaw = math.asin(-x/math.sqrt(x*x+y*y+z*z))
    local roll = level and math.atan(-math.sin(pitch)*math.sin(yaw), math.cos(pitch)) or 0
    return {math.deg(pitch),math.deg(yaw),math.deg(roll)}
end

local function publish()
    local view = spline(elapsed)
    -- 开场取景跟随最近一次固定步的升沉，穿水前逐渐把视线移至吃水线。
    if elapsed < 4.5 then
        local q = math.max(0, math.min(1, (4.5-elapsed)/1.9))
        local heave = buoy:get(transform, "translation")[2] * (3-2*q)*q*q
        view[3] = view[3] + .12 * heave
        view[6] = view[6] + .52 * heave
    end
    self:set(transform, "translation", {view[2],view[3],view[4]})
    self:set(transform, "rotation", orientation(view[5]-view[2],view[6]-view[3],view[7]-view[4],true))
    self:set("azure.camera", "fieldOfView", view[8])
    -- 固定护壳内的光路从左后方扫过耐压相机与标尺。
    local angle = (elapsed-16.3)*.83
    beacon:set(transform, "rotation", orientation(1,-.32+.055*math.sin(angle+.45),.44+.40*math.sin(angle),false))
end

function init()
    beacon = assert(self:find("searchlight"))
    buoy = assert(self:find("navigation-buoy"))
    publish()
end

function update(dt)
    elapsed = elapsed + dt
    publish()
end
