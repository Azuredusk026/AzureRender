#ifndef AZURE_SPATIAL_ANTIALIASING
#define AZURE_SPATIAL_ANTIALIASING
// Edge decisions use a perceptual approximation; color filtering stays linear.
float spatialLuma(vec3 color){return sqrt(max(dot(color,vec3(.299,.587,.114)),0.0));}
float spatialLumaAt(sampler2D source,vec2 uv){return spatialLuma(textureLod(source,uv,0).rgb);}
vec3 spatialEdgeResolve(sampler2D source,vec2 uv){
    vec2 pixel=1.0/vec2(textureSize(source,0));
    vec3 center=textureLod(source,uv,0).rgb;
    float m=spatialLuma(center);
    vec3 cn=textureLod(source,uv+vec2(0,-pixel.y),0).rgb;
    float n=spatialLuma(cn);
    vec3 cs=textureLod(source,uv+vec2(0,pixel.y),0).rgb;
    float s=spatialLuma(cs);
    vec3 cw=textureLod(source,uv+vec2(-pixel.x,0),0).rgb;
    float w=spatialLuma(cw);
    vec3 ce=textureLod(source,uv+vec2(pixel.x,0),0).rgb;
    float e=spatialLuma(ce);
    float low=min(m,min(min(n,s),min(w,e))),high=max(m,max(max(n,s),max(w,e)));
    float range=high-low;
    if(range<max(.0312,high*.125))return center;
    vec3 cnw=textureLod(source,uv-pixel,0).rgb;
    float nw=spatialLuma(cnw);
    vec3 cne=textureLod(source,uv+vec2(pixel.x,-pixel.y),0).rgb;
    float ne=spatialLuma(cne);
    vec3 csw=textureLod(source,uv+vec2(-pixel.x,pixel.y),0).rgb;
    float sw=spatialLuma(csw);
    vec3 cse=textureLod(source,uv+pixel,0).rgb;
    float se=spatialLuma(cse);
    // After reversing the middle term, both signed sums are identical:
    // corners + 4*m - 2*(n+s+w+e). When all six terms share a sign,
    // absolute scores tie exactly, even if FP32 accumulation disagrees.
    vec3 row=vec3(nw+sw-2*w,-2*(n+s-2*m),ne+se-2*e);
    vec3 column=vec3(nw+ne-2*n,-2*(w+e-2*m),sw+se-2*s);
    bool tie=all(greaterThanEqual(min(row,column),vec3(0))) ||
             all(lessThanEqual(max(row,column),vec3(0)));
    float horizontal=abs(row.x)+abs(row.y)+abs(row.z);
    float vertical=abs(column.x)+abs(column.y)+abs(column.z);
    bool alongX=tie || horizontal>=vertical;
    float negative=alongX?n:w,positive=alongX?s:e;
    float gradientNegative=abs(negative-m),gradientPositive=abs(positive-m);
    bool chooseNegative=gradientNegative>=gradientPositive;
    float gradient=max(gradientNegative,gradientPositive);
    float boundary=(m+(chooseNegative?negative:positive))*.5;
    vec2 across=alongX?vec2(0,pixel.y):vec2(pixel.x,0);
    if(chooseNegative)across=-across;
    vec2 tangent=alongX?vec2(pixel.x,0):vec2(0,pixel.y);
    vec2 start=uv+across*.5;
    vec2 a=start-tangent,b=start+tangent;
    float la=spatialLumaAt(source,a)-boundary,lb=spatialLumaAt(source,b)-boundary;
    bool foundA=abs(la)>=gradient*.25,foundB=abs(lb)>=gradient*.25;
    const float steps[10]=float[](1,1,1,1.5,2,2,2,4,8,8);
    for(int i=0;i<10;++i){
        if(foundA&&foundB)break;
        if(!foundA){a-=tangent*steps[i];la=spatialLumaAt(source,a)-boundary;foundA=abs(la)>=gradient*.25;}
        if(!foundB){b+=tangent*steps[i];lb=spatialLumaAt(source,b)-boundary;foundB=abs(lb)>=gradient*.25;}
    }
    float distanceA=alongX?uv.x-a.x:uv.y-a.y,distanceB=alongX?b.x-uv.x:b.y-uv.y;
    bool nearerA=distanceA<distanceB;
    float edgeOffset=.5-min(distanceA,distanceB)/max(distanceA+distanceB,1e-8);
    if(((nearerA?la:lb)<0)==((m-boundary)<0))edgeOffset=0;
    float average=((n+s+w+e)*2+nw+ne+sw+se)/12;
    float subpixel=clamp(abs(average-m)/range,0,1);
    subpixel=subpixel*subpixel*(3-2*subpixel);
    subpixel=subpixel*subpixel*.75;
    // A straight pixel-aligned boundary already has stable coverage. Apply
    // subpixel smoothing where neighboring rows/columns reveal a stair step.
    float tangentContrast=alongX?max(abs(nw-ne),abs(sw-se)):max(abs(nw-sw),abs(ne-se));
    subpixel*=clamp(tangentContrast/range,0,1);
    float offset=max(edgeOffset,subpixel);
    vec3 directional=textureLod(source,uv+across*offset,0).rgb;
    // Only local extrema across both axes have ambiguous edge coverage.
    // A straight edge has a matching axial neighbor and zero isolation.
    float lower=min(min(n,s),min(w,e)),upper=max(max(n,s),max(w,e));
    float isolated=max(0.,max(lower-m,m-upper))/range;
    float agreement=min(horizontal,vertical)/max(max(horizontal,vertical),1e-6);
    float blend=isolated*agreement*agreement;
    // A separable tent integrated over a pixel has weights [1,6,1]/8.
    // Scale its off-center mass by separation from all eight neighbors.
    lower=min(lower,min(min(nw,ne),min(sw,se)));
    upper=max(upper,max(max(nw,ne),max(sw,se)));
    float separation=max(0.,max(lower-m,m-upper))/range;
    vec3 ring=(6.*(cn+cs+cw+ce)+cnw+cne+csw+cse)/28.;
    vec3 balanced=mix(directional,mix(center,ring,offset),blend);
    return mix(balanced,ring,(7./16.)*separation*agreement);
}
#endif
