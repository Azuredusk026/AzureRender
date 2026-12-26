-- 以礁缘环流引导鱼群。每条鱼只读取上一步邻鱼的位置和速度。
local transform = "azure.transform"
local school = {}
local sin, cos, sqrt, min, max = math.sin, math.cos, math.sqrt, math.min, math.max
local count, time = 18, -0.6
local camera, chain
-- 水平中心、回避半径和顶部高度。给胸鳍、尾鳍和突出的护圈留出净距。
local obstacles = {
    {-2.75, -1.72, .95, -7.21}, {1.312, -.324, .77, -7.97}, {2.6, .9, .69, -8.56},
    {-2.66, 2.43, .93, -8.58}, {3.85, 2.08, .99, -8.18}, {4.69, .21, 1.06, -8.14},
    {-4.14, .68, .92, -8.24}, {-5.53, -1.69, 1.47, -7.32}, {3.7, -3.45, 1.56, -7.86},
}

local function flow(t)
    local a = .327*(t-17.35)
    local c, s = cos(a), sin(a)
    return 3.87*s, -6.83-1.57*c, -.58+2.31*c+.42*(.5+.5*c)^2, 1.26549*c, .51339*s, -(.75537+.13734*(.5+.5*c))*s
end

local function write(f)
    local heading = math.atan(-f.vz, f.vx)
    local pitch = math.atan(-f.vy, sqrt(f.vx*f.vx+f.vz*f.vz))
    f.node:set(transform, "translation", {f.x, f.y, f.z})
    f.node:set(transform, "rotation", {0, math.deg(heading), math.deg(pitch)})
end

