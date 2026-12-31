#include "ViewportTools.hpp"
#include <cmath>

namespace azurerender::material_graph {
namespace {
using Color=std::array<float,4>;
constexpr Color inner{.32F,.71F,1.F,1.F}, outer{1.F,.68F,.22F,.85F};
constexpr float pi=3.14159265F;
}

Lines bounds(const Volume& v,const std::string& node) {
    Lines result;
    if (v.shape==Volume::Shape::Global) return result;
    const auto line = [&](Value a,Value b,Color color) {
        for (int k=0;k<3;++k) {
            a[k]+=v.center[k]; b[k]+=v.center[k];
            if (!std::isfinite(a[k]) || !std::isfinite(b[k])) return;
        }
        result.push_back({a,b,color,node});
    };
    const auto ring = [&](int i,int j,float r,Color color) {
        Value last{};
        last[i]=r;
        for (int s=1;s<=32;++s) {
            Value point{};
            point[i]=r*std::cos(pi*s/16);
            point[j]=r*std::sin(pi*s/16);
            line(last,point,color);
            last=point;
        }
    };
    for (int axis=0;axis<3;++axis) {
        const int i=(axis+1)%3,j=(axis+2)%3;
        if (v.shape==Volume::Shape::Sphere) {
            ring(i,j,v.radius,inner);
            if (v.blendDistance>0) ring(i,j,v.radius+v.blendDistance,outer);
            continue;
        }
        for (const float u:{-1.F,1.F}) for (const float w:{-1.F,1.F}) {
            const auto edge = [&](float a,float b,Color color) {
                auto p=v.halfExtents;
                p[i]=u*(p[i]+a);
                p[j]=w*(p[j]+b);
                auto q=p;
                q[axis]*=-1;
                line(p,q,color);
            };
            edge(0,0,inner);
            const auto d=v.blendDistance;
            if (d<=0) continue;
            // The runtime computes distance to the nearest box surface.
            // Join the offset face outlines by quarter circles at each corner.
            edge(d,0,outer);
            edge(0,d,outer);
            for (float side:{-1.F,1.F}) {
                Value last{};
                for (int k=0;k<=5;++k) {
                    auto p=v.halfExtents;
                    p[axis]*=side;
                    p[i]=u*(p[i]+d*std::cos(pi*k/10));
                    p[j]=w*(p[j]+d*std::sin(pi*k/10));
                    if (k) line(last,p,outer);
                    last=p;
                }
            }
        }
    }
    return result;
}
}
