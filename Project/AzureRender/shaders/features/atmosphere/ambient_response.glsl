// Fraction of daylight available to ambient-lit surfaces. Civil twilight
// fades as the solar source disappears below the local horizon.
float ambientDaylight(vec3 irradiance,float solarElevationSine){
    float source=dot(irradiance,vec3(.2126,.7152,.0722));
    float visible=smoothstep(-.20,.01,solarElevationSine);
    float diffuse=visible*visible*min(1.,source);
    return mix(.115,1.,diffuse);
}
