// The two perpendicular grooves of a cross-screen filter form a pair
// of orthogonal diffraction lines. Integrate the central lobe over the
// finite solar disk and use a smooth spectral envelope for the wings.
vec3 solarDiffraction(vec2 uv,vec4 image){
    vec2 size=vec2(textureSize(sceneDepth,0));
    vec2 pixel=(uv-image.xy)*size;
    float r=image.z;
    float distance=length(pixel);
    float reach=min(.22*size.y,17.*r);
    if(distance>reach || min(abs(pixel.x),abs(pixel.y))>r*2.5+2.)return vec3(0.);
    float visibility=0.;
    const vec2 taps[5]=vec2[5](vec2(0.),vec2(.58,0.),vec2(-.58,0.),vec2(0.,.58),vec2(0.,-.58));
    for(int i=0;i<5;i++){
        vec2 q=image.xy+taps[i]*r/size;
        float uncovered=textureLod(sceneDepth,q,0.).r>=.999999?1.:0.;
        float T=p.sun.w>.5?textureLod(cloudTransmittance,q,0.).a:1.;
        visibility+=uncovered*T*.2;
    }
    if(visibility<=.012)return vec3(0.);
    vec3 source=sampleAtmosphereTransmittance(opticalTable,p.shell.xy,p.shell.z,p.sun.y)*p.solar.rgb;
    float radial=distance/max(.75,r);
    float width=.68+r*(.18+.26*exp(-radial*.35));
    vec2 phase=pixel/width;
    vec2 core=1./(1.+phase*phase);
    float arm=dot(core,vec2(1.))*(1.-smoothstep(.43,1.,distance/reach));
    float envelope=1./(1.+.20*radial+.060*radial*radial);
    float response=smoothstep(.012,.39,visibility)*sqrt(visibility);
    return source*response*image.w*(.68*arm*envelope);
}