function init()
    camera = assert(self:find("camera"))
    chain = {}
    for j=9,45,4 do chain[#chain+1] = assert(self:find(string.format("chain-%02d",j))) end
    for i=1,count do
        local node = assert(self:find(string.format("fusilier-%02d",i)))
        local p = node:get(transform, "translation")
        local lag = (i-9.5)*.178+(i<=4 and -.44 or 0)
        local _,_,_,vx,vy,vz = flow(time+lag)
        local f = {node=node, x=p[1], y=p[2], z=p[3], vx=vx, vy=vy, vz=vz, lag=lag}
        school[i] = f
        write(f)
    end
end

local function steer(i, eye, links)
    local f = school[i]
    local x,y,z = f.x,f.y,f.z
    local sx,sy,sz, ax,ay,az, cx,cy,cz, neighbors = 0,0,0, 0,0,0, 0,0,0, 0
    for j=1,count do
        if i ~= j then
            local g = school[j]
            local dx,dy,dz = x-g.x, y-g.y, z-g.z
            local d2 = dx*dx+dy*dy+dz*dz
            if d2 < 2.89 then
                local weight = 1.-d2/2.89
                neighbors = neighbors+weight
                ax,ay,az = ax+weight*g.vx, ay+weight*g.vy, az+weight*g.vz
                cx,cy,cz = cx-weight*dx, cy-weight*dy, cz-weight*dz
                if d2 < 1.36 then
                    -- 相向游动时按 0.12 秒后的间距提前分离。游离时仍按当前间距转向。
                    local px, py, pz = dx+.12*(f.vx-g.vx), dy+.12*(f.vy-g.vy), dz+.12*(f.vz-g.vz)
                    local predicted = px*px+py*py+pz*pz
                    if predicted < d2 then
                        dx,dy,dz,d2 = px,py,pz,predicted
                    end
                    -- 顺游向预留身长，侧向保留尾鳍摆幅。
                    local along = dx*f.vx+dy*f.vy+dz*f.vz
                    local limit = .66+.31*min(1.,along*along/max(.002,d2))
                    local repel = max(0.,limit-d2)/max(.002,d2)
                    sx,sy,sz = sx+repel*dx, sy+repel*dy, sz+repel*dz
                end
            end
        end
    end
    local tx,ty,tz,vx,vy,vz = flow(time+f.lag)
    local a = 1.67*(vx-f.vx)+.93*(tx-x)
    local b = 1.67*(vy-f.vy)+1.46*(ty-y)+.38*sin(1.17*time+2.4*i)
    local c = 1.67*(vz-f.vz)+1.28*(tz-z)+.43*cos(time+1.7*i)
    if neighbors>.001 then
        a = a+2.15*sx+.63*(ax/neighbors-f.vx)+.49*cx/neighbors
        b = b+2.15*sy+.63*(ay/neighbors-f.vy)+.49*cy/neighbors
        c = c+2.15*sz+.63*(az/neighbors-f.vz)+.49*cz/neighbors
    end
    -- 短时预测使鱼群在进入设备范围前逐渐转向。
    local u,v,w = x+.48*f.vx,y+.48*f.vy,z+.48*f.vz
    for j=1,#obstacles do
        local o = obstacles[j]
        if v < o[4]+.32 then
            local dx,dz = u-o[1], w-o[2]
            local d = sqrt(dx*dx+dz*dz)
            if d < o[3]+.38 then
                local lift = 4.6*(o[3]+.38-d)
                local force = lift/max(.07,d)
                a,b,c = a+force*dx,b+.73*lift,c+force*dz
            end
        end
    end
    -- 沿实测链形求预测点到每段的最近位置。跨段时保留连续的避让方向。
    local best, nx, nz = 1.21, 0, 0
    for j=2,#links do
        local p,q = links[j-1],links[j]
        local ex,ey,ez = q[1]-p[1], q[2]-p[2], q[3]-p[3]
        local dx,dy,dz = u-p[1], v-p[2], w-p[3]
        local t = max(0,min(1,(dx*ex+dy*ey+dz*ez)/max(.0001,ex*ex+ey*ey+ez*ez)))
        dx,dy,dz = dx-t*ex,dy-t*ey,dz-t*ez
        local d2 = dx*dx+dy*dy+dz*dz
        if d2 < best then best,nx,nz = d2,dx,dz end
    end
    if best < 1.21 then
        local force = 2.1*(1.21-best)/max(.03,best)
        a,c = a+force*nx,c+force*nz
    end
    -- 锚链沿水流方向展开，转向前先给侧摆留出空间。
    local reachX, reachZ = 2.45, 1.995
    local s = max(0,min(1,(reachX*u+reachZ*w)/(reachX*reachX+reachZ*reachZ)))
    local rx, rz = u-reachX*s, w-reachZ*s
    local span = max(.04, rx*rx+rz*rz)
    if span < 1.28 then
        local push = 1.92*(1.28-span)/span
        a,c = a+push*rx,c+push*rz
    end
    local ex,ey,ez = u-eye[1], v-eye[2], w-eye[3]
    local range = max(.08,ex*ex+ey*ey+ez*ez)
    if range < 2.8 then
        local force = 3.6*(2.8-range)/range
        a,b,c = a+force*ex,b+force*ey,c+force*ez
    end
    b = b+max(0,-8.84-v)*6.8
    -- 限制低速急转时的角速度，防止朝向突然反转。
    local acceleration = min(3.25, 4*sqrt(f.vx*f.vx+f.vy*f.vy+f.vz*f.vz))
    local k = min(1.,acceleration/sqrt(max(.00001,a*a+b*b+c*c)))
    f.ax,f.ay,f.az = k*a,k*b,k*c
end

function update(dt)
    time = time+dt
    local eye = camera:get(transform,"translation")
    local links = {}
    for j=1,#chain do links[j] = chain[j]:get(transform,"translation") end
    for i=1,count do steer(i, eye, links) end
    for i=1,count do
        local f = school[i]
        local vx,vy,vz = f.vx+dt*f.ax, f.vy+dt*f.ay, f.vz+dt*f.az
        -- 转向时维持巡游速度，保留转弯半径。
        local speed = sqrt(max(.00001,vx*vx+vy*vy+vz*vz))
        local k = max(.45,min(1.79,speed))/speed
        f.vx,f.vy,f.vz = k*vx,k*vy,k*vz
        f.x,f.y,f.z = f.x+dt*f.vx,f.y+dt*f.vy,f.z+dt*f.vz
        write(f)
    end
end
