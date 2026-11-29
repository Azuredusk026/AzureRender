#pragma once
#include "render/RenderViewService.hpp"
#include <functional>
#include <map>
namespace azurerender {
struct ThumbnailKey {
    std::string assetId,fingerprint,settings;
    bool operator==(const ThumbnailKey& other) const{return assetId==other.assetId && fingerprint==other.fingerprint && settings==other.settings;}
};
struct ThumbnailSourceRevision {
    std::filesystem::path project;
    std::uint64_t version = 0;
    bool operator==(const ThumbnailSourceRevision& other) const {
        return project == other.project && version == other.version;
    }
};
class AssetThumbnailService final {
public:
    explicit AssetThumbnailService(RenderViewService& views,std::size_t capacity=2);
    ~AssetThumbnailService();
    RenderViewHandle request(const ThumbnailKey&,const RenderViewDescriptor&, ThumbnailSourceRevision source = {}, bool deferred = false);
    RenderViewHandle findCurrent(const std::string& assetId, const ThumbnailSourceRevision& source);
    void preparePending();
    void invalidate(const std::string& assetId);
    void invalidateStale(const std::function<bool(const ThumbnailKey&)>& isCurrent);
    void clear();
    nlohmann::json describe() const;
private:
    struct Entry{ThumbnailKey key;RenderViewHandle handle=0;std::uint64_t access=0; ThumbnailSourceRevision source; bool prepared=false; std::string error;};
    RenderViewService& views_;
    std::size_t capacity_;
    std::uint64_t access_=0;
    std::map<std::string,Entry> entries_;
};
}
