#pragma once
#include <cmath>
#include <stdexcept>
namespace azurerender::ui {
struct UiMetrics {
    float scale,controlHeight,spacing,padding,menuHeight,toolbarHeight,statusHeight;
    float filterWidth,directoryTreeWidth,compactPanelHeight,widePanelWidth;
    float toolbarControlHeight, componentInset, componentGap, axisSpacing, axisStripe;

    float propertyLabelWidth(float available) const { return std::round(available * .34F); }

    static UiMetrics fromScale(float scale) {
        if(!std::isfinite(scale)||scale<.75F||scale>3.F)throw std::invalid_argument("UI scale must be between 0.75 and 3");
        return {scale,22*scale,6*scale,6*scale,28*scale,38*scale,24*scale,
            120*scale,160*scale,150*scale,360*scale,
            26*scale,8*scale,6*scale,3*scale,2.5F*scale};
    }
};
}
