// Positions use the local tangent frame, including the shadow map's snapped origin.
layout(binding=13) uniform sampler2D groundVisibility;
vec3 sunTransmission(vec3 p) {
    if(cloud.temporal.w<.5)
        return mix(vec3(1.,.77,.57),vec3(1.),smoothstep(.1,.76,cloud.sun.y))*smoothstep(-.06,.01,cloud.sun.y);
    vec2 shell=cloud.atmosphereShell;
    vec3 radial=p+vec3(0.,shell.x,0.);
    float radius=length(radial);
    float h=(dot(p,p)+2.*shell.x*p.y)/(radius+shell.x);
    return sampleAtmosphereTransmittance(atmosphereTransmittance,shell,h,dot(radial,cloud.sun.xyz)/radius);
}

// A thin ice layer follows the curvature of the lower cloud deck.
void iceLayer(vec3 eye,vec3 ray,float limit,vec3 airlight,inout vec3 L,inout float T,inout float moment){
    if(T<.02 || cloud.layer.z<=0. || cloud.curvature.z<=0.)return;
    float h=cloud.layer.x+cloud.layer.y+5800.;
    float t;
    if(cloud.curvature.x>0.){
        vec2 roots=sphereRoots(eye,ray,h);
        if(roots.x>roots.y)return;
        t=roots.x>0.?roots.x:roots.y;
        vec2 ground=sphereRoots(eye,ray,0.);
        if(ground.x>=0. && ground.y>=ground.x && t>ground.x)return;
    }else{
        if(abs(ray.y)<1e-5)return;
        t=(h-eye.y)/ray.y;
    }
    if(t<0. || t>=min(limit,74000.))return;
    vec3 p=eye+t*ray;
    vec2 wind=cloud.wind.xy;
    vec2 along=length(wind)>.01?normalize(wind):vec2(1.,0.);
    vec2 q=mat2(along.x,-along.y,along.y,along.x)*(p.xz-wind*cloud.eyeTime.w*2.3);
    vec3 weather=textureLod(weatherMap,q/90000.+.15,0.).rgb;
    vec3 curl=textureLod(detailNoise,vec3(q/13200.,.61),0.).rgb-.5;
    // Long, curved fallstreaks with shorter ice fibres along the wind shear.
    q.y+=2350.*(weather.g-.5)+920.*(weather.r-.5)+715.*curl.r+90.*curl.b;
    vec3 streak=textureLod(detailNoise,vec3(q/vec2(10300.,5400.),.26),0.).rgb;
    float fibre=textureLod(detailNoise,vec3(q/vec2(4900.,1430.),streak.g*.08+.55),0.).r;
    float veil=smoothstep(.46,.77,weather.r*.66+weather.b*.34)
              *smoothstep(.26,.80,streak.r+.32*(fibre-.45)+.26*curl.g);
    float alpha=min(1.,cloud.layer.w*1000.)*.26*veil*min(1.,cloud.curvature.z*cloud.layer.z*2.)*(1.-smoothstep(15500.,59000.,t));
    float weight=T*alpha;
    vec3 sun=cloud.irradiance.rgb*sunTransmission(p);
    L+=weight*(airlight*.83+sun*(.13+.06*hg(dot(ray,cloud.sun.xyz),.65)));
    moment+=weight*t;
    T*=1.-alpha;
}

// The shadow map stores the column transmittance at y=0. Project the entire
// observer segment along sunlight, then integrate air below the cloud base.
void gapLight(vec3 eye,vec3 ray,float limit,float jitter,inout vec3 L,inout float T,inout float moment){
    float mu=dot(ray,cloud.sun.xyz);
    if(cloud.layer.w<=0. || cloud.sun.y<.045 || mu<.5 || eye.y>=cloud.layer.x || ray.y<.003 || cloud.layer.z<=0. || cloud.curvature.z<=0.)return;
    float distance=min(min(8000.,limit),(cloud.layer.x-eye.y)/ray.y);
    vec2 slope=cloud.sun.xz/max(.045,cloud.sun.y);
    vec2 base=(eye.xz-eye.y*slope-shadowCenter())/cloud.shadow.x;
    vec2 delta=(ray.xz-ray.y*slope)*(distance/cloud.shadow.x);
    float lit=0.,shade=0.;
    const int samples=24;
    for(int i=0;i<samples;++i){
        float stratum=fract(jitter+float(i)*.56984029);
        float t=(float(i)+.04+.92*stratum)/float(samples);
        vec2 q=base+delta*t;
        float inside=1.-smoothstep(.40,.50,max(abs(q.x),abs(q.y)));
        float visibility=textureLod(groundVisibility,.5+q,0.).r;
        float weight=inside*exp(-distance*t/3600.);
        lit+=weight*visibility;
        shade+=weight*(1.-visibility);
    }
    float power=smoothstep(.045,.14,cloud.sun.y)*smoothstep(.003,.082,ray.y)*smoothstep(.5,.91,mu);
    float path=distance*power/float(samples);
    // In shadow, remove the forward-scattered sunlight already carried by the sky LUT.
    float contrast=clamp(cloud.layer.w*125.,.0,1.);
    float tau=path*shade*mix(.00016,.00049,contrast);
    float transmittance=exp(-tau);
    L=L*transmittance+path*lit*mix(.000037,.000205,contrast)*hg(mu,.59)*cloud.irradiance.rgb*sunTransmission(eye);
    moment=moment*transmittance+(1.-transmittance)*.5*distance;
    T*=transmittance;
}
