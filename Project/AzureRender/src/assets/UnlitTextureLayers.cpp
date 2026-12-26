#include "assets/UnlitTextureLayers.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

namespace azurerender {
namespace {
using Json=nlohmann::json;
[[noreturn]] void invalid(const std::string& field) {throw std::invalid_argument("Invalid unlit texture layers: "+field);}
void fields(const Json& value,std::initializer_list<const char*> names,const char* field,
    std::initializer_list<const char*> optional={}) {
    if(!value.is_object()||value.size()<names.size()||value.size()>names.size()+optional.size())invalid(field);
    for(const char* name:names)if(!value.contains(name))invalid(std::string(field)+"."+name);
    for(const auto& entry:value.items()) {
        bool known=false;for(const char* name:names)known|=entry.key()==name;
        for(const char* name:optional)known|=entry.key()==name;
        if(!known)invalid(std::string(field)+"."+entry.key());
    }
}
float scalar(const Json& value,const char* name,float minimum=-std::numeric_limits<float>::max(),float maximum=std::numeric_limits<float>::max()) {
    if(!value.is_number())invalid(name);
    const double number=value.get<double>();
    if(!std::isfinite(number)||number<minimum||number>maximum)invalid(name);
    return static_cast<float>(number);
}
template<std::size_t N> std::array<float,N> vector(const Json& value,const char* name) {
    if(!value.is_array()||value.size()!=N)invalid(name);
    std::array<float,N> result{};
    for(std::size_t i=0;i<N;++i)result[i]=scalar(value[i],name);
    return result;
}
bool integer(const Json& value) {return value.is_number_integer();}
float saturate(float value) {return std::clamp(value,0.F,1.F);}
void finite(float value,const char* name) {if(!std::isfinite(value))invalid(name);}
std::array<float,4> sample(std::array<float,4> rgba,UnlitTextureLayer::SampleMode mode) {
    for(float v:rgba)finite(v,"sample");
    return mode==UnlitTextureLayer::SampleMode::RedAsAlpha?std::array<float,4>{1,1,1,rgba[0]}:rgba;
}
void textureIndex(const Json& input,UnlitTextureLayer& layer,std::size_t textureCount) {
    const auto& texture=input.at("texture");
    if(!integer(texture)||texture.get<double>()<0||texture.get<double>()>=static_cast<double>(textureCount)
        ||texture.get<double>()>std::numeric_limits<int>::max())invalid("layer.texture");
    layer.texture=texture.get<int>();
}
void textureUv(const Json& input,UnlitTextureLayer& layer,std::size_t textureCount) {
    textureIndex(input,layer,textureCount);
    const auto& uv=input.at("uv");fields(uv,{"set","scaleOffset","rotation","speed"},"layer.uv");
    if(!integer(uv.at("set"))||uv.at("set")!=0)invalid("layer.uv.set");
    layer.scaleOffset=vector<4>(uv.at("scaleOffset"),"layer.uv.scaleOffset");
    layer.rotation=vector<4>(uv.at("rotation"),"layer.uv.rotation");
    layer.speed=vector<2>(uv.at("speed"),"layer.uv.speed");
}
UnlitTextureLayers::WorldRectangle worldRectangle(const Json& source) {
    fields(source,{"origin","edgeU","edgeV"},"coverageLayer.worldRectangle");
    UnlitTextureLayers::WorldRectangle rectangle;
    rectangle.origin=vector<3>(source.at("origin"),"worldRectangle.origin");
    const auto u=vector<3>(source.at("edgeU"),"worldRectangle.edgeU");
    const auto v=vector<3>(source.at("edgeV"),"worldRectangle.edgeV");
    const auto dot=[](auto a,auto b){return double(a[0])*b[0]+double(a[1])*b[1]+double(a[2])*b[2];};
    const auto cross=[](auto a,auto b){return std::array<double,3>{
        double(a[1])*b[2]-double(a[2])*b[1],double(a[2])*b[0]-double(a[0])*b[2],double(a[0])*b[1]-double(a[1])*b[0]};};
    const auto n=cross(u,v);
    const double areaSquared=dot(n,n);
    if(areaSquared<=1e-12*dot(u,u)*dot(v,v))invalid("degenerate worldRectangle");
    const auto du=cross(v,n),dv=cross(n,u);
    for(unsigned i=0;i<3;++i){
        rectangle.normal[i]=static_cast<float>(n[i]/std::sqrt(areaSquared));
        rectangle.dualU[i]=static_cast<float>(du[i]/areaSquared);
        rectangle.dualV[i]=static_cast<float>(dv[i]/areaSquared);
        finite(rectangle.dualU[i],"worldRectangle.edgeU");finite(rectangle.dualV[i],"worldRectangle.edgeV");
    }
    return rectangle;
}
void layerSample(const Json& input,UnlitTextureLayer& layer,std::size_t textureCount) {
    if(input.contains("worldRectangle"))textureIndex(input,layer,textureCount);
    else textureUv(input,layer,textureCount);
    if(input.at("sampleMode")=="red-as-alpha")layer.sampleMode=UnlitTextureLayer::SampleMode::RedAsAlpha;
    else if(input.at("sampleMode")!="rgba")invalid("layer.sampleMode");
}
UnlitTextureLayers::NoiseBand parseNoiseBand(const Json& input) {
    fields(input,{"role","sampleMode","heights","lowerColor","upperColor","phaseSpeeds","peak",
                  "contrast","frequency","cellDensity","displacement","reflectZ"},"noiseBand");
    if(input.at("role")!="base"||!input.at("reflectZ").is_boolean())invalid("noiseBand role or axis");
    UnlitTextureLayers::NoiseBand band;
    band.heights=vector<2>(input.at("heights"),"noiseBand.heights");
    band.lowerColor=vector<3>(input.at("lowerColor"),"noiseBand.lowerColor");
    band.upperColor=vector<3>(input.at("upperColor"),"noiseBand.upperColor");
    band.phaseSpeeds=vector<3>(input.at("phaseSpeeds"),"noiseBand.phaseSpeeds");
    band.peak=scalar(input.at("peak"),"noiseBand.peak");
    band.contrast=scalar(input.at("contrast"),"noiseBand.contrast");
    band.frequency=scalar(input.at("frequency"),"noiseBand.frequency");
    band.cellDensity=scalar(input.at("cellDensity"),"noiseBand.cellDensity");
    band.displacement=scalar(input.at("displacement"),"noiseBand.displacement");
    band.reflectZ=input.at("reflectZ").get<bool>();
    return band;
}
void validateNoiseBand(const UnlitTextureLayers& profile) {
    const auto& band=*profile.noiseBand;
    const auto inside=[](float value,float lo,float hi){return value>=lo&&value<=hi;};
    if(!profile.present||profile.layerCount<1||profile.layerCount>2
        ||profile.submission!=UnlitTextureLayers::Submission::Transparent
        ||profile.baseUvDistortion.present||profile.layers[0].texture!=-1
        ||profile.layers[0].role!=UnlitTextureLayer::Role::Base
        ||profile.layers[0].sampleMode!=UnlitTextureLayer::SampleMode::Rgba)
        invalid("noiseBand requires a transparent base without a texture or UV distortion");
    if(!inside(band.peak,0.001F,0.999F)||!inside(band.contrast,0,1)
        ||!inside(band.frequency,0.0001F,1024)||!inside(band.cellDensity,0.0001F,1024)
        ||!inside(band.displacement,0,1024)||!inside(profile.clockRate,-1024,1024)
        ||!inside(profile.clockOffsetSeconds,-1e6F,1e6F))invalid("noiseBand range");
    const float peak=band.heights[0]+band.peak*(band.heights[1]-band.heights[0]);
    if(!(band.heights[0]>=-1e6F&&band.heights[0]<peak&&peak<band.heights[1]&&band.heights[1]<=1e6F))
        invalid("noiseBand requires two ordered heights and a representable peak");
    for(unsigned axis=0;axis<3;++axis)
        if(!inside(band.lowerColor[axis],0,64)||!inside(band.upperColor[axis],0,64)
            ||!inside(band.phaseSpeeds[axis],-1024,1024))invalid("noiseBand color or speed");
}
}
UnlitTextureLayers parseUnlitTextureLayers(const Json& source,std::size_t textureCount) {
    fields(source,{"schemaVersion","lighting","layers","tint","blendTint","clock","softIntersection","highlightExpansion","postExposureWeight","globalColorWeight"},"surface",{"viewDepthFade","vertexColor","viewCoverage","composite","coverageLayer","baseUvDistortion","fogMode","depthCompare","submission","colorBlendResponse"});
    if(!integer(source.at("schemaVersion"))||source.at("schemaVersion")!=2||source.at("lighting")!="unlit")invalid("schemaVersion or lighting");
    const auto& layers=source.at("layers");
    if(!layers.is_array()||layers.empty()||layers.size()>2)invalid("layers");
    UnlitTextureLayers result;result.layerCount=static_cast<unsigned>(layers.size());
    if(source.contains("submission")) {
        if(source.at("submission")=="opaque-overlay")result.submission=UnlitTextureLayers::Submission::OpaqueOverlay;
        else if(source.at("submission")=="projected-history")result.submission=UnlitTextureLayers::Submission::ProjectedHistory;
        else if(source.at("submission")=="projected-reflection")result.submission=UnlitTextureLayers::Submission::ProjectedReflection;
        else if(source.at("submission")!="transparent")invalid("submission");
    }
    if(source.contains("colorBlendResponse")) {
        if(source.at("colorBlendResponse")=="attenuate-emission")result.attenuateColorBlend=true;
        else if(source.at("colorBlendResponse")!="none")invalid("colorBlendResponse");
    }
    if(source.contains("depthCompare")) {
        if(source.at("depthCompare")=="less-or-equal")result.depthCompare=UnlitTextureLayers::DepthCompare::LessOrEqual;
        else if(source.at("depthCompare")!="less")invalid("depthCompare");
    }
    if(source.contains("fogMode")){
        if(source.at("fogMode")=="scene")result.fogMode=UnlitTextureLayers::FogMode::Scene;
        else if(source.at("fogMode")!="none")invalid("fogMode");
    }
    if(source.contains("composite")) {
        if(source.at("composite")=="additive")result.composite=UnlitTextureLayers::Composite::Additive;
        else if(source.at("composite")!="alpha")invalid("composite");
    }
    for(unsigned i=0;i<result.layerCount;++i) {
        const auto& input=layers[i];auto& layer=result.layers[i];
        if(i==0&&input.contains("sampleMode")&&input.at("sampleMode")=="noise-band") {
            result.noiseBand=parseNoiseBand(input);
            continue;
        }
        fields(input,{"role","texture","sampleMode","uv"},"layer");
        if(i==0) {if(input.at("role")!="base")invalid("first layer role");}
        else if(input.at("role")=="mask")layer.role=UnlitTextureLayer::Role::Mask;
        else if(input.at("role")=="blend")layer.role=UnlitTextureLayer::Role::Blend;
        else invalid("second layer role");
        layerSample(input,layer,textureCount);
    }
    if(source.contains("coverageLayer")) {
        const auto& input=source.at("coverageLayer");
        if(input.contains("worldRectangle")){
            fields(input,{"texture","sampleMode","worldRectangle","threshold","gain"},"coverageLayer");
            result.coverageLayer.worldRectangle=worldRectangle(input.at("worldRectangle"));
        }else fields(input,{"texture","sampleMode","uv","threshold","gain"},"coverageLayer");
        auto& coverage=result.coverageLayer;layerSample(input,coverage.sample,textureCount);
        coverage.sample.role=UnlitTextureLayer::Role::Mask;coverage.present=true;
        coverage.threshold=scalar(input.at("threshold"),"coverageLayer.threshold");
        coverage.gain=scalar(input.at("gain"),"coverageLayer.gain",0);
        if(coverage.gain<=0)invalid("coverageLayer.gain");
    }
    if(source.contains("baseUvDistortion")) {
        const auto& input=source.at("baseUvDistortion");fields(input,{"texture","channels","uv","scale","bias"},"baseUvDistortion");
        auto& distortion=result.baseUvDistortion;textureUv(input,distortion.sample,textureCount);
        if(input.at("channels")=="rg")distortion.channels=UnlitTextureLayers::BaseUvDistortion::Channels::Rg;
        else if(input.at("channels")!="red")invalid("baseUvDistortion.channels");
        distortion.scale=vector<2>(input.at("scale"),"baseUvDistortion.scale");
        distortion.bias=vector<2>(input.at("bias"),"baseUvDistortion.bias");distortion.present=true;
    }
    result.tint=vector<4>(source.at("tint"),"tint");result.blendTint=vector<4>(source.at("blendTint"),"blendTint");
    const auto& clock=source.at("clock");fields(clock,{"rate","offsetSeconds"},"clock");
    result.clockRate=scalar(clock.at("rate"),"clock.rate");result.clockOffsetSeconds=scalar(clock.at("offsetSeconds"),"clock.offsetSeconds");
    const auto& soft=source.at("softIntersection");fields(soft,{"distance","bias"},"softIntersection",{"enabled"});
    if(soft.contains("enabled")) {
        if(!soft.at("enabled").is_boolean())invalid("softIntersection.enabled");
        result.softIntersectionEnabled=soft.at("enabled").get<bool>();
    }
    result.softDistance=scalar(soft.at("distance"),"softIntersection.distance");
    if(result.softDistance<=0)invalid("softIntersection.distance");
    result.softBias=scalar(soft.at("bias"),"softIntersection.bias");
    const auto& highlight=source.at("highlightExpansion");fields(highlight,{"threshold","gain"},"highlightExpansion");
    result.highlightThreshold=scalar(highlight.at("threshold"),"highlightExpansion.threshold",0);
    result.highlightGain=scalar(highlight.at("gain"),"highlightExpansion.gain",0);
    result.postExposureWeight=scalar(source.at("postExposureWeight"),"postExposureWeight",0,1);
    result.globalColorWeight=scalar(source.at("globalColorWeight"),"globalColorWeight",0,1);
    if(source.contains("viewCoverage")) {
        const auto& view=source.at("viewCoverage");fields(view,{"bias","exponent","invertWeight","weight"},"viewCoverage");
        result.viewCoveragePresent=true;
        result.viewCoverage={scalar(view.at("bias"),"viewCoverage.bias"),scalar(view.at("exponent"),"viewCoverage.exponent",0),
            scalar(view.at("invertWeight"),"viewCoverage.invertWeight",0,1),scalar(view.at("weight"),"viewCoverage.weight",0,1)};
        if(result.viewCoverage[1]<=0)invalid("viewCoverage.exponent");
    }
    if(source.contains("vertexColor")) {
        if(!source.at("vertexColor").is_boolean())invalid("vertexColor");
        result.useVertexColor=source.at("vertexColor").get<bool>();
    }
    if(source.contains("viewDepthFade")) {
        const auto& fade=source.at("viewDepthFade");fields(fade,{"near","far"},"viewDepthFade");
        const auto nearRange=vector<2>(fade.at("near"),"viewDepthFade.near");
        const auto farRange=vector<2>(fade.at("far"),"viewDepthFade.far");
        result.viewDepthFadePresent=true;result.viewDepthFade={nearRange[0],nearRange[1],farRange[0],farRange[1]};
        (void)evaluateUnlitViewDepthFade(result,0);
    }
    result.present=true;validateUnlitSubmission(result);return result;
}
void validateUnlitSubmission(const UnlitTextureLayers& profile) {
    if(profile.noiseBand)validateNoiseBand(profile);
    if(profile.attenuateColorBlend&&profile.submission!=UnlitTextureLayers::Submission::OpaqueOverlay)
        invalid("colorBlendResponse requires opaque overlay submission");
    if(profile.submission==UnlitTextureLayers::Submission::Transparent)return;
    if(profile.submission==UnlitTextureLayers::Submission::ProjectedReflection) {
        // The reflection source stores radiance before the view fog pass.
        // The direct transparent view applies its own configured fog.
        if(!profile.present||profile.composite!=UnlitTextureLayers::Composite::Alpha)
            invalid("projected reflection requires alpha compositing");
        return;
    }
    if(profile.submission==UnlitTextureLayers::Submission::ProjectedHistory) {
        if(!profile.present||profile.composite!=UnlitTextureLayers::Composite::Alpha
            ||profile.fogMode!=UnlitTextureLayers::FogMode::None)
            invalid("projected history submission requires alpha compositing without per-layer fog");
        return;
    }
    if(profile.submission!=UnlitTextureLayers::Submission::OpaqueOverlay||!profile.present
        ||profile.composite!=UnlitTextureLayers::Composite::Additive
        ||profile.depthCompare!=UnlitTextureLayers::DepthCompare::LessOrEqual
        ||profile.softIntersectionEnabled||profile.fogMode!=UnlitTextureLayers::FogMode::None)
        invalid("submission requires additive inclusive opaque overlay without soft intersection or per-layer fog");
}
double evaluateUnlitMaterialTime(const UnlitTextureLayers& profile,double presentationSeconds) {
    const double tau=profile.clockRate*presentationSeconds+profile.clockOffsetSeconds;
    if(!std::isfinite(presentationSeconds)||!std::isfinite(tau))invalid("presentation time");
    return tau;
}
std::array<float,2> evaluateUnlitLayerUv(const UnlitTextureLayer& layer,std::array<float,2> uv,double materialSeconds) {
    if(!std::isfinite(materialSeconds))invalid("material time");
    for(float v:uv)finite(v,"uv");
    const double x=uv[0]+layer.speed[0]*materialSeconds-.5,y=uv[1]+layer.speed[1]*materialSeconds-.5;
    const double u=(x*layer.rotation[0]+y*layer.rotation[2]+.5)*layer.scaleOffset[0]+layer.scaleOffset[2];
    const double v=(x*layer.rotation[1]+y*layer.rotation[3]+.5)*layer.scaleOffset[1]+layer.scaleOffset[3];
    if(!std::isfinite(u)||!std::isfinite(v)||std::abs(u)>std::numeric_limits<float>::max()||std::abs(v)>std::numeric_limits<float>::max())invalid("uv result");
    return {static_cast<float>(u),static_cast<float>(v)};
}
float evaluateSoftIntersection(float sceneViewZ,float effectViewZ,float distance,float bias) {
    for(float v:{sceneViewZ,effectViewZ,distance,bias})finite(v,"soft intersection");
    if(distance<=0)invalid("soft intersection distance");
    return saturate((std::abs(sceneViewZ)-std::abs(effectViewZ)+bias)/distance);
}
void validateUnlitEffectFrame(const UnlitEffectFrame& frame) {
    finite(frame.exposureGain,"frame exposure");finite(frame.saturation,"frame saturation");
    if(frame.exposureGain<0||frame.saturation<0)invalid("frame gain domain");
    for(float gain:frame.colorGain)finite(gain,"frame color");
}
float evaluateUnlitViewDepthFade(const UnlitTextureLayers& profile,float effectViewZ) {
    finite(effectViewZ,"view depth");if(!profile.viewDepthFadePresent)return 1;
    const auto& range=profile.viewDepthFade;for(float value:range)finite(value,"viewDepthFade range");
    if(range[0]<0||range[2]<0||range[1]<=range[0]||range[3]<=range[2])invalid("viewDepthFade range");
    const float depth=std::abs(effectViewZ);
    return saturate((depth-range[0])/(range[1]-range[0]))
        *saturate((range[3]-depth)/(range[3]-range[2]));
}
float evaluateUnlitCoverageLayer(const UnlitTextureLayers::CoverageLayer& coverage,std::array<float,4> rgba) {
    if(!coverage.present)return 1;
    finite(coverage.threshold,"coverage threshold");finite(coverage.gain,"coverage gain");
    if(coverage.gain<=0)invalid("coverage gain");
    return saturate((sample(rgba,coverage.sample.sampleMode)[3]-coverage.threshold)*coverage.gain);
}
std::array<float,2> evaluateUnlitBaseUvDistortion(const UnlitTextureLayers::BaseUvDistortion& distortion,std::array<float,4> rgba) {
    if(!distortion.present)return {};
    for(float value:rgba)finite(value,"UV distortion sample");
    std::array<float,2> result{};
    for(unsigned i=0;i<2;++i) {
        const unsigned channel=distortion.channels==UnlitTextureLayers::BaseUvDistortion::Channels::Rg?i:0;
        finite(distortion.scale[i],"UV distortion scale");finite(distortion.bias[i],"UV distortion bias");
        result[i]=rgba[channel]*distortion.scale[i]+distortion.bias[i];finite(result[i],"UV distortion offset");
    }
    return result;
}
float evaluateUnlitViewCoverage(const UnlitTextureLayers& profile,float normalDotView) {
    finite(normalDotView,"view coverage input");if(!profile.viewCoveragePresent)return 1;
    const auto& p=profile.viewCoverage;for(float v:p)finite(v,"view coverage parameters");
    if(p[1]<=0||p[2]<0||p[2]>1||p[3]<0||p[3]>1)invalid("view coverage parameters");
    const float power=std::pow(saturate(normalDotView+p[0]),p[1]);
    const float response=(1-power)*(1-p[2])+power*p[2];
    return 1+(response-1)*p[3];
}
std::array<float,4> evaluateUnlitTextureLayers(const UnlitTextureLayers& profile,
    std::array<float,4> baseSample,std::array<float,4> secondSample,
    float softIntersection,float nodeOpacity,const UnlitEffectFrame& frame,std::optional<float> effectViewZ,
    std::array<float,4> vertexColor,std::optional<float> interpolatedNormalDotView,
    std::optional<std::array<float,4>> coverageSample) {
    if(!profile.present||profile.layerCount<1||profile.layerCount>2)invalid("unbound profile");
    validateUnlitEffectFrame(frame);
    for(float value:{softIntersection,nodeOpacity})finite(value,"frame");
    if(softIntersection<0||softIntersection>1||nodeOpacity<0||nodeOpacity>1)invalid("frame domain");
    if(!profile.softIntersectionEnabled)softIntersection=1;
    if(profile.viewDepthFadePresent&&!effectViewZ)invalid("missing view depth");
    if(effectViewZ)softIntersection*=evaluateUnlitViewDepthFade(profile,*effectViewZ);
    auto result=sample(baseSample,profile.layers[0].sampleMode);
    for(unsigned i=0;i<4;++i)result[i]*=profile.tint[i];
    if(profile.useVertexColor)for(unsigned i=0;i<4;++i){finite(vertexColor[i],"vertex color");result[i]*=vertexColor[i];}
    if(profile.layerCount==2) {
        const auto second=sample(secondSample,profile.layers[1].sampleMode);
        if(profile.layers[1].role==UnlitTextureLayer::Role::Mask)for(unsigned i=0;i<4;++i)result[i]*=second[i];
        else if(profile.layers[1].role==UnlitTextureLayer::Role::Blend) {
            const float weight=saturate((result[3]+second[3])*profile.blendTint[3]);
            for(unsigned i=0;i<3;++i)result[i]+=second[i]*profile.blendTint[i]*weight;
        } else invalid("second layer role");
    }
    if(profile.coverageLayer.present) {
        if(!coverageSample)invalid("missing coverage sample");
        result[3]*=evaluateUnlitCoverageLayer(profile.coverageLayer,*coverageSample);
    }
    if(profile.viewCoveragePresent) {
        if(!interpolatedNormalDotView)invalid("missing view coverage input");
        result[3]=saturate(result[3])*evaluateUnlitViewCoverage(profile,*interpolatedNormalDotView);
    }
    for(unsigned i=0;i<3;++i) {
        result[i]+=std::max(result[i]-profile.highlightThreshold,0.F)*profile.highlightGain;
        result[i]=std::clamp(result[i]*(1+(frame.exposureGain-1)*profile.postExposureWeight),0.F,1000.F);
    }
    result[3]=saturate(result[3]*softIntersection)*nodeOpacity;
    const float luminance=result[0]*.212673F+result[1]*.715152F+result[2]*.072175F;
    for(unsigned i=0;i<3;++i) {
        const float mapped=(luminance+frame.saturation*(result[i]-luminance))*frame.colorGain[i];
        result[i]+=(mapped-result[i])*profile.globalColorWeight;
        finite(result[i],"color result");
    }
    finite(result[3],"alpha result");return result;
}
}
