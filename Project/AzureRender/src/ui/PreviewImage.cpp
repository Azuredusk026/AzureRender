#include "ui/PreviewImage.hpp"
#include <imgui_internal.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace azurerender::ui {

PreviewImage::~PreviewImage() {
    if (registered_) {
        IM_ASSERT(texture_.BackendUserData == nullptr);
        ImGui::UnregisterUserTexture(&texture_);
        ImGui::GetPlatformIO().Textures.find_erase(&texture_);
    }
}

PreviewImage::Source PreviewImage::reduce(Source input, bool linear) {
    if (!input.width || !input.height || input.width > 8192 || input.height > 8192 ||
        input.rgba.size() != std::size_t(input.width) * input.height * 4)
        throw std::invalid_argument("Expected a bounded RGBA8 preview image");
    const auto ratio = std::min({1.F, width / float(input.width), height / float(input.height)});
    Source out;
    out.width = std::max(1L, std::lround(input.width * ratio));
    out.height = std::max(1L, std::lround(input.height * ratio));
    out.rgba.resize(out.width * out.height * 4);
    // The editor's sRGB render target expects a linear sample. ImGui uploads
    // user textures as UNORM. Convert once here, never during a UI frame.
    std::array<float, 256> channel{};
    for (unsigned i = 0; i < channel.size(); ++i) {
        const float s = i / 255.F;
        channel[i] = !linear ? float(i) : 255.F * (s <= .04045F ? s / 12.92F : std::pow((s + .055F) / 1.055F, 2.4F));
    }
    for (unsigned y = 0; y < out.height; ++y) {
        const auto y0 = y * input.height / out.height, y1 = (y + 1) * input.height / out.height;
        for (unsigned x = 0; x < out.width; ++x) {
            const auto x0 = x * input.width / out.width, x1 = (x + 1) * input.width / out.width;
            float sum[4]{};
            for (auto v = y0; v < y1; ++v) {
                for (auto u = x0; u < x1; ++u) {
                    const auto* pixel = input.rgba.data() + (v * input.width + u) * 4;
                    for (int i = 0; i < 3; ++i) sum[i] += channel[pixel[i]] * pixel[3];
                    sum[3] += pixel[3];
                }
            }
            auto* pixel = out.rgba.data() + (y * out.width + x) * 4;
            if (sum[3] > 0) for (int i = 0; i < 3; ++i) pixel[i] = std::uint8_t(std::lround(sum[i] / sum[3]));
            pixel[3] = std::uint8_t(std::lround(sum[3] / ((x1 - x0) * (y1 - y0))));
        }
    }
    return out;
}

void PreviewImage::upload(const Source& data) {
    if (!registered_) {
        texture_.Create(ImTextureFormat_RGBA32, width, height);
        texture_.UseColors = true;
        ImGui::RegisterUserTexture(&texture_);
        registered_ = true;
    }
    for (unsigned y = 0; y < data.height; ++y)
        std::memcpy(texture_.GetPixelsAt(0, static_cast<int>(y)), data.rgba.data() + y * data.width * 4, data.width * 4);
    size_ = {float(data.width), float(data.height)};
    texture_.Updates.resize(0);
    texture_.UpdateRect = {};
    ImTextureDataQueueUpload(&texture_, 0, 0, width, height);
}

PreviewImage::State PreviewImage::request(const std::string& key, Load load, const std::string& series) {
    if (key_ != key) {
        key_ = key;
        series_ = series;
        next_ = std::move(load);
        state_ = State::Loading;
    }
    if (pending_.valid()) {
        if (pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return state_;
        try {
            auto data = pending_.get();
            if (loading_ == key_ || (!series_.empty() && loadingSeries_ == series_)) {
                upload(data);
                visibleSeries_ = loadingSeries_;
            }
            if (loading_ == key_) {
                state_ = State::Ready;
                next_ = {};
            }
        } catch (const std::exception&) {
            if (loading_ == key_) state_ = State::Failed;
        }
    }
    if (state_ == State::Loading) {
        if (!next_) return state_ = State::Failed;
        loading_ = key_;
        loadingSeries_ = series_;
        try {
            pending_ = std::async(std::launch::async, [loader = std::move(next_), linear = srgbOutput_] {
                return reduce(loader(), linear);
            });
        } catch (const std::exception&) {
            state_ = State::Failed;
        }
    }
    return state_;
}

bool PreviewImage::drawAt(ImVec2 origin, ImVec2 extent, float rounding, ImVec2 from, ImVec2 to) {
    if (!registered_ || state_ == State::Failed ||
        (state_ == State::Loading && (series_.empty() || series_ != visibleSeries_))) return false;
    ImGui::GetWindowDrawList()->AddImageRounded(texture_.GetTexRef(), origin,
        {origin.x + extent.x, origin.y + extent.y},
        {(from.x * size_.x + .5F) / width, (from.y * size_.y + .5F) / height},
        {(to.x * size_.x - .5F) / width, (to.y * size_.y - .5F) / height},
        IM_COL32_WHITE, rounding);
    return true;
}

void PreviewImage::draw(ImVec2 bounds) {
    if (state_ != State::Ready) return;
    const float scale = std::min(bounds.x / size_.x, bounds.y / size_.y);
    ImGui::Image(texture_.GetTexRef(), {size_.x * scale, size_.y * scale},
                 {.5F / width, .5F / height}, {(size_.x - .5F) / width, (size_.y - .5F) / height});
}

} // namespace azurerender::ui
