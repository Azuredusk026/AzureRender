layout(std430,binding=0) readonly buffer CloudFrame {
    mat4 vp,previousVP,inverseVP;
    vec4 eyeTime, layer, wind, sun, irradiance, temporal, curvature, scattering, tint, shadow;
} cloud;
layout(binding=1) uniform sampler3D shapeNoise;
layout(binding=2) uniform sampler3D detailNoise;
vec2 shadowCenter(){float cell=cloud.shadow.x/128.;return floor(cloud.eyeTime.xz/cell)*cell;}
float altitude(vec3 world){
    float R=cloud.curvature.x;if(R<=0.)return world.y;
    float q=dot(world,world)+2.*R*world.y;
    return q/(sqrt(max(0.,R*R+q))+R);
}
// Roots relative to the tangent-plane origin avoid subtracting two squared planetary radii.
vec2 sphereRoots(vec3 eye,vec3 ray,float h){
    float R=cloud.curvature.x;
    float b=dot(eye,ray)+R*ray.y,c=dot(eye,eye)+2.*R*(eye.y-h)-h*h;
    float disc=b*b-c;
    if(disc<0.)return vec2(1.,-1.);
    float q=-b-(b>=0.?sqrt(disc):-sqrt(disc));
    if(abs(q)<.00001)return vec2(-b);
    float second=c/q;
    return vec2(min(q,second),max(q,second));
}
float densityAt(vec3 world) {
    float height=(altitude(world)-cloud.layer.x)/cloud.layer.y;
    if(height<=0.||height>=1.||cloud.layer.z<=0.)return 0.;
    vec3 point=world-vec3(cloud.wind.x,0.,cloud.wind.y)*cloud.eyeTime.w;
    point.xz-=cloud.wind.xy*height*cloud.curvature.y*80.;
    float shape=textureLod(shapeNoise,point/18000.,0.).r;
    if(shape<=.82-.65*cloud.layer.z)return 0.;
    float erosion=textureLod(detailNoise,point/3200.,0.).r;
    float envelope=smoothstep(0.,.16,height)*(1.-smoothstep(.58,1.,height));
    return clamp((shape-(.82-.65*cloud.layer.z))*3.4-.22*(1.-erosion),0.,1.)*envelope*cloud.curvature.z;
}
vec2 slab(vec3 eye,vec3 ray,float limit){
    if(cloud.curvature.x>0.){
        vec2 outer=sphereRoots(eye,ray,cloud.layer.x+cloud.layer.y),inner=sphereRoots(eye,ray,cloud.layer.x);
        if(outer.y<outer.x)return vec2(0.);
        float front=max(0.,outer.x),back=min(limit,outer.y);
        if(inner.y>=inner.x && inner.y>front){
            if(inner.x>front)back=min(back,inner.x);
            else front=max(front,inner.y);
        }
        // The solid planet occludes the far side of the shell.
        vec2 ground=sphereRoots(eye,ray,0.);
        if(ground.y>=ground.x && ground.x>=0.)back=min(back,ground.x);
        return vec2(front,back);
    }
    if(abs(ray.y)<.00001) return eye.y>=cloud.layer.x && eye.y<=cloud.layer.x+cloud.layer.y ? vec2(0.,limit):vec2(0.);
    vec2 ends=(vec2(cloud.layer.x,cloud.layer.x+cloud.layer.y)-eye.y)/ray.y;
    return vec2(max(0.,min(ends.x,ends.y)),min(limit,max(ends.x,ends.y)));
}
float extinction(float rho,float distanceMeters){return exp(-rho*cloud.layer.w*distanceMeters);}
