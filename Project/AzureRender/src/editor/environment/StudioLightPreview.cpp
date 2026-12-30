#ifdef AZURERENDER_HAS_IMGUI
#include "editor/environment/StudioLightPreview.hpp"
#include "assets/image/ImageCodec.hpp"
#include "render/sky/ProceduralSky.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <optional>

namespace azurerender {
namespace {
using RGB = std::array<float, 3>;
using Source = ui::PreviewImage::Source;
constexpr float pi = 3.14159265F;

RGB blend(const RGB& a, const RGB& b, float t) {
    return {a[0] + (b[0]-a[0])*t, a[1] + (b[1]-a[1])*t, a[2] + (b[2]-a[2])*t};
}

struct Level {
    int width, height;
    std::vector<float> pixels;
    RGB at(int x, int y) const {
        const auto start = (std::clamp(y, 0, height - 1) * width + (x + width) % width) * 4;
        return {pixels[start], pixels[start+1], pixels[start+2]};
    }
    RGB fetch(float u, float v) const {
        const float x = u * width - .5F, y = v * height - .5F;
        const int a = static_cast<int>(std::floor(x)), b = static_cast<int>(std::floor(y));
        return blend(blend(at(a,b), at(a+1,b), x-a), blend(at(a,b+1), at(a+1,b+1), x-a), y-b);
    }
    Level reduce() const {
        Level next{width/2, height/2, {}};
        next.pixels.resize(next.width * next.height * 4);
        for (int y = 0; y < next.height; ++y) for (int x = 0; x < next.width; ++x) {
            const int start = (y * 2 * width + x * 2) * 4;
            for (int c = 0; c < 3; ++c) {
                const auto index = start + c;
                next.pixels[(y * next.width + x) * 4 + c] = .25F * (pixels[index] + pixels[index + 4]
                    + pixels[index + 4*width] + pixels[index + 4*width + 4]);
            }
        }
        return next;
    }
};

struct Panorama {
    std::vector<Level> levels;
    WorldDiffuse diffuse;
    float c = 1.F, s = 0.F;
    explicit Panorama(const StudioLight& light) : diffuse(light.radiance->diffuse) {
        auto image = decodeImageFile(light.previewPath);
        if (image.width < 16 || image.width > 2048 || image.width != 2 * image.height)
            throw std::invalid_argument("Invalid world thumbnail");
        levels.push_back({int(image.width), int(image.height), image.precision == ImagePrecision::Float32
            ? std::move(image.rgba32) : imageLinearRgba(image)});
    }
    void orient(float angle, float blur) {
        c = std::cos(angle);
        s = std::sin(angle);
        const auto count = int(std::ceil(blur * 7.F));
        while (int(levels.size()) <= count && levels.back().height >= 2)
            levels.push_back(levels.back().reduce());
    }
    RGB sample(float u, float v, float blur) const {
        u -= std::floor(u);
        const float level = std::min(blur * 7.F, float(levels.size()-1));
        const auto i = static_cast<unsigned>(level);
        auto sample = levels[i].fetch(u,v);
        if (level > float(i)) sample = blend(sample,levels[i+1].fetch(u,v), level-float(i));
        return sample;
    }
    RGB lookup(float x, float y, float z) const {
        const float u = .5F + std::atan2(s*x+c*z, c*x-s*z) * (.5F/pi);
        const float v = std::acos(std::clamp(y,-1.F,1.F))/pi;
        return sample(u,v,0.F);
    }
    RGB probe(float x, float y, bool metal, float gain) const {
        const float z = std::sqrt(std::max(0.F, 1.F-x*x-y*y));
        const auto rm = lookup(2.F*x*z,2.F*y*z,2.F*z*z-1.F);
        const auto matte = worldDiffuse(diffuse, c*x-s*z, y, s*x+c*z);
        const float f = .035F + .965F*std::pow(1.F-z,5.F);
        RGB value{};
        for (unsigned i = 0; i < 3; ++i)
            value[i] = gain * (metal ? rm[i]*.9F : .25F*matte[i]*(1.F-f)+rm[i]*f);
        return value;
    }
};

std::uint8_t display(float value) {
    const float v = std::max(0.F, value);
    const float mapped = std::clamp((v*(2.51F*v+.03F))/(v*(2.43F*v+.59F)+.14F), 0.F, 1.F);
    const float s = mapped <= .0031308F ? 12.92F*mapped : 1.055F*std::pow(mapped,1.F/2.4F)-.055F;
    return static_cast<std::uint8_t>(std::lround(255.F*s));
}
void pixel(Source& dst, int x, int y, const RGB& value, float alpha = 1.F) {
    auto* color = dst.rgba.data() + (y * dst.width + x) * 4;
    for (unsigned i = 0; i < 3; ++i) color[i] = display(value[i]);
    color[3] = static_cast<std::uint8_t>(255.F*std::clamp(alpha,0.F,1.F));
}
} // namespace

ui::PreviewImage::Source StudioLightPreview::contactSheet(const std::vector<StudioLight>& lights) {
    constexpr int side = 80;
    Source dst{columns*side, rows*side, {}};
    dst.rgba.resize(dst.width*dst.height*4);
    for (int i = 0; i < std::min(int(lights.size()),capacity); ++i) {
        std::optional<Panorama> cell;
        try {
            auto sphere = lights[i].previewPath;
            sphere.replace_extension(".png");
            if (std::filesystem::is_regular_file(sphere)) {
                const auto icon = decodeImageFile(sphere);
                if (icon.width != side || icon.height != side || icon.rgba8.size() != side * side * 4)
                    throw std::invalid_argument("Invalid studio sphere");
                for (int y = 0; y < side; ++y) {
                    const auto offset = (i/columns*side+y)*dst.width + i%columns*side;
                    std::copy_n(icon.rgba8.data()+y*side*4, side*4, dst.rgba.data()+offset*4);
                }
                continue;
            }
            // A catalog authored before the icon cache still has the small EXR.
            cell.emplace(lights[i]);
        } catch (const std::exception&) {
            // Keep all of the other swatches usable if a preview is missing.
            for (int y = 15; y < side-15; ++y) for (int x : {y,side-1-y})
                pixel(dst, i%columns*side+x, i/columns*side+y, {.35F,.15F,.08F});
            continue;
        }
        auto& map = *cell;
        map.orient(pi, 0.F);
        for (int y = 0; y < side; ++y) for (int x = 0; x < side; ++x) {
            const float a = (x-39.5F)/39.F, b = (39.5F-y)/39.F;
            const float cover = 39.5F - 39.F*std::sqrt(a*a+b*b);
            if (cover <= 0) continue;
            const auto color = map.probe(a,b,true,1.F);
            pixel(dst, i%columns*side+x, i/columns*side+y, color, cover);
        }
    }
    return dst;
}

struct StudioLightPreview::Cache {
    explicit Cache(const StudioLight& light) : source(light.previewPath), panorama(light) {}
    std::filesystem::path source;
    Panorama panorama;
};

ui::PreviewImage::Source StudioLightPreview::lighting(const StudioLight& light, const SkySettings& sky, bool probes) {
    Source dst{width, height, {}};
    dst.rgba.resize(dst.width*dst.height*4);
    const auto& world = sky.world;
    if (!cache_ || cache_->source != light.previewPath) cache_ = std::make_shared<Cache>(light);
    auto& map = cache_->panorama;
    map.orient(sky.rotationDegrees*pi/180.F, world.backgroundBlur);
    // One preview texel per pixel at zero blur. A panoramic crop avoids
    // magnifying the edges of a low-resolution perspective projection.
    const float step = spanDegrees / (360.F * width);
    const float center = .25F + sky.rotationDegrees/360.F;
    for (int y = 0; y < int(height); ++y) for (int x = 0; x < int(width); ++x) {
        const float u = center + (x+.5F-.5F*width)*step, v = .5F+(y+.5F-.5F*height)*2.F*step;
        RGB value = sky.color;
        if (sky.mode == SkyMode::Environment) {
            auto radiance = map.sample(u,v,world.backgroundBlur);
            for (auto& component : radiance) component *= sky.backgroundGain();
            value = blend(sky.color,radiance,world.backgroundOpacity);
        } else if (sky.mode == SkyMode::Procedural) {
            const float angle = 2.F*pi*(u-.5F), radius = std::sin(pi*v);
            value = proceduralSkyRadiance(radius*std::cos(angle),std::cos(pi*v),radius*std::sin(angle));
        }
        if (probes) for (int i = 0; i < 2; ++i) {
            const float a = (x-166.5F-i*146.F)/63.F, b = (100.5F-y)/63.F;
            const float alpha = 63.5F-63.F*std::sqrt(a*a+b*b);
            if (alpha > 0) value = blend(value, map.probe(a,b,i==1,sky.intensity), std::min(1.F,alpha));
        }
        pixel(dst,x,y,value);
    }
    return dst;
}
} // namespace azurerender
#endif
