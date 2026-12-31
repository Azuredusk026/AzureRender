#include "ui/localization/Localization.hpp"
#include <string>
#include <iostream>
using namespace azurerender::ui;
int main(){
    for (const auto& pair : {std::pair{"文件","File"}, {"编辑","Edit"}, {"资源","Assets"},
            {"物体","Object"}, {"组件","Component"}, {"工具","Tools"}, {"窗口","Window"}, {"帮助","Help"},
            {"全部保存","Save all"}, {"构建与发布…","Build and publish…"}, {"常规","General"},
            {"布局","Layouts"}, {"渲染与诊断","Rendering and diagnostics"}, {"控制台","Console"},
            {"包管理器…","Package Manager…"}, {"快速入门文档","Quick start guide"}, {"关于 Azure Studio","About Azure Studio"}}) {
        if (std::string(translate(pair.first, Language::English)) != pair.second ||
            std::string(translate(pair.second, Language::Chinese)) != pair.first) return 8;
    }
    setLanguage(Language::Chinese);if(std::string(tr("Save"))!="保存")return 1;
    if(std::string(tr("NPR Study###npr-study"))!="NPR 研究###npr-study"||
       std::string(tr("Local Lighting  %.2f"))!="局部补光  %.2f"||
       std::string(tr("Freeze Graph"))!="冻结渲染图")return 7;
    if(std::string(tr("mipFilter"))!="多级纹理过滤"||std::string(tr("Mip bias"))!="多级纹理偏移")return 6;
    setLanguage(Language::English);if(std::string(tr("场景###viewport"))!="Scene###viewport")return 2;
    if(std::string(tr("项目：%s"))!="Project: %s")return 3;
    if(std::string(tr("user-defined.asset"))!="user-defined.asset")return 4;
    const char* retained=tr("保存");setLanguage(Language::Chinese);
    if(std::string(retained)!="Save"||std::string(tr("场景###viewport"))!="场景###viewport")return 5;
    std::cout<<"Language switching, stable panel IDs, formatting and user text passed\n";
}
