#pragma once
#include "render/CameraProjection.hpp"
#include "render/RenderGraphBlackboard.hpp"

namespace azurerender {
struct FeatureViewMatrices { internal::Matrix4 viewProjection,inverseViewProjection; };
inline const FeatureViewMatrices& featureViewMatrices(RenderGraphBlackboard& board,const CameraViewDescriptor& camera,float aspect) {
    constexpr RenderGraphKey<FeatureViewMatrices> key{"view.projection-matrices"};
    if(auto cached=board.find(key))return *cached;
    FeatureViewMatrices result{internal::multiply(cameraProjectionMatrix(camera,aspect),cameraViewMatrix(camera)),{}};
    std::array<std::array<double,8>,4> augmented{};
    for(unsigned row=0;row<4;++row){
        for(unsigned col=0;col<4;++col)augmented[row][col]=result.viewProjection[4*col+row];
        augmented[row][4+row]=1.;
    }
    for(unsigned col=0;col<4;++col){
        unsigned pivot=col;
        for(unsigned row=col+1;row<4;++row)if(std::abs(augmented[row][col])>std::abs(augmented[pivot][col]))pivot=row;
        std::swap(augmented[col],augmented[pivot]);
        const double scale=augmented[col][col];if(std::abs(scale)<1e-15)throw std::domain_error("Singular feature view projection");
        for(double& entry:augmented[col])entry/=scale;
        for(unsigned row=0;row<4;++row)if(row!=col){
            const double factor=augmented[row][col];
            for(unsigned j=0;j<8;++j)augmented[row][j]-=factor*augmented[col][j];
        }
    }
    for(unsigned row=0;row<4;++row)for(unsigned col=0;col<4;++col)
        result.inverseViewProjection[4*col+row]=static_cast<float>(augmented[row][col+4]);
    board.publish(key,result);return *board.find(key);
}
}
