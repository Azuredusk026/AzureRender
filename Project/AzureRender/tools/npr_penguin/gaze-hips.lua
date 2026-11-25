-- Apply the Avatar's gaze-driven hips adjustment before its persistent local bone delta.
local function apply_gaze_hips(plank, samples, gaze)
    local key = math.min(1, math.max(0, gaze)) * (#samples-1)
    local lower = math.floor(key)
    local a, b = samples[lower+1], samples[math.min(lower+2,#samples)]
    local f = key-lower
    local q = {}
    for i=1,7 do q[i] = a[i]+(b[i]-a[i])*f end
    local x,y,z,w = q[1],q[2],q[3],q[4]
    local norm = math.sqrt(x*x+y*y+z*z+w*w)
    x,y,z,w = x/norm,y/norm,z/norm,w/norm
    local bx,by,bz,bw = plank[1],plank[2],plank[3],plank[4]
    return {w*bx+x*bw+y*bz-z*by, w*by-x*bz+y*bw+z*bx,
            w*bz+x*by-y*bx+z*bw, w*bw-x*bx-y*by-z*bz,
            plank[5]+q[5],plank[6]+q[6],plank[7]+q[7]}
end
