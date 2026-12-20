#include "editor/EditorSession.hpp"
#include "ecs/Components.hpp"
#include "render/ColorGradingLut.hpp"
#include "EditorRenderResourceStateChecks.hpp"

#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <iostream>
#include <string>

namespace {

std::filesystem::path uniquePath(const std::string& suffix) {
    const auto stamp = std::chrono::steady_clock::now()
        .time_since_epoch().count();
    return std::filesystem::temp_directory_path()
        / ("azurerender-session-" + std::to_string(stamp) + suffix);
}

}  // namespace

int main() {
    try {
        checkEditorRenderResourceState();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    {
        const auto root=uniquePath("-relative-grade");std::filesystem::create_directory(root);
        const auto path=root/"scene.azscene",lut=root/"grade.azlut";
        azurerender::saveColorGradingLut(lut,azurerender::makeIdentityColorGradingLut());
        auto document=azurerender::SceneDocument::fromAsset("test.gltf");document.save(path);
        auto relativeContext=std::make_shared<azurerender::EditorContext>(document,path);
        azurerender::EditorSession relativeSession(relativeContext);
        if(!relativeSession.edit("render.settings",{{"values",{{"gradeLut",{{"schemaVersion",1},{"asset","grade.azlut"},{"exposureMultiplier",1}}}}}}))return 96;
        relativeContext->save();relativeContext->reload();
        if(relativeContext->renderSettings().grade.lut.asset!="grade.azlut"
            ||relativeContext->renderSettings().grade.lut.resolvedAsset!=lut)return 97;
        std::filesystem::remove_all(root);
    }
    // Several independently identified emitters may share one scene node.
    {
        const auto path = uniquePath("-multiple-lights.azscene");
        auto document = azurerender::SceneDocument::fromAsset("test.gltf");
        const auto nodeId = document.nodes.front().id;
        document.lights.push_back({"first", nodeId, {1.0F, 0.0F, 0.0F}, 2.0F, 3.0F, true});
        document.lights.push_back({"second", nodeId, {0.0F, 1.0F, 0.0F}, 4.0F, 5.0F, false});
        document.lights[0].shape.characterResponse={true,.25F,.8F};
        azurerender::EditorContext lightContext(std::move(document), path);
        const auto* component = lightContext.ecs().tryGet<azurerender::ecs::LightComponent>(
            lightContext.entityForNode(0));
        if (component == nullptr || component->emitters.size() != 2
            || component->emitters[1].id != "second"
            || component->emitters[1].enabled) {
            return 1;
        }
        const auto& response=component->emitters[0].shape.characterResponse;
        if(!response.present||response.diffuseFloor!=.25F||response.compression!=.8F)return 98;
        lightContext.save();
        const auto loaded = azurerender::SceneDocument::load(path);
        if(!loaded.lights[0].shape.characterResponse.present||loaded.lights[0].shape.characterResponse.compression!=.8F)return 99;
        if (loaded.lights.size() != 2
            || loaded.lights[0].id != "first"
            || loaded.lights[1].id != "second"
            || loaded.lights[1].enabled
            || loaded.lights[1].intensity != 4.0F) {
            return 1;
        }
        std::filesystem::remove(path);
    }
    const auto scenePath = uniquePath(".azscene");
    const auto assetPath = uniquePath(".gltf");
    {
        std::ofstream asset(assetPath);
        asset << "asset-v1";
    }
    auto context = std::make_shared<azurerender::EditorContext>(
        azurerender::SceneDocument::fromAsset(assetPath), scenePath);
    azurerender::EditorSession session(context);
    if(!session.settings().describe().contains("editor.language")){std::cerr<<"Language preference must be registered\n";return 86;}
    if(session.settings().set("editor.language",2,azurerender::SettingSource::UserFile).passed)return 87;
    if(!session.settings().set("editor.language",1,azurerender::SettingSource::UserFile).passed)return 88;
    session.settings().applyPending();
    const auto languageFile=uniquePath("-language.json");session.settings().saveUser(languageFile);
    azurerender::EditorSession reopenedLanguage(context);
    if(!reopenedLanguage.settings().load(languageFile,azurerender::SettingSource::UserFile).passed)return 89;
    reopenedLanguage.settings().applyPending();std::filesystem::remove(languageFile);
    if(reopenedLanguage.settings().get("editor.language")!=1)return 90;


    {
        const auto& shadow = context->renderSettings().shadow;
        if (!shadow.cascadeFractions.empty()) return 111;
        const nlohmann::json splits = {{"2", {.375}}, {"4", {.0625, .25, .5}}};
        const auto change = [&](const nlohmann::json& values) {
            return session.edit("render.settings", {{"values", {{"shadowCascadeFractions", values}}}});
        };
        const auto matching = [&] {
            const auto& current = context->renderSettings().shadow.cascadeFractions;
            return current.two && current.four && (*current.two)[0] == .375F && (*current.four)[2] == .5F;
        };
        if (!change(splits) || !matching()) return 112;
        if (change({{"2", {.25}}, {"4", {.2, .2, .75}}}) || !matching()) return 113;
        if (!session.execute(azurerender::EditorCommand::Undo) ||
            !context->renderSettings().shadow.cascadeFractions.empty()) return 114;
        if (!session.execute(azurerender::EditorCommand::Redo) || !matching()) return 115;
        if (!session.execute(azurerender::EditorCommand::Undo)) return 116;
    }
    {
        const auto original=context->renderSettings().sky.mode;
        if(!session.edit("render.settings",{{"values",{{"skyMode",2},{"skyColor",{.1F,.2F,.3F}}}}})
            ||context->renderSettings().sky.mode!=azurerender::SkyMode::Solid)return 81;
        if(!session.execute(azurerender::EditorCommand::Undo)||context->renderSettings().sky.mode!=original)return 82;
        if(!session.execute(azurerender::EditorCommand::Redo)||context->renderSettings().sky.mode!=azurerender::SkyMode::Solid)return 83;
        if(session.edit("render.settings",{{"values",{{"skyMode",99}}}})||context->renderSettings().sky.mode!=azurerender::SkyMode::Solid)return 84;
        if(!session.execute(azurerender::EditorCommand::Undo))return 85;
    }
    {
        const auto lutPath=uniquePath(".azlut");azurerender::saveColorGradingLut(lutPath,azurerender::makeIdentityColorGradingLut());
        const auto fields=nlohmann::json{{"gradeLut",{{"schemaVersion",1},{"asset",lutPath.generic_u8string()},{"exposureMultiplier",1.5F}}}};
        if(!session.edit("render.settings",{{"values",fields}})||context->renderSettings().grade.lut.resolvedAsset!=lutPath)return 91;
        if(!session.execute(azurerender::EditorCommand::Undo)||!context->renderSettings().grade.lut.asset.empty())return 92;
        if(!session.execute(azurerender::EditorCommand::Redo)||context->renderSettings().grade.lut.exposureMultiplier!=1.5F)return 93;
        auto invalid=fields;invalid["gradeLut"]["asset"]="missing-color-grading.azlut";
        if(session.edit("render.settings",{{"values",invalid}})||context->renderSettings().grade.lut.asset!=lutPath.generic_u8string())return 94;
        if(!session.execute(azurerender::EditorCommand::Undo))return 95;
        std::filesystem::remove(lutPath);
    }
    // Returning to the saved content clears the document marker.
    context->save();
    session.edit("node.rename",{{"value","edited"}});
    static_cast<void>(session.execute(azurerender::EditorCommand::Undo));
    if(context->dirty()){std::cerr<<"Undo to checkpoint must clear dirty\n";return 1;}
    if(!session.edit("node.create")){std::cerr<<"Default create must allocate an identity\n";return 1;}
    const auto allocated=context->selectedNode()->id;
    session.edit("node.delete");
    if(!session.edit("node.create") || context->selectedNode()->id==allocated){std::cerr<<"Creation after deletion needs unique identity\n";return 1;}
    static_cast<void>(session.execute(azurerender::EditorCommand::Undo));
    static_cast<void>(session.execute(azurerender::EditorCommand::Undo));
    static_cast<void>(session.execute(azurerender::EditorCommand::Undo));
    // Session-owned commands can be attached to successive host lifetimes.
    if(!session.edits().registry().find("developer.describe")) {
        std::cerr<<"Developer commands must belong to the session lifetime\n";return 1;
    }
    const auto developerVersion=session.edits().version();
    if(session.edit("developer.describe")){std::cerr<<"Detached provider must be rejected\n";return 1;}
    auto firstOwner=std::make_shared<int>(1);
    std::weak_ptr<int> retiredOwner=firstOwner;
    azurerender::DeveloperServices firstServices;
    firstServices.operation=[firstOwner](const std::string& operation,const nlohmann::json&){
        if(operation!="developer.describe")throw std::logic_error("Provider must receive the registered operation");
        return nlohmann::json{{"generation",*firstOwner}};
    };
    session.setDeveloperServices(std::move(firstServices));firstOwner.reset();
    if(session.edit("developer.describe").value.at("generation")!=1){std::cerr<<"First provider must be used\n";return 1;}
    session.setDeveloperServices({});
    if(!retiredOwner.expired()){std::cerr<<"Detaching must release provider ownership\n";return 1;}
    if(session.edit("developer.describe")){std::cerr<<"Retired provider must be rejected\n";return 1;}
    azurerender::DeveloperServices secondServices;
    secondServices.operation=[](const std::string&,const nlohmann::json&){return nlohmann::json{{"generation",2}};};
    session.setDeveloperServices(std::move(secondServices));
    if(session.edit("developer.describe").value.at("generation")!=2){std::cerr<<"Second provider must replace the first\n";return 1;}
    if(session.edit("preview.resize",{{"handle",1},{"extent",{0,128}}})){std::cerr<<"Provider parameters require schema validation\n";return 1;}
    if(!session.edit("preview.resize",{{"handle",1},{"extent",{1,4096}}})){std::cerr<<"Declared range endpoints must be accepted\n";return 1;}
    if(session.edit("preview.resize",{{"handle",1},{"extent",{4097,128}}})){std::cerr<<"Values above the declared maximum must be rejected\n";return 1;}
    if(session.edits().version()!=developerVersion){std::cerr<<"Developer services must preserve document version\n";return 1;}
    session.setDeveloperServices({});
    azurerender::RenderSettings liveSettings;
    context->attachRenderSettings(liveSettings);
    context->beginEdit();
    liveSettings.outline.strength = 0.73F;
    context->markDirty();
    assert(session.saveOnClose());
    assert(!context->dirty());
    assert(std::filesystem::exists(scenePath));
    liveSettings.outline.strength = 0.12F;
    assert(session.execute(azurerender::EditorCommand::Reload));
    assert(liveSettings.outline.strength == 0.73F);

    assert(session.execute(azurerender::EditorCommand::ResetLayout));
    assert(session.consumeLayoutResetRequest());
    assert(!session.consumeLayoutResetRequest());

    // Node graph editing: add children, remove a subtree, reload.
    assert(context->scene().nodes.size() == 1);
    assert(context->scene().nodes[0].parentId.empty());
    context->addChildNode(0);
    assert(context->scene().nodes.size() == 2);
    assert(context->scene().nodes[1].parentId
        == context->scene().nodes[0].id);
    context->selectNode(1);
    context->setSelectedNodeName("Prefab Instance");
    context->setSelectedNodePrefab("prefabs/character.azprefab");
    context->setSelectedNodeInstance("hero-template");
    context->setGizmoTranslation({1.0F, 2.0F, 3.0F});
    assert(context->scene().nodes[1].translation[2] == 3.0F);
    assert(session.execute(azurerender::EditorCommand::Undo));
    assert(context->scene().nodes[1].translation[2] == 0.0F);
    assert(session.execute(azurerender::EditorCommand::Redo));
    assert(context->scene().nodes[1].translation[2] == 3.0F);
    context->addChildNode(1);
    context->addChildNode(1);
    assert(context->scene().nodes.size() == 4);
    context->removeNode(1);
    assert(context->scene().nodes.size() == 1);
    context->removeNode(0);  // root removal is a no-op
    assert(context->scene().nodes.size() == 1);

    context->markDirty();
    assert(session.execute(azurerender::EditorCommand::Save));
    assert(!context->dirty());

    const auto statuses = context->resourceStatuses();
    assert(statuses.size() == 1);
    assert(statuses[0].exists);
    assert(statuses[0].dependentNodeCount == 1);
    std::filesystem::last_write_time(
        assetPath,
        std::filesystem::last_write_time(assetPath)
            + std::chrono::seconds(2));
    assert(session.execute(azurerender::EditorCommand::ReloadAssets));
    assert(session.consumeAssetReloadRequest());
    assert(!session.consumeAssetReloadRequest());

    session.setCaptureLabel("Hero Front 01.png");
    assert(session.captureLabel() == "Hero_Front_01_png");
    assert(session.execute(azurerender::EditorCommand::Capture));
    std::string captureLabel;
    assert(session.consumeCaptureRequest(captureLabel));
    assert(captureLabel == "Hero_Front_01_png");
    assert(!session.consumeCaptureRequest(captureLabel));
    assert(std::filesystem::exists(scenePath));

    // Reload restores the persisted single-node document.
    assert(session.execute(azurerender::EditorCommand::Reload));
    assert(context->scene().nodes.size() == 1);
    assert(!context->dirty());

    const auto invalidPath = uniquePath("/missing/scene.azscene");
    auto invalidContext = std::make_shared<azurerender::EditorContext>(
        azurerender::SceneDocument::fromAsset("test.gltf"), invalidPath);
    azurerender::EditorSession invalidSession(invalidContext);
    invalidContext->markDirty();
    assert(!invalidSession.execute(azurerender::EditorCommand::Save));
    assert(invalidContext->dirty());
    assert(!invalidSession.lastError().empty());

    std::filesystem::remove(scenePath);
    std::filesystem::remove(assetPath);
    return 0;
}
