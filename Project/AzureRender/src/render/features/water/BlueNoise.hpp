#pragma once

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstdint>

namespace azurerender::water {

// A progressive, toroidal rank mask. Place samples in the least populated
// neighbourhood. The integer Gaussian kernel makes the ordering portable.
inline const std::array<std::uint32_t,4096>& blueNoise() {
    static const auto mask = [] {
        constexpr int side=64;
        std::array<std::uint32_t,side*side> ranks{},density{};
        constexpr int kernel[]={256,205,105,35,7,1};
        std::uint32_t seed=0x6bb27d35u;
        for (unsigned rank=0; rank<ranks.size(); ++rank) {
            seed=seed*1664525u+1013904223u;
            const unsigned first=seed>>20;
            auto best=first;
            for (unsigned j=1;j<ranks.size();++j) {
                const auto id=(first+j)&4095u;
                if (density[id]<density[best]) best=id;
            }
            ranks[best]=rank;
            const int x=best%side,y=best/side;
            for (int v=-5;v<=5;++v)
                for (int u=-5;u<=5;++u)
                    density[((y+v+side)%side)*side+(x+u+side)%side]+=kernel[std::abs(v)]*kernel[std::abs(u)];
            density[best]=1u<<30;
        }
        return ranks;
    }();
    return mask;
}
} // namespace azurerender::water
