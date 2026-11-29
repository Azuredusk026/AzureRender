#include "AssetThumbnailService.hpp"
#include <algorithm>
#include "diagnostics/RuntimeDiagnostics.hpp"
#include <stdexcept>
#include <chrono>
#include <thread>
#include <limits>
namespace azurerender {
AssetThumbnailService::AssetThumbnailService(RenderViewService& views,std::size_t capacity):views_(views),capacity_(capacity){
    if(!capacity || capacity>2)throw std::invalid_argument("Thumbnail cache reserves one of three view slots for cameras");
}
AssetThumbnailService::~AssetThumbnailService(){try{clear();}catch(...){}}
RenderViewHandle AssetThumbnailService::findCurrent(const std::string& assetId, const ThumbnailSourceRevision& source) {
    const auto found = entries_.find(assetId);
    if (found == entries_.end() || !(found->second.source == source)) return 0;
    found->second.access = ++access_;
    return found->second.handle;
}
RenderViewHandle AssetThumbnailService::request(const ThumbnailKey& key,const RenderViewDescriptor& descriptor, ThumbnailSourceRevision source, bool deferred){
    if(key.assetId.empty() || key.fingerprint.empty() || key.settings.empty())throw std::invalid_argument("Thumbnail cache needs asset, fingerprint and settings");
    auto existing=entries_.find(key.assetId);
    if(existing!=entries_.end()){
        if (existing->second.key == key && existing->second.error.empty()) {
            if (!deferred && !existing->second.prepared) {
                while (!views_.prepare(existing->second.handle, nullptr, std::numeric_limits<double>::max()))
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                existing->second.prepared = true;
            }
            existing->second.source = std::move(source);
            existing->second.access = ++access_;
            return existing->second.handle;
        }
        invalidate(key.assetId);
    }
    if(entries_.size()>=capacity_){
        const auto oldest=std::min_element(entries_.begin(),entries_.end(),[](const auto& a,const auto& b){return a.second.access<b.second.access;});
        invalidate(oldest->first);
    }
    const auto handle = deferred ? views_.createDeferred(descriptor) : views_.create(descriptor);
    views_.request(handle);
    entries_.emplace(key.assetId,Entry{key,handle,++access_,std::move(source),!deferred});return handle;
}
void AssetThumbnailService::preparePending() {
    for (auto& [id, entry] : entries_) {
        if (entry.prepared || !entry.error.empty()) continue;
        try {
            entry.prepared = views_.prepare(entry.handle, nullptr, 2.0, true);
        } catch (const std::exception& error) {
            entry.error = error.what();
            RuntimeDiagnostics::instance().warning("editor", "Thumbnail preparation failed for " + id + ": " + entry.error);
        }
    }
}
void AssetThumbnailService::invalidate(const std::string& assetId){
    const auto found=entries_.find(assetId);if(found==entries_.end())return;
    views_.release(found->second.handle);entries_.erase(found);
}
void AssetThumbnailService::invalidateStale(const std::function<bool(const ThumbnailKey&)>& isCurrent){
    for(auto entry=entries_.begin();entry!=entries_.end();){
        if(isCurrent(entry->second.key)){
            ++entry;
        }else{
            views_.release(entry->second.handle);
            entry=entries_.erase(entry);
        }
    }
}
void AssetThumbnailService::clear(){while(!entries_.empty())invalidate(entries_.begin()->first);}
nlohmann::json AssetThumbnailService::describe() const{
    auto result=nlohmann::json::array();
    for(const auto& [asset,entry]:entries_)result.push_back({{"asset",asset},{"fingerprint",entry.key.fingerprint},
        {"settings",entry.key.settings},{"error",entry.error},{"handle",entry.handle},{"view",views_.describe(entry.handle)}});
    return result;
}
}
