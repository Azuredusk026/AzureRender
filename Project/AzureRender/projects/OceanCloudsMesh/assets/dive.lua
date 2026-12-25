-- 单次拍摄共用一条模拟时钟。前 36 个固定步留给海面与云层预热。
local elapsed = -0.6
local beacon, buoy
local transform = "azure.transform"

-- 秒、相机位置、注视点、垂直视场角。相邻段共享端点速度。
local keys = {
    { 0,    3.90,  2.56, 7.60,  -1.70,   .88,  0,    52 },
    { 1.6,  2.78,  2.04, 6.04,  -1.02,  1.00,  0,    51 },
    { 2.7,  1.46,  1.50, 4.98,   -.45,  1.03,  0,    50 },
    { 3.4,   .63,  1.07, 3.99,   -.06,   .83,  0,    51 },
    { 4,     .1,    .71, 3.25,    .10,   .40,  0,    52 },
    { 6,    -.72, -1.28, 3.13,    .15,  -.75,  0,    58 },
    { 8,   -1.22, -2.43, 3.22,    .32, -1.74,  0,    61 },
    { 9.5, -1.35, -3.34, 3.58,    .58, -3.81,  0,    61 },
    {11.5,  -.55, -5.10, 4.60,    .32, -7.63,  -.20, 60 },
    {14,    1.22, -7.04, 6.00,    .10, -8.76,  -.35, 56 },
    {17,    2.48, -8.50, 5.78,    .10, -8.95,  -.25, 53 },
    {19,    2.70, -9.22, 4.92,    .05, -8.84,  -.36, 55 },
    {20.5,  2.22, -9.36, 4.18,   -.31, -7.84,  -.35, 61 },
    {22.3,   .92, -9.05, 3.43,   -.21, -3.26,  -.59, 72 },
    {24,     .32, -8.76, 3.05,   -.18,  1.56, -1.04, 78 }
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
    -- 固定护壳内的光路从左后方扫向前排立柱。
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
