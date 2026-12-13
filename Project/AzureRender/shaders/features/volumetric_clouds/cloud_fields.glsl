#include "cloud_frame.glsl"
layout(binding=1) uniform sampler3D shapeNoise;
layout(binding=2) uniform sampler3D detailNoise;
layout(binding=WEATHER_BINDING) uniform sampler2D weatherMap;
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
float cloudBase(vec3 world,out vec3 point,out float height,bool meanErosionOnly) {
    height=(altitude(world)-cloud.layer.x)/cloud.layer.y;
    if(height<=0.||height>=1.||cloud.layer.z<=0.)return 0.;
    point=world-vec3(cloud.wind.x,0.,cloud.wind.y)*cloud.eyeTime.w;
    point.xz-=cloud.wind.xy*height*cloud.curvature.y*80.;
    float horizontalFrequency=cloud.scattering.z;
    vec3 weather=textureLod(weatherMap,point.xz*sqrt(horizontalFrequency)/32000.+vec2(.29,.42),0.).rgb;
    float top=(.48+.52*weather.g)*(.24+.76*weather.b);
    float envelope=smoothstep(0.,.055,height)*(1.-smoothstep(top*.50,top,height));
    float scale=envelope*mix(.55,1.12,weather.b);
    float threshold=clamp(.84-.40*cloud.layer.z+.68*(.53-weather.r),.08,.91);
    // Both normalized shape channels are bounded by one.
    float upperBody=scale*(1.+.16*(1.-.48));
    if(upperBody<=threshold)return 0.;
    if(meanErosionOnly){
        // With no resolved detail the full erosion is known before either 3D lookup.
        float meanErosion=.50*((.24+.17*height)+(.19+.09*height));
        if(upperBody<=threshold+(1.-threshold)*(meanErosion-1e-6))return 0.;
    }
    vec3 shapePoint=point*vec3(horizontalFrequency,1.,horizontalFrequency);
    vec3 warp=textureLod(detailNoise,shapePoint/3100.+.23,0.).rgb-.48;
    vec4 shape=textureLod(shapeNoise,shapePoint*vec3(1.,1.28*pow(horizontalFrequency,.70),1.)/5100.+.16*warp,0.);
    float body=(shape.r+.16*(shape.b-.48))*scale;
    return clamp((body-threshold)/(1.-threshold),0.,1.);
}
float densityAt(vec3 world,float detailWeight) {
    vec3 point;float height;
    float base=cloudBase(world,point,height,detailWeight==0.);
    if(base<=0.)return 0.;
    float grain=.24+.17*height,pockets=.19+.09*height;
    float erosion=.50*(grain+pockets);
    if(detailWeight>0.){
        vec3 detail=textureLod(detailNoise,point/710.,0.).rgb;
        float resolved=grain*(1.-detail.r)+pockets*(1.-smoothstep(.24,.68,detail.b));
        // Increase the contrast of the resolved erosion while preserving its mean.
        resolved=clamp(erosion+1.15*(resolved-erosion),0.,grain+pockets);
        erosion=mix(erosion,resolved,detailWeight);
    }
    return clamp((base-erosion)/(1.-erosion)*cloud.curvature.z*2.8,0.,1.);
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
