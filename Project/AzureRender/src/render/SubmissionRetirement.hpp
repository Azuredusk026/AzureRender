#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace azurerender {

// Owner-thread queue. Only an accepted submission can hold a resource; a
// canceled recording never extends the lifetime past a fence that won't signal.
class SubmissionRetirement final {
public:
    void complete(std::uint64_t serial) {
        completed_ = std::max(completed_, serial);
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
            [&](const Entry& entry) { return entry.serial <= completed_; }), entries_.end());
    }

    template<class T> void replace(std::unique_ptr<T>& active, std::unique_ptr<T> incoming,
                                    std::uint64_t lastSubmitted) {
        if (active && lastSubmitted > completed_) {
            // Reserve before relinquishing ownership. Allocation failure must
            // leave every resource still used by the GPU alive.
            entries_.reserve(entries_.size() + 1);
            entries_.push_back({lastSubmitted, std::shared_ptr<void>(std::move(active))});
        }
        active = std::move(incoming);
    }
    template<class T> void retire(std::unique_ptr<T>& active, std::uint64_t lastSubmitted) {
        replace(active, std::unique_ptr<T>{}, lastSubmitted);
    }
    std::size_t pending() const noexcept { return entries_.size(); }

private:
    struct Entry {
        std::uint64_t serial;
        std::shared_ptr<void> resource;
    };
    std::vector<Entry> entries_;
    std::uint64_t completed_ = 0;
};

} // namespace azurerender
