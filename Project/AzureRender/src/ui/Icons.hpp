#pragma once
#include "ThemeTokens.hpp"
#include <algorithm>
namespace azurerender::ui {
enum class Icon { Project, Success, Error, File, Search, Create, Move, Rotate, Scale, Play, Pause, Stop, Settings, Publish,
                  Select, Step, Down, Info, Warning, Snap, Globe, Local };
inline void drawIcon(Icon value, ImVec2 p, float size, ImU32 color) {
    auto* draw=ImGui::GetWindowDrawList();const auto point=[&](float x,float y){return ImVec2(p.x+x*size,p.y+y*size);};
    const auto thickness=std::max(1.F,size*.07F);
    if(value==Icon::Project) {
        draw->AddRect(point(.08F,.28F),point(.92F,.85F),color,size*.08F,0,thickness);
        draw->AddLine(point(.12F,.28F),point(.12F,.15F),color,thickness);
        draw->AddLine(point(.12F,.15F),point(.48F,.15F),color,thickness);
        draw->AddLine(point(.48F,.15F),point(.60F,.28F),color,thickness);
    }else if(value==Icon::Search) {
        draw->AddCircle(point(.40F,.40F),size*.28F,color,0,thickness);
        draw->AddLine(point(.62F,.62F),point(.92F,.92F),color,thickness);
    }else if(value==Icon::Select) {
        draw->AddQuadFilled(point(.13F,.06F),point(.92F,.53F),point(.52F,.59F),point(.27F,.90F),color);
        draw->AddLine(point(.45F,.48F),point(.72F,.92F),color,thickness*1.7F);
    }else if(value==Icon::Play || value==Icon::Step) {
        const float x=value==Icon::Step?.1F:.25F;
        draw->AddTriangleFilled(point(x,.09F),point(x+.64F,.5F),point(x,.91F),color);
        if(value==Icon::Step)draw->AddLine(point(.85F,.1F),point(.85F,.9F),color,thickness*1.6F);
    }else if(value==Icon::Stop) {
        draw->AddRectFilled(point(.14F,.14F),point(.86F,.86F),color,size*.08F);
    }else if(value==Icon::Down) {
        draw->AddTriangleFilled(point(.20F,.36F),point(.80F,.36F),point(.5F,.68F),color);
    }else if(value==Icon::Snap) {
        for(int i=1;i<4;++i) {
            const float d=i*.25F;
            draw->AddLine(point(.08F,d),point(.92F,d),color,thickness);
            draw->AddLine(point(d,.08F),point(d,.92F),color,thickness);
        }
    }else if(value==Icon::Globe) {
        draw->AddCircle(point(.5F,.5F),size*.41F,color,0,thickness);
        draw->AddEllipse(point(.5F,.5F),{size*.19F,size*.41F},color,0,0,thickness);
        draw->AddLine(point(.1F,.5F),point(.9F,.5F),color,thickness);
    }else if(value==Icon::Local) {
        for(const float x:{.12F,.5F,.88F})draw->AddLine(point(x,.27F),point(x,.73F),color,thickness);
        draw->AddQuad(point(.12F,.27F),point(.5F,.06F),point(.88F,.27F),point(.5F,.46F),color,thickness);
        draw->AddLine(point(.12F,.73F),point(.5F,.94F),color,thickness);
        draw->AddLine(point(.88F,.73F),point(.5F,.94F),color,thickness);
        draw->AddLine(point(.5F,.46F),point(.5F,.94F),color,thickness);
    }else if(value==Icon::Info) {
        draw->AddCircle(point(.5F,.5F),size*.42F,color,0,thickness);
        draw->AddCircleFilled(point(.5F,.3F),size*.06F,color);
        draw->AddLine(point(.5F,.45F),point(.5F,.75F),color,thickness*1.2F);
    }else if(value==Icon::Warning) {
        draw->AddTriangle(point(.5F,.06F),point(.96F,.88F),point(.04F,.88F),color,thickness);
        draw->AddLine(point(.5F,.35F),point(.5F,.59F),color,thickness);
        draw->AddCircleFilled(point(.5F,.72F),size*.045F,color);
    }else if(value==Icon::Pause) {
        draw->AddLine(point(.3F,.2F),point(.3F,.8F),color,thickness*2);
        draw->AddLine(point(.7F,.2F),point(.7F,.8F),color,thickness*2);
    }else if(value==Icon::Create||value==Icon::Move) {
        draw->AddLine(point(.5F,.1F),point(.5F,.9F),color,thickness);
        draw->AddLine(point(.1F,.5F),point(.9F,.5F),color,thickness);
        if(value==Icon::Move){
            draw->AddTriangleFilled(point(.5F,0),point(.35F,.21F),point(.65F,.21F),color);
            draw->AddTriangleFilled(point(.5F,1),point(.35F,.79F),point(.65F,.79F),color);
            draw->AddTriangleFilled(point(0,.5F),point(.21F,.35F),point(.21F,.65F),color);
            draw->AddTriangleFilled(point(1,.5F),point(.79F,.35F),point(.79F,.65F),color);
        }
    }else if(value==Icon::Rotate||value==Icon::Settings) {
        draw->AddCircle(point(.5F,.5F),size*.34F,color,12,thickness);
        if(value==Icon::Settings)draw->AddCircle(point(.5F,.5F),size*.12F,color,0,thickness);
        else draw->AddTriangleFilled(point(.85F,.2F),point(.85F,.48F),point(.6F,.3F),color);
    }else if(value==Icon::Publish) {
        draw->AddLine(point(.5F,.15F),point(.5F,.72F),color,thickness);
        draw->AddLine(point(.25F,.4F),point(.5F,.15F),color,thickness);
        draw->AddLine(point(.75F,.4F),point(.5F,.15F),color,thickness);
        draw->AddLine(point(.15F,.85F),point(.85F,.85F),color,thickness);
    }else if(value==Icon::File||value==Icon::Scale) {
        draw->AddRect(point(.2F,.15F),point(.8F,.85F),color,0,0,thickness);
        if(value==Icon::Scale)draw->AddLine(point(.2F,.85F),point(.8F,.15F),color,thickness);
    }else if(value==Icon::Success) {
        draw->AddLine(point(.15F,.50F),point(.40F,.76F),color,thickness);
        draw->AddLine(point(.40F,.76F),point(.85F,.22F),color,thickness);
    }else {
        draw->AddCircle(point(.50F,.50F),size*.40F,color,0,thickness);
        draw->AddLine(point(.50F,.25F),point(.50F,.55F),color,thickness);
        draw->AddCircleFilled(point(.50F,.72F),size*.04F,color);
    }
}

inline void icon(Icon value,float size=0) {
    if(size<=0)size=ImGui::GetFontSize();
    const auto theme=ThemeTokens::dark();
    const auto color=value==Icon::Error?theme.error:value==Icon::Success?theme.success:
        value==Icon::Warning?theme.warning:theme.accent;
    drawIcon(value, ImGui::GetCursorScreenPos(), size, ImGui::GetColorU32(color));
    ImGui::Dummy({size,size});
}
}
