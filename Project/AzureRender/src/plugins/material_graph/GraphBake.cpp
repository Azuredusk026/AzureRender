#include "GraphCompiler.hpp"
#include <stb_image_write.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace azurerender::material_graph {
namespace {
using Pixels = std::vector<unsigned char>;
std::string png(const Pixels& pixels,int w,int h) {
    std::string bytes;
    const auto append = [](void* output,void* data,int size) {
        static_cast<std::string*>(output)->append(static_cast<const char*>(data),size);
    };
    if (!stbi_write_png_to_func(append,&bytes,w,h,4,pixels.data(),w*4))
        throw Failure("Bake",0,"无法编码图像。");
    return bytes;
}

float linear(unsigned char v) {
    const float x = v/255.F;
    return x<=.04045F ? x/12.92F : std::pow((x+.055F)/1.055F,2.4F);
}
unsigned char encode(float x) {
    const float v = std::clamp(x,0.F,1.F);
    return static_cast<unsigned char>(std::lround(255*(v<=.0031308F ? v*12.92F : 1.055F*std::pow(v,1/2.4F)-.055F)));
}

Pixels pack(const Program& p,const Paths& sources) {
    Pixels atlas(width*height*4,255);
    const auto storeByte = [&](int word,int byte,unsigned char value) {
        if (word<0 || word>=width*tableRows/4) throw Failure("Budget",0,"参数表超出预算。");
        const int x=2*(word%(width/2))+byte%2, y=2*(word/(width/2))+byte/2;
        atlas[4*(y*width+x)+3]=value;
    };
    const auto tag = header(p);
    for (int i=0;i<int(tag.size());++i) storeByte(i/4,i%4,tag[i]);
    for (const auto& ins:p.code) {
        for (int i=0;i<ins.parameterCount();++i) {
            const float value=ins.op==Op::Scale && i>=2 ? ins.offset[i-2] : ins.literal[i];
            std::uint32_t bits{};
            static_assert(sizeof(value)==sizeof(bits));
            std::memcpy(&bits,&value,sizeof(bits));
            for (int k=0;k<4;++k) storeByte(ins.parameter+i,k,static_cast<unsigned char>(bits>>(8*k)));
        }
    }
    for (int i=0;i<int(p.images.size());++i) {
        const auto& path = sources.at(p.images[i]);
        if (std::filesystem::file_size(path)>32*1024*1024) throw Failure("Texture",0,"单张纹理限制为 32 MiB。");
        const auto image = loadAssetImage(path.u8string());
        if (!image.width || !image.height || image.width>8192 || image.height>8192 ||
            image.pixels.size()<std::size_t(image.width)*image.height*4)
            throw Failure("Texture",0,"需要 1 到 8192 像素的 RGBA 图像。");
        for (int y=0;y<tile;++y) for (int x=0;x<tile;++x) {
            const auto sx = (2*x+1)*image.width/(2*tile);
            const auto sy = (2*y+1)*image.height/(2*tile);
            const auto source = 4*(sy*image.width+sx);
            const auto dest = 4*((tableRows+y+i/2*tile)*width+x+i%2*tile);
            std::copy_n(image.pixels.data()+source,3,atlas.data()+dest);
        }
    }
    return atlas;
}

Value evaluatePixel(const Program& p,const Pixels& atlas,std::vector<Value>& values,float u,float v) {
    const auto wrap = [](float x){return std::min(tile-1,int((x-std::floor(x))*tile));};
    for (std::size_t i=0;i<p.code.size();++i) {
        const auto& inst = p.code[i];
        const auto& a = values[inst.a];
        const auto& b = values[inst.op==Op::Sample ? 0 : inst.b];
        auto& result = values[i];
        switch (inst.op) {
        case Op::Constant: result = inst.literal; break;
        case Op::UV: result = {u,v,0}; break;
        case Op::Scale:
            for (int k=0;k<2;++k)
                result[k] = std::clamp(a[k]*inst.literal[k]+inst.offset[k],-65504.F,65504.F);
            break;
        case Op::Scroll: result = a; break; // Portable reference pose at time zero.
        case Op::Sample: {
            const auto x=inst.b%2*tile+wrap(a[0]), y=tableRows+inst.b/2*tile+wrap(a[1]);
            for (int k=0;k<3;++k) result[k] = linear(atlas[4*(y*width+x)+k]);
            break;
        }
        case Op::Fresnel: result[0] = b[0]; break; // N dot V = 1.
        case Op::Mix: {
            const float t=std::clamp(values[inst.c][0],0.F,1.F);
            for (int k=0;k<3;++k) result[k] = a[k]+(b[k]-a[k])*t;
            break;
        }
        default: result[0] = arithmetic(inst.op,a[0],b[0]); break;
        }
    }
    return values[p.color];
}
}

std::array<unsigned char,12> header(const Program& p) {
    std::array<unsigned char,12> bytes{'A','Z','G',2};
    for (int i=0;i<8;++i) bytes[i+4] = static_cast<unsigned char>(std::stoul(p.key.substr(i*2,2),nullptr,16));
    return bytes;
}

Bake evaluate(const Program& p,const Paths& sources) {
    std::vector<Value> registers(p.code.size());
    if (!p.varying) {
        // The native toon sampler table looks up texture zero even for
        // unbound auxiliary slots. Keep the actual RGB in baseColorFactor.
        return {evaluatePixel(p,{},registers,0,0),p.toon ? png({255,255,255,255},1,1) : std::string{},{}};
    }
    const auto atlas = pack(p,sources);
    Pixels rgb(tile*tile*4,255);
    for (int y=0;y<tile;++y) for (int x=0;x<tile;++x) {
        const auto color=evaluatePixel(p,atlas,registers,(x+.5F)/tile,(y+.5F)/tile);
        for (int k=0;k<3;++k) rgb[4*(y*tile+x)+k] = encode(color[k]);
    }
    return {{1,1,1},png(rgb,tile,tile),png(atlas,width,height)};
}
}
