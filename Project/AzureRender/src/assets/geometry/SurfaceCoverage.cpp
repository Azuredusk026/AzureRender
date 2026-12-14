#include "SurfaceCoverage.hpp"
#include <manifold/cross_section.h>
#include <manifold/polygon.h>
#include "EmbeddedGltfWriter.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>

namespace azurerender {
namespace {
using P=SurfacePoint;
P sub(P a,const P& b) { for (int i=0;i<3;++i) a[i]-=b[i];return a; }
double dot(const P& a,const P& b) {return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
P cross(const P& a,const P& b) {return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
P unit(P p) {double length=std::sqrt(dot(p,p));for(auto& x:p)x/=length;return p;}
struct Box {
    P lo,hi;
    explicit Box(const P& p):lo(p),hi(p){}
    void add(const P& p){for(int i=0;i<3;++i){lo[i]=std::min(lo[i],p[i]);hi[i]=std::max(hi[i],p[i]);}}
    bool intersects(const Box& b,double tol)const {
        for(int i=0;i<3;++i) if(lo[i]>b.hi[i]+tol || hi[i]<b.lo[i]-tol)return false;
        return true;
    }
};
Box bounds(const SurfaceTriangle& t){Box b(t[0]);b.add(t[1]);b.add(t[2]);return b;}
struct Face {
    const SurfaceTriangle* tri;
    const std::string* owner;
    Box box;
    P normal;
    bool peer;
};
struct Branch {Box box;size_t start,count,left=0,right=0;};
class ReferenceIndex {
    std::vector<Face> faces_;
    std::vector<Branch> tree_;
    size_t split(size_t start,size_t count) {
        Box box=faces_[start].box;
        for(size_t j=start+1;j<start+count;++j){box.add(faces_[j].box.lo);box.add(faces_[j].box.hi);}
        const size_t index=tree_.size();
        tree_.push_back({box,start,count});
        if (count<=12) return index;
        const auto span=sub(box.hi,box.lo);
        const auto axis=std::max_element(span.begin(),span.end())-span.begin();
        const size_t half=count/2;
        std::nth_element(faces_.begin()+start,faces_.begin()+start+half,faces_.begin()+start+count,
            [axis](const Face& a,const Face& b){return a.box.lo[axis]+a.box.hi[axis]<b.box.lo[axis]+b.box.hi[axis];});
        const auto left=split(start,half),right=split(start+half,count-half);
        tree_[index].left=left;tree_[index].right=right;
        return index;
    }
public:
    void add(const std::vector<SurfaceMesh>& meshes,bool peer) {
        for(const auto& mesh:meshes)for(const auto& t:mesh.faces){
            auto n=cross(sub(t[1],t[0]),sub(t[2],t[0]));
            if(dot(n,n)>1e-24) faces_.push_back({&t,&mesh.node,bounds(t),unit(n),peer});
        }
    }
    void build(){if(!faces_.empty())split(0,faces_.size());}
    template<class F> void visit(const Box& box,double tolerance,size_t& remaining,F&& accept) const {
        if(tree_.empty())return;
        auto charge=[&](){if(!remaining)throw std::invalid_argument("Surface coverage work budget exhausted");--remaining;};
        auto walk=[&](auto&& self,size_t index)->void{
            charge();const auto& branch=tree_[index];
            if(!box.intersects(branch.box,tolerance))return;
            if(branch.left){self(self,branch.left);self(self,branch.right);return;}
            for(size_t i=branch.start;i<branch.start+branch.count;++i){
                charge();if(box.intersects(faces_[i].box,tolerance))accept(faces_[i]);
            }
        };
        walk(walk,0);
    }
};
}
nlohmann::json measureSurfaceCoverage(const std::vector<SurfaceMesh>& candidates,
    const std::vector<SurfaceMesh>& references,double planeTolerance,std::size_t workLimit,bool includePeers,
    ResidualBatch* residual) {
    using Section=manifold::CrossSection;
    using Json=nlohmann::json;
    if (!std::isfinite(planeTolerance) || planeTolerance<0 || planeTolerance>.01 || !workLimit || workLimit>50000000)
        throw std::invalid_argument("Invalid surface coverage tolerance or work limit");
    size_t faceCount=0;
    for(const auto* set:{&candidates,&references})for(const auto& mesh:*set){
        faceCount+=mesh.faces.size();
        if(faceCount>200000)throw std::invalid_argument("Surface coverage exceeds 200000 input triangles");
        for(const auto& t:mesh.faces)for(const auto& p:t)for(double x:p)
            if(!std::isfinite(x) || std::abs(x)>1e7)throw std::invalid_argument("Surface coverage coordinate out of range");
    }
    ReferenceIndex index;index.add(references,false);if(includePeers)index.add(candidates,true);index.build();
    const double strict=std::min(1e-6,planeTolerance);
    size_t remaining=workLimit;
    ResidualBatch output;
    size_t generated=0;
    auto members=Json::array();
    for(const auto& mesh:candidates){
        auto& pieces=output.emplace_back();
        double total=0,nearSum=0,strictSum=0,deferredSliverArea=0;
        auto intact=Json::array();
        std::set<std::string> contributing;
        std::optional<Box> residualBounds;
        unsigned partial=0,degenerate=0;
        for(size_t i=0;i<mesh.faces.size();++i){
            const auto& t=mesh.faces[i];const auto ab=sub(t[1],t[0]),ac=sub(t[2],t[0]);
            const auto normal=cross(ab,ac);const double area=.5*std::sqrt(dot(normal,normal));
            if(area<=1e-12){++degenerate;continue;}
            const auto n=unit(normal),u=unit(ab),v=cross(n,u);
            auto project=[&](const P& p){const auto local=sub(p,t[0]);return manifold::vec2(dot(local,u),dot(local,v));};
            const Section source(manifold::SimplePolygon{project(t[0]),project(t[1]),project(t[2])});
            manifold::Polygons close,exact;
            size_t pairs=0;
            index.visit(bounds(t),planeTolerance,remaining,[&](const Face& f){
                if((f.peer && *f.owner==mesh.node) || std::abs(dot(n,f.normal))<.99999)return;
                double gap=0;
                for(const auto& p:*f.tri)gap=std::max(gap,std::abs(dot(sub(p,t[0]),n)));
                if(gap>planeTolerance)return;
                if(++pairs>512)throw std::invalid_argument("Too many coplanar references for "+mesh.node+" face "+std::to_string(i));
                manifold::SimplePolygon tri;
                for(const auto& p:*f.tri)tri.push_back(project(p));
                if(dot(n,f.normal)<0)std::reverse(tri.begin(),tri.end());
                if((source ^ Section(tri)).Area()<=0)return;
                contributing.insert(*f.owner);close.push_back(tri);
                if(gap<=strict)exact.push_back(std::move(tri));
            });
            // Positive winding makes coincident and overlapping clips a single occupied region.
            const auto unionCost=2*close.size()*close.size();
            if(unionCost>remaining)throw std::invalid_argument("Surface coverage polygon budget exhausted");
            remaining-=unionCost;
            auto unionArea=[&](const manifold::Polygons& paths){
                return paths.empty()?0.:std::clamp((source ^ Section(paths,Section::FillRule::NonZero)).Area(),0.,area);
            };
            const auto nearArea=unionArea(close),strictArea=unionArea(exact);
            if(residual && area-nearArea>1e-5) {
                const auto polygons=(source-Section(close,Section::FillRule::NonZero)).ToPolygons();
                std::vector<manifold::vec2> vertices;
                for(const auto& loop:polygons)vertices.insert(vertices.end(),loop.begin(),loop.end());
                if(vertices.size()>4096 || vertices.size()*vertices.size()>remaining)
                    throw std::invalid_argument("Residual triangulation exceeds work budget");
                remaining-=vertices.size()*vertices.size();
                const auto start=pieces.size();
                double sum=0,sliverArea=0;
                bool oriented=true;
                for(const auto& indices:manifold::Triangulate(polygons)){
                    if(++generated>100000)throw std::invalid_argument("Residual output exceeds 100000 triangles");
                    ResidualFace piece{i,{},{}};
                    for(int j=0;j<3;++j){
                        const auto& xy=vertices.at(indices[j]);
                        const auto c=xy.y/dot(ac,v),b=(xy.x-c*dot(ac,u))/dot(ab,u);
                        piece.weights[j]={1-b-c,b,c};
                        for(int k=0;k<3;++k)piece.world[j][k]=t[0][k]+b*ab[k]+c*ac[k];
                    }
                    const auto& w=piece.world;
                    const auto e=sub(w[1],w[0]),f=sub(w[2],w[0]),g=sub(w[2],w[1]);
                    const auto twice=dot(cross(e,f),n);
                    sum+=twice*.5;
                    if(twice<0)oriented=false;
                    else if(twice<2e-5 || twice<.00025*std::sqrt(std::max({dot(e,e),dot(f,f),dot(g,g)})))
                        sliverArea+=twice*.5;
                    else pieces.push_back(piece);
                }
                // Check the full clipped area, including fragments left unbound.
                if(!oriented || std::abs(sum+nearArea-area)>std::max(1e-7,area*1e-6))pieces.resize(start);
                else deferredSliverArea+=sliverArea;
            }
            total+=area;nearSum+=nearArea;strictSum+=strictArea;
            if(close.empty())intact.push_back(i);
            if(area-nearArea>std::max(1e-10,area*1e-8)){
                if(!close.empty())++partial;
                if(!residualBounds)residualBounds.emplace(t[0]);
                for(const auto& p:t)residualBounds->add(p);
            }
        }
        members.push_back({{"node",mesh.node},{"model",mesh.model},{"faces",mesh.faces.size()},
            {"areaM2",total},{"strictCoveredM2",strictSum},{"nearCoveredM2",nearSum},{"nearResidualM2",total-nearSum},
            {"untouchedFaces",std::move(intact)},{"partialFaces",partial},{"degenerateFaces",degenerate},
            {"contributors",contributing},{"residualFaceBounds",residualBounds?Json({residualBounds->lo,residualBounds->hi}):Json(nullptr)}});
        if(residual)members.back()["deferredWorldSliverM2"]=deferredSliverArea;
    }
    if(residual)*residual=std::move(output);
    return {{"members",members},{"strictPlaneMeters",strict},{"nearPlaneMeters",planeTolerance},
        {"minimumAbsoluteNormalDot",.99999},{"includesPeerVisuals",includePeers},{"workUsed",workLimit-remaining},{"inputFaces",faceCount}};
}
std::string collisionProxyGltf(const std::vector<SurfaceTriangle>& local,const nlohmann::json& provenance) {
    geometry::EmbeddedGltfWriter writer("AzureProcedural/1 Manifold/3.5.2");
    std::vector<float> points;
    std::vector<std::uint32_t> indices;
    for(const auto& t:local)for(const auto& p:t){
        for(double x:p)points.push_back(static_cast<float>(x));
        indices.push_back(static_cast<std::uint32_t>(indices.size()));
    }
    const auto pos=writer.accessor(points,3,"VEC3",true);
    writer.data["asset"]["extras"]["collisionProxy"]=provenance;
    writer.data["scenes"].push_back({{"nodes",{0}}});
    writer.data["nodes"].push_back({{"mesh",0}});
    writer.data["meshes"].push_back({{"primitives",nlohmann::json::array({
        {{"attributes",{{"POSITION",pos}}},{"indices",writer.indices(indices)},{"mode",4}}})}});
    return writer.finish();
}
}
