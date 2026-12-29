#include "render/scene_passes/SceneMaterialTable.hpp"

#include "assets/MaterialPixelStorage.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

namespace azurerender {
const SampledTextureBinding& SceneMaterialTable::Bindings::slot(unsigned index) const {
    switch (index) {
    case 0: return baseColor;
    case 1: return normal;
    case 2: return metallicRoughness;
    case 3: return specularEmissive;
    case 4: return styleMask;
    case 5: return matcap;
    case 6: return hairData;
    case 7: return faceSdf.view ? faceSdf : normal;
    case 8: return shadowColorLut;
    default: throw std::out_of_range("Invalid material texture slot");
    }
}

void SceneMaterialTable::initialize(std::shared_ptr<SampledTextureCache> cache, CacheScope scope, bool faceSdf) {
    if (initialized()) throw std::logic_error("Retire the previous material table before reinitializing");
    if (!cache || cache->sealed()) throw std::invalid_argument("Material preparation requires a writable cache");
    cache_ = std::move(cache);
    scope_ = scope;
    faceSdfPrepared_ = faceSdf;
}

SampledTextureCache& SceneMaterialTable::cache() const {
    if (!cache_) throw std::logic_error("Material texture cache is not initialized");
    return *cache_;
}

SceneMaterialTable::Range SceneMaterialTable::registerMesh(std::size_t key, std::size_t count) {
    if (!initialized() || finished_ || key != ranges_.size())
        throw std::logic_error("Register meshes in layout order during preparation");
    constexpr auto limit = (std::numeric_limits<std::uint32_t>::max() - sharedSlots) / materialSlots;
    if (count > limit - size()) throw std::overflow_error("Material texture index exceeds 32 bits");
    const Range next{size(), count, slotCount()};
    try {
        bindings_.resize(next.first + count);
        uploaded_.resize(next.first + count);
        ranges_.push_back(next);
    } catch (...) {
        bindings_.resize(next.first);
        uploaded_.resize(next.first);
        throw;
    }
    pending_ += count * materialSlots;
    return next;
}

std::size_t SceneMaterialTable::globalIndex(std::size_t key, std::size_t local) const {
    const auto& interval = range(key);
    if (local >= interval.count) throw std::out_of_range("Material is outside the mesh interval");
    return interval.first + local;
}

void SceneMaterialTable::upload(std::size_t index, unsigned slot, AssetMaterial& material) {
    if (!initialized() || finished_) throw std::logic_error("Material table is not writable");
    if (slot >= materialSlots) throw std::out_of_range("Invalid material texture slot");
    auto& mask = uploaded_.at(index);
    const auto bit = static_cast<std::uint16_t>(1U << slot);
    if (mask & bit) throw std::logic_error("Material slot is already initialized");
    uploadSlot(material, bindings_[index], slot);
    mask |= bit;
    --pending_;
}

void SceneMaterialTable::finish() {
    if (finished_) return;
    if (!initialized() || pending_) throw std::logic_error("Material uploads are incomplete");
    if (scope_ == CacheScope::Private) cache_->seal();
    uploaded_.clear();
    finished_ = true;
}

void SceneMaterialTable::clear() noexcept {
    bindings_.clear();
    ranges_.clear();
    uploaded_.clear();
    cache_.reset();
    pending_ = 0;
    faceSdfTextureCount_ = 0;
    finished_ = faceSdfPrepared_ = false;
}

void SceneMaterialTable::uploadSlot(AssetMaterial& m, Bindings& g, unsigned slot) {
    const auto& settings=m.textureSettings.at(slot);
    const auto mipLevels=settings.mipPolicy=="none"?1U:m.authoredMipLevels.at(slot);
    const auto colorFormat=settings.colorSpace=="srgb"?VK_FORMAT_R8G8B8A8_SRGB:VK_FORMAT_R8G8B8A8_UNORM;
    using PixelKind=AssetMaterial::PixelKind;
    const auto upload=[&](PixelKind kind,unsigned width,unsigned height,
                         SampledTextureBinding& binding,unsigned levels,float cutoff=0) {
        auto& pixels=materialPixelBytes(m,kind);auto& prepared=m.preparedPixels.at(static_cast<std::size_t>(kind));
        if(!cache_)throw std::logic_error("Material texture cache is not initialized");
        SampledTextureUpload request;request.width=width;request.height=height;request.format=colorFormat;
        request.mipLevels=levels;request.semantic=settings.semantic();request.alphaCutoff=cutoff;
        request.sampler=settings.sampler(1,16);request.sampler.maxLod=VK_LOD_CLAMP_NONE;
        if(slot==4&&m.faceSdf.authoredMaskMip) {
            // Keep filtered mask reads on the original base-level sampler.
            // The face geometry calculation fetches authored levels directly.
            auto fixedLookup=azurerender::TextureImportSettings{};
            fixedLookup.wrapU=fixedLookup.wrapV="clamp";
            request.sampler=fixedLookup.sampler(1,16);
        }
        const auto bytes=materialPixelLogicalBytes(m,kind);
        if(bytes>=16U*1024U*1024U)RuntimeDiagnostics::instance().info("render",
            "Scene material texture begin: "+m.name+", slot="+std::to_string(slot)+", bytes="+std::to_string(bytes));
        if(prepared){binding=cache_->acquirePrepared(prepared,request);prepared.reset();}
        else binding=cache_->acquire(std::move(pixels),request);
    };
    switch(slot){
    case 0:upload(PixelKind::BaseColor,m.baseColorWidth,m.baseColorHeight,g.baseColor,mipLevels,
        m.alphaMode==AssetAlphaMode::Mask&&!m.coverageTexture.present?m.alphaCutoff:0);break;
    case 1:upload(PixelKind::Normal,m.normalWidth,m.normalHeight,g.normal,mipLevels);break;
    case 2:upload(PixelKind::MetallicRoughness,m.metallicRoughnessWidth,m.metallicRoughnessHeight,g.metallicRoughness,mipLevels,
        m.coverageTexture.present?m.alphaCutoff:0);break;
    case 3:upload(PixelKind::SpecularEmissive,m.specularEmissiveWidth,m.specularEmissiveHeight,g.specularEmissive,mipLevels);break;
    case 4:upload(PixelKind::StyleMask,m.styleMaskWidth,m.styleMaskHeight,g.styleMask,mipLevels);break;
    case 5:upload(PixelKind::Matcap,m.matcapWidth,m.matcapHeight,g.matcap,mipLevels);break;
    case 6:upload(PixelKind::HairData,m.hairDataWidth,m.hairDataHeight,g.hairData,mipLevels);break;
    case 7:{if(m.projectedHairRamp.present){auto& h=m.projectedHairRamp;upload(PixelKind::ProjectedParameters,h.parameterWidth,h.parameterHeight,g.faceSdf,mipLevels);}
        else if (m.stylizedToon && m.faceSdf.width)
            upload(PixelKind::FaceSdf,m.faceSdf.width,m.faceSdf.height,g.faceSdf,mipLevels);
        else if(faceSdfPrepared_&&m.faceSdf.present){upload(PixelKind::FaceSdf,m.faceSdf.width,m.faceSdf.height,g.faceSdf,mipLevels);++faceSdfTextureCount_;}break;}
    case 8:if(m.projectedHairRamp.line.present){auto& line=m.projectedHairRamp.line;upload(PixelKind::ProjectedLine,line.width,line.height,g.shadowColorLut,mipLevels);}
        else upload(PixelKind::ShadowColorLut,m.shadowColorLutWidth,m.shadowColorLutHeight,g.shadowColorLut,
            m.stylizedToon||m.unlitTextureLayers.coverageLayer.present?mipLevels:1);break;
    default:throw std::runtime_error("Invalid material upload slot");
    }
}

} // namespace azurerender
