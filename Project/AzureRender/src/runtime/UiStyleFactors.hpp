#pragma once

#include <RmlUi/Core.h>
#include <RmlUi/Core/ComputedValues.h>
#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace azurerender {
// Keep RCSS as the source of truth. A theme or viewport change requires
// re-sampling the cascade without our overrides, never multiplying them twice.
class UiStyleFactors {
    using Id=Rml::PropertyId;
    struct Entry {
        Rml::ObserverPtr<Rml::Element> element;
        Id property;
        double factor;
        std::optional<Rml::Property> original;
        void restore() const {
            if (!element) return;
            if (original) element->SetProperty(property,*original);
            else element->RemoveProperty(property);
        }
        void apply() const {
            const auto& computed=element->GetComputedValues();
            if (property==Id::FontSize) {
                const auto pixels=static_cast<float>(computed.font_size()*factor);
                element->SetProperty(property,Rml::Property(pixels,Rml::Unit::PX));
            } else {
                auto color=computed.background_color();
                color.alpha=static_cast<Rml::byte>(std::lround(color.alpha*factor));
                element->SetProperty(property,Rml::Property(color,Rml::Unit::COLOUR));
            }
        }
    };
    std::vector<Entry> entries_;
    bool dirty_=false;

    void prune() {
        entries_.erase(std::remove_if(entries_.begin(),entries_.end(),
            [](const Entry& entry){return !entry.element;}),entries_.end());
    }
public:
    void set(Rml::Element& element, const std::string& name, double factor) {
        Id property;
        if (name=="font-scale" && factor>=.25 && factor<=4) property=Id::FontSize;
        else if (name=="background-opacity" && factor>=0 && factor<=1) property=Id::BackgroundColor;
        else throw std::invalid_argument("Invalid UI style factor: "+name);
        prune();
        const auto found=std::find_if(entries_.begin(),entries_.end(),[&](const Entry& item) {
            return item.element.get()==&element && item.property==property;
        });
        if (found!=entries_.end()) {
            if (factor==found->factor) return;
            if (factor==1) {
                found->restore();
                entries_.erase(found);
            } else found->factor=factor;
        } else {
            if (factor==1) return;
            if (entries_.size()>=256) throw std::invalid_argument("Too many active UI style factors");
            Entry item{element.GetObserverPtr(),property,factor,{}};
            const auto& local=element.GetLocalStyleProperties();
            const auto it=local.find(property);
            if (it!=local.end()) item.original=it->second;
            entries_.push_back(std::move(item));
        }
        invalidate();
    }
    void invalidate() { dirty_=!entries_.empty(); }
    void clear() { entries_.clear(); dirty_=false; }
    void refresh(Rml::ElementDocument& document) {
        if (!dirty_) return;
        dirty_=false;
        prune();
        if (entries_.empty()) return;
        for (const auto& item : entries_) item.restore();
        document.UpdateDocument();
        for (const auto& item : entries_) if (item.element) item.apply();
    }
};
} // namespace azurerender
