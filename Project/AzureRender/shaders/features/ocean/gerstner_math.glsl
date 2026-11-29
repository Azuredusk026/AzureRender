// This scalar contract is compiled as both GLSL and C++. Directions and derivatives
// are in the world XZ plane. Positive phase velocity follows the wave direction.
#ifdef __cplusplus
#define OCEAN_INOUT(T) T&
#define OCEAN_SIN std::sin
#define OCEAN_COS std::cos
#define OCEAN_INLINE inline
#else
#define OCEAN_INOUT(T) inout T
#define OCEAN_SIN sin
#define OCEAN_COS cos
#define OCEAN_INLINE
#endif
struct GerstnerWave { float dx,dz,k,omega,amplitude,horizontal,phase,padding; };
struct WaveSurface {float x,y,z,dxx,dyx,dzx,dxz,dyz,dzz;};
OCEAN_INLINE void addGerstnerWave(GerstnerWave w,float x,float z,float seconds,OCEAN_INOUT(WaveSurface) s) {
    float phase=w.k*(w.dx*x+w.dz*z)-w.omega*seconds+w.phase;
    float c=OCEAN_COS(phase),sn=OCEAN_SIN(phase);
    s.x+=w.horizontal*c*w.dx;s.z+=w.horizontal*c*w.dz;s.y+=w.amplitude*sn;
    float compression=-w.horizontal*w.k*sn, slope=w.amplitude*w.k*c;
    s.dxx+=compression*w.dx*w.dx;s.dzz+=compression*w.dz*w.dz;
    s.dxz+=compression*w.dx*w.dz;s.dzx+=compression*w.dx*w.dz;
    s.dyx+=slope*w.dx;s.dyz+=slope*w.dz;
}
#undef OCEAN_INOUT
#undef OCEAN_SIN
#undef OCEAN_COS
#undef OCEAN_INLINE
