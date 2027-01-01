#include "editor/plugins/ProjectToolbar.hpp"
#include "ui/localization/Localization.hpp"
#include "editor/panels/CorePanels.hpp"
#include "ui/BrandMark.hpp"
#include "ui/Widgets.hpp"
#include "ui/UiScopes.hpp"
#include "platform/WindowIcon.hpp"
#include "platform/HostFrontend.hpp"
#include "runtime/InputPreferences.hpp"
#include "ImGuiEditorLayer.hpp"
#include "editor/plugins/EditorPlugins.hpp"
#include "editor/workbench/WorkbenchPresetService.hpp"
#include "render/RenderMath.hpp"
#include "render/CameraProjection.hpp"
#include <cstdio>
#include "input/EditorInputRouter.hpp"
#include "EditorTheme.hpp"
#include "panels/UiCatalogPanel.hpp"
#include "shell/EditorChrome.hpp"
#include "resources/ResourceLocator.hpp"
#include "foundation/Environment.hpp"
#include <GLFW/glfw3.h>
#include <cstdlib>
#include "reflection/Registry.hpp"
#include "runtime/ComponentRegistry.hpp"
#include "ecs/Components.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "extensions/EditorExtensions.hpp"
#include "editor/GameplayDebugGeometry.hpp"

#ifdef AZURERENDER_HAS_IMGUI
#include <imgui.h>
#include "ui/Containers.hpp"
#include "shell/EditorActions.hpp"
#include "shell/AssetCreation.hpp"
#include "ui/PreviewImage.hpp"
#include "editor/environment/StudioLightPicker.hpp"
#include "ImGuizmo.h"
#ifdef IMGUI_HAS_DOCK
#include <imgui_internal.h>
#endif
#if __has_include(<backends/imgui_impl_glfw.h>)
#include <backends/imgui_impl_glfw.h>
#include <backends/imgui_impl_vulkan.h>
#else
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <functional>
#include <fstream>
#include <stdexcept>
#include <utility>
#include <set>
#endif

namespace azurerender {

GameUiPreview* ImGuiEditorLayer::uiPreview() { return session_->plugins().preview(); }

#ifdef AZURERENDER_HAS_IMGUI

namespace {

void loadStudioFonts(ImGuiIO& io) {
    const auto windows = environmentPath("WINDIR");
    const auto systemFont = [&](const char* file) {
        return windows ? *windows / "Fonts" / file : std::filesystem::path{};
    };
    const auto load = [&](const std::filesystem::path& path, const char* name, bool merge = false) -> ImFont* {
        std::error_code error;
        if (path.empty() || !std::filesystem::is_regular_file(path, error)) return nullptr;
        ImFontConfig config;
        config.MergeMode = merge;
        config.Flags |= ImFontFlags_NoLoadError;
        // Keep the 14 px line box. The platform faces reserve generous ascent
        // and descent space, leaving small caps hard to read at desktop scale.
        config.ExtraSizeScale = 1.15F;
        std::snprintf(config.Name, sizeof(config.Name), "%s", name);
        return io.Fonts->AddFontFromFileTTF(path.u8string().c_str(), 14.F, &config);
    };

    std::filesystem::path regular;
    try {
        regular = ResourceLocator{}.publicAsset("fonts/NotoSansCJKsc-Regular.otf");
    } catch (const std::runtime_error&) {
        regular = systemFont("msyh.ttc");
    }
    io.FontDefault = load(systemFont("segoeui.ttf"), "Azure Studio Regular");
    auto* cjk = load(regular, "Noto Sans CJK", io.FontDefault != nullptr);
    if (!io.FontDefault) io.FontDefault = cjk ? cjk : io.Fonts->AddFontDefault();

    // Each weight owns its fallback chain. Changing languages never rebuilds the atlas.
    auto* title = load(systemFont("seguisb.ttf"), ui::boldFontName);
    if (!title) title = load(systemFont("segoeuib.ttf"), ui::boldFontName);
    auto* cjkTitle = load(systemFont("msyhbd.ttc"), ui::boldFontName, title != nullptr);
    if (!cjkTitle) cjkTitle = load(systemFont("msjhbd.ttc"), ui::boldFontName, title != nullptr);
    if (!cjkTitle && title) load(regular, "CJK fallback", true);
}

#ifdef IMGUI_HAS_DOCK
// The dock builder also registers closed tabs in the ini settings. A tab has
// no order until first use. Preserve ordered tabs and explicitly floating windows.
ImGuiID dockSlot(std::string_view id) {
    const auto key = ImHashStr(("###" + std::string(id)).c_str());
    if (const auto* window = ImGui::FindWindowByID(key)) return window->DockId;
    const auto* settings = ImGui::FindWindowSettingsByID(key);
    return settings ? settings->DockId : 0;
}

struct InitialPanelDock {
    std::string name;
    ImGuiID target = 0;
    ImVec2 left{}, right{};

    explicit InitialPanelDock(std::string_view panel) {
        const auto anchor = EditorWorkspace::defaultDockAnchor(panel);
        if (anchor.empty() || ImGui::GetCurrentContext()->MovingWindow) return;
        name = "###" + std::string(panel);
        const auto* window = ImGui::FindWindowByName(name.c_str());
        if (window && (window->DockId == 0 || (window->WasActive && window->DockOrder >= 0))) return;
        const auto* saved = ImGui::FindWindowSettingsByID(ImHashStr(name.c_str()));
        if (window && window->DockOrder >= 0) target = window->DockId;
        else if (!window && saved && (saved->DockOrder >= 0 || saved->DockId == 0)) target = saved->DockId;
        else {
            target = dockSlot(anchor);
            if (!target && anchor == "assets") target = dockSlot("console");
            if (!target) return;
        }
        if (target && !ImGui::DockBuilderGetNode(target)) return;
        if (const auto* node = ImGui::DockBuilderGetNode(dockSlot("outliner"))) left = node->Size;
        if (const auto* node = ImGui::DockBuilderGetNode(dockSlot("inspector"))) right = node->Size;
        ImGui::SetNextWindowDockID(target);
        pending = true;
    }

    // A panel may supply its own first-use dock and resize the suggested
    // column during draw(). Keep the host's slot and the user's column width.
    void finish(EditorWorkspace& workspace, const std::string& id) const {
        if (!pending) return;
        auto* window = ImGui::FindWindowByName(name.c_str());
        if (!window || window->DockId == target) return;
        const auto side = window->DockId;
        const auto size = side == dockSlot("outliner") ? left : side == dockSlot("inspector") ? right : ImVec2{};
        if (size.x > 0 && size.y > 0 && window->DockNode && window->DockNode->Size.x != size.x)
            ImGui::DockBuilderSetNodeSize(side, size);
        // DockBuilderDockWindow clears the order of an already restored tab.
        // Move this existing window without discarding its saved position.
        ImGui::SetWindowDock(window, target, ImGuiCond_Always);
        workspace.requestPanelFocus(id);
    }
private:
    bool pending = false;
};
#else
void setFallbackPanelRect(
    const float x,
    const float y,
    const float width,
    const float height) {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({display.x * x, display.y * y}, ImGuiCond_Always);
    ImGui::SetNextWindowSize(
        {display.x * width, display.y * height}, ImGuiCond_Always);
}
#endif

class CallbackEditorPanel final : public IEditorPanel {
public:
    CallbackEditorPanel(
        const std::string_view id,
        const std::string_view title,
        std::function<void(PanelContext&)> draw)
        : id_(id), title_(title), draw_(std::move(draw)) {}

    [[nodiscard]] std::string_view id() const noexcept override { return id_; }
    [[nodiscard]] std::string_view title() const noexcept override {
        return title_;
    }
    void draw(PanelContext& context) override { draw_(context); }

private:
    std::string_view id_;
    std::string_view title_;
    std::function<void(PanelContext&)> draw_;
};

}  // namespace

ImGuiEditorLayer::ImGuiEditorLayer(std::shared_ptr<EditorSession> session)
    : session_(std::move(session)),
      workspace_(session_ ? session_->workspace() : throw std::invalid_argument("ImGui editor requires an editor session")) {
    context_ = &session_->context();
    installPath_=ResourceLocator{}.installationRoot().u8string();
    if(!context_->isProject())workspace_.setVisible("projects",true);
    EditorPanelRegistry registry;
    const auto addPanel = [&registry](
                              const char* id,
                              const char* title,
                              std::function<void(PanelContext&)> draw) {
        registry.registerFactory(
            {std::string("panel.") + id, 1, {"editor.panel"}, {}},
            [id, title, draw = std::move(draw)] {
                return std::make_unique<CallbackEditorPanel>(
                    id, title, draw);
            });
    };
    addPanel("viewport", "Viewport", [this](PanelContext& context) { drawViewportPanel(context); });
    addPanel("capture", "Capture", [this](PanelContext& context) { drawCapturePanel(context); });
    addPanel("console", "Console", [this](PanelContext& context) { drawConsolePanel(context); });
    addPanel("build", "Build Game", [this, project = std::filesystem::path{}](PanelContext& context) mutable {
        if (context.view().isProject() && session_->context().project().file != project) {
            project = session_->context().project().file;
            outputPath_.clear();
            buildReplace_ = false;
            buildFilterExamples_ = false;
            buildKeepExamples_.clear();
            buildExampleChoices_.clear();
            buildExampleError_.clear();
        }
        drawBuildPanel(context);
    });
    addPanel("animation", "Animation Preview", [this](PanelContext& context) { drawAnimationPanel(context); });
    addPanel("render-graph", "Render Graph", [this](PanelContext&) {
        ImGui::SetNextWindowSize({860 * dpi_, 380 * dpi_}, ImGuiCond_FirstUseEver);
        ui::WindowScope window(ui::tr("Render Graph###render-graph"), workspace_.open("render-graph"));
        if (window) drawRenderGraphPanel();
    });
    addPanel("workbench-presets", "Draft Presets", [this](PanelContext&) {
        ImGui::SetNextWindowSize({360 * dpi_, 650 * dpi_}, ImGuiCond_FirstUseEver);
        ui::WindowScope window(ui::tr("Draft Presets###workbench-presets"), workspace_.open("workbench-presets"));
        if (window) drawWorkbenchPresetsPanel();
    });
    addPanel("gameplay-debug", "Gameplay Debug", [this](PanelContext& context) { drawGameplayDebugPanel(context); });
    addPanel("settings", "Settings", [this](PanelContext& context) { drawSettingsPanel(context); });
    addPanel("projects", "Projects", [this](PanelContext& context) { drawProjectBrowserPanel(context); });
    addPanel("environment", "Environment", [this](PanelContext& context) { drawEnvironmentPanel(context); });
    workspace_.registerPanel("scripts","脚本制作",false);
    workspace_.registerPanel("problems","Problems",false);
    workspace_.registerPanel("assistance","内容辅助",false);
    workspace_.registerPanel("prefabs","预制体制作",false);
    addPanel("prefabs", "Prefab Authoring", [this](PanelContext& context) { drawPrefabAuthoringPanel(context); });
    addPanel("assistance", "Content Assistance", [this](PanelContext& context) { drawContentAssistancePanel(context); });
    addPanel("scripts", "Script Authoring", [this](PanelContext& context) { drawScriptAuthoringPanel(context); });
    addPanel("problems", "Problems", [this](PanelContext& context) { drawProblemsPanel(context); });
    if (developerTools_.enabled()) {
        workspace_.registerPanel("ui-catalog", "控件目录", false);
        addPanel("ui-catalog", "控件目录", [this](PanelContext&) {
            drawUiCatalog(workspace_.open("ui-catalog"), [this](const auto& id) { observeWidget(id); });
        });
    }
    actions_ = std::make_unique<EditorActions>(*session_, notifications_, [this] { outlinerPanel_->requestRename(); });
    CorePanelServices services{*session_,workspace_,dpi_,widgets_,
        [this](const auto& id){observeWidget(id);},
        [this](const auto& id){notifications_.copyId(id);},
        [this](const auto& error){notifications_.toasts.post("import-error",std::string(ui::tr("资源导入失败"))+"  "+error, ui::StatusKind::Error);},
        actions_->clipboard, notifications_,
        [this](nlohmann::json request){assetPanel_->presentation.exportRequest_=std::move(request);assetPanel_->presentation.exportDialogRequested_=true;},
        [this](const auto& node){drawMaterialSlots(node);},[this](const auto& node){drawPhysicsAuthoring(node);},
        [this]{drawTextureAssetPanel();},[this](const auto& asset){openMaterialAsset(asset);},
        [this](auto handle){return previewTexture(handle);},
        [this](const auto* label,auto& value,const auto& purpose,bool directory,const auto& extensions){drawPathInput(label,value,purpose,directory,extensions);}};
    registry.registerFactory({"panel.outliner",1,{"editor.panel"},{}},[this,services]{auto panel=std::make_unique<OutlinerPanel>(services);outlinerPanel_=panel.get();return panel;});
    registry.registerFactory({"panel.inspector",1,{"editor.panel"},{}},[this,services]{auto panel=std::make_unique<InspectorPanel>(services);inspectorPanel_=panel.get();return panel;});
    registry.registerFactory({"panel.assets",1,{"editor.panel"},{}},[this,services]{auto panel=std::make_unique<AssetBrowserPanel>(services);assetPanel_=panel.get();return panel;});
    panels_=registry.createAll();
    // Stable workspace order also keeps docking tab submission deterministic.
    const auto order=[this](std::string_view id){const auto& declarations=workspace_.panels();return std::find_if(declarations.begin(),declarations.end(),[&](const auto& panel){return panel.id==id;})-declarations.begin();};
    std::stable_sort(panels_.begin(),panels_.end(),[&](const auto& a,const auto& b){return order(a->id())<order(b->id());});
    auto extensions=session_->panelRegistry().createAll();
    for(auto& panel:extensions) {
        workspace_.registerPanel(std::string(panel->id()),std::string(panel->title()),false);
        panels_.push_back(std::move(panel));
    }
}

ImGuiEditorLayer::~ImGuiEditorLayer() {
    shutdownVulkan();
}

void ImGuiEditorLayer::initialize(
    const HostFrontend& frontend,
    const VkInstance instance,
    const VkPhysicalDevice physicalDevice,
    const VkDevice device,
    const std::uint32_t queueFamily,
    const VkQueue queue,
    const VkRenderPass renderPass,
    const std::uint32_t imageCount, const VkFormat colorFormat) {
    if (initialized_) {
        shutdownVulkan();
    }
    device_ = device;
    dockingLayoutInitialized_ = false;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
#ifdef IMGUI_HAS_DOCK
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
#endif
    frontend_ = &frontend;
    auto* window = frontend.nativeHandle();
    setWindowIcon(window,64,ui::brandPixels(64));
    windowTitle_ = EditorChrome::windowTitle(session_->context(), session_->activePluginDirty());
    glfwSetWindowTitle(window, windowTitle_.c_str());
    configDirectory_=EditorWorkspace::configDirectory();
    try{session_->setPathHistoryFile(configDirectory_/"path-history.json");}catch(const std::exception& error){session_->log(std::string("Path history: ")+error.what());}
    io.IniFilename=nullptr;
    updateProjectWorkspace(true);
    if(const auto* value=std::getenv("AZURERENDER_EDITOR_DPI"))dpiOverride_=std::stof(value);
    dpi_ = dpiOverride_ > 0 ? dpiOverride_ : frontend.contentScale();
    dpi_=std::clamp(dpi_*session_->settings().get("editor.scale").get<float>(),.75F,3.F);
    EditorTheme::apply(dpi_);
    loadStudioFonts(io);
    if(uiFrame_==0)if(const auto path=environmentPath("AZURERENDER_EDITOR_UI_ACTIONS")) {
        std::ifstream file(*path);file>>uiActions_;
        if(!uiActions_.is_array())throw std::invalid_argument("UI actions must be an array");
        // Recorded input uses the same ImGui hit tests as live input. Opt in
        // to ImGui's cursor so framebuffer captures also show its position.
        if (const char* cursor = std::getenv("AZURERENDER_EDITOR_UI_CURSOR"))
            io.MouseDrawCursor = !uiActions_.empty() && std::string_view(cursor) == "1";
    }

    if (!ImGui_ImplGlfw_InitForVulkan(window, true)) {
        ImGui::DestroyContext();
        throw std::runtime_error("ImGui GLFW backend initialization failed");
    }

    constexpr std::array<VkDescriptorPoolSize, 11> poolSizes = {{
        {VK_DESCRIPTOR_TYPE_SAMPLER, 1000},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000},
        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1000},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000},
        {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1000},
        {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1000},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000},
        {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1000},
    }};
    const VkDescriptorPoolCreateInfo poolInfo{
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        nullptr,
        VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
        1000 * static_cast<std::uint32_t>(poolSizes.size()),
        static_cast<std::uint32_t>(poolSizes.size()),
        poolSizes.data(),
    };
    if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptorPool_)
        != VK_SUCCESS) {
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        throw std::runtime_error("ImGui descriptor pool creation failed");
    }

    ImGui_ImplVulkan_InitInfo initInfo{};
    initInfo.ApiVersion = VK_API_VERSION_1_3;
    initInfo.Instance = instance;
    initInfo.PhysicalDevice = physicalDevice;
    initInfo.Device = device;
    initInfo.QueueFamily = queueFamily;
    initInfo.Queue = queue;
    initInfo.DescriptorPool = descriptorPool_;
    initInfo.MinImageCount = 2;
    initInfo.ImageCount = imageCount;
    initInfo.PipelineInfoMain.RenderPass = renderPass;
    initInfo.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    const bool srgb=colorFormat==VK_FORMAT_B8G8R8A8_SRGB || colorFormat==VK_FORMAT_R8G8B8A8_SRGB;
    const auto shader=ResourceLocator{}.shaderDirectory()/(srgb?"editor_ui_srgb.frag.spv":"editor_ui.frag.spv");
    std::ifstream bytecode(shader,std::ios::binary|std::ios::ate);
    const auto bytes=bytecode.tellg();
    if(bytes<=0 || bytes%4!=0)throw std::runtime_error("Editor UI shader is invalid");
    uiFragmentCode_.resize(static_cast<std::size_t>(bytes)/4);bytecode.seekg(0);
    bytecode.read(reinterpret_cast<char*>(uiFragmentCode_.data()),bytes);
    initInfo.CustomShaderFragCreateInfo.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    initInfo.CustomShaderFragCreateInfo.codeSize=uiFragmentCode_.size()*4;
    initInfo.CustomShaderFragCreateInfo.pCode=uiFragmentCode_.data();
    if (!ImGui_ImplVulkan_Init(&initInfo)) {
        vkDestroyDescriptorPool(device, descriptorPool_, nullptr);
        descriptorPool_ = VK_NULL_HANDLE;
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        throw std::runtime_error("ImGui Vulkan backend initialization failed");
    }
    initialized_ = true;
    buildPreview_ = std::make_unique<ui::PreviewImage>(srgb);
    studioLights_ = std::make_unique<StudioLightPicker>(srgb);
}

void ImGuiEditorLayer::shutdownVulkan() {
    if (!initialized_) {
        return;
    }
    setNavigationCapture(false);
    workspace_.overlayPolicies=session_->viewportOverlayPolicies();
    try { ImGui::SaveIniSettingsToDisk(iniPath_.c_str());workspace_.save(layoutDirectory_); }
    catch(const std::exception& error){context_->log(std::string("Workspace: ")+error.what());}
    for (const VkDescriptorSet texture : viewportTextures_) {
        ImGui_ImplVulkan_RemoveTexture(texture);
    }
    viewportTextures_.clear();
    for(const auto& entry:previewTextures_)ImGui_ImplVulkan_RemoveTexture(entry.second.texture);
    previewTextures_.clear();
    ImGui_ImplVulkan_Shutdown();
    buildPreview_.reset();
    studioLights_.reset();
    if (descriptorPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
        descriptorPool_ = VK_NULL_HANDLE;
    }
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    device_ = VK_NULL_HANDLE;
    frontend_ = nullptr;
    initialized_ = false;
}

void ImGuiEditorLayer::newFrame(float fixedDeltaSeconds) {
    if (!initialized_) {
        return;
    }
    session_->pollModel();
    ImGui_ImplVulkan_NewFrame();
    updateProjectWorkspace(false);
    ImGui_ImplGlfw_NewFrame();
    if(fixedDeltaSeconds>0)ImGui::GetIO().DeltaTime=fixedDeltaSeconds;
    session_->settings().applyPending();
    if (settingsState_.sync(*session_)) settingsSaveRequested_ = true;
    ui::setLanguage(static_cast<ui::Language>(session_->settings().get("editor.language").get<int>()));
    const auto compact=session_->settings().get("editor.compact").get<bool>();
    if(compactPreference_!=compact){compactPreference_=compact;workspaceRebuildRequested_=true;dockingLayoutInitialized_=false;}
    if(settingsSaveRequested_) {
        settingsSaveRequested_=false;
        try{session_->settings().saveUser(session_->userSettingsPath().empty()?configDirectory_/"settings.json":session_->userSettingsPath());settingsState_.preferenceSaveError.clear();}
        catch(const std::exception& error) {
            settingsState_.preferenceSaveError = error.what();
            notifications_.toasts.post("preferences-error", ui::tr("个人偏好保存失败，请在设置中重试。"), ui::StatusKind::Error);
        }
    }
    float nextDpi = dpiOverride_ > 0 ? dpiOverride_ : frontend_->contentScale();
    nextDpi=std::clamp(nextDpi*session_->settings().get("editor.scale").get<float>(),.75F,3.F);
    if (std::abs(nextDpi-dpi_) > .01F) {
        dpi_ = nextDpi;
        EditorTheme::apply(dpi_);
        dockingLayoutInitialized_ = false;
        workspaceRebuildRequested_ = true;
    }
    auto& style = ImGui::GetStyle();
    const bool shortWindow = compact || ImGui::GetIO().DisplaySize.y <= 800*dpi_;
    style.Colors[ImGuiCol_ModalWindowDimBg] = {0.035F, 0.045F, 0.065F, 0.68F};
    style.DockingNodeHasCloseButton = false; // Individual tabs own the close action.
    style.WindowMenuButtonPosition = shortWindow ? ImGuiDir_None : ImGuiDir_Left;
    style.FramePadding = shortWindow ? ImVec2(5*dpi_, 3*dpi_) : ImVec2(8*dpi_, 7*dpi_);
    style.WindowPadding = shortWindow ? ImVec2(5*dpi_, 5*dpi_) : ImVec2(8*dpi_, 8*dpi_);
    style.ScrollbarSize = (shortWindow ? 10.F : 14.F)*dpi_;
    ++uiFrame_;injectUiEvents();
    ImGui::NewFrame();
    ImGuizmo::BeginFrame();
}

void ImGuiEditorLayer::drawPanels() {
    if (!initialized_) {
        return;
    }
    context_=&session_->context();
    outlinerPanel_->commitBlurredRename();
    widgets_=nlohmann::json::object();
    actions_->clipboard.bind(*session_);
    registerAssetCreation(*session_);
    auto* toolbar = session_->plugins().service<IProjectToolbar>();
    if (toolbar && session_->projectView().compactToolbar() && !session_->playing())
        toolbar->draw(*session_, {dpi_, [this](const auto& id) { observeWidget(id); },
            [this](const auto& id, const auto& rect) { observeWidget(id, rect); }});
    else EditorChrome::draw(*session_, workspace_, dpi_, [this](const auto& id) { observeWidget(id); },
                       &notifications_, actions_.get(), assetPanel_, samplingCanvas());
    // Starting the game can originate in any dock, including a tab that
    // covers the viewport. Reveal it once. Later tab choices stay with the user.
    const bool inGame = !session_->editCameraActive();
    const bool enteringGame = inGame && !viewportVisibleBeforePlay_.has_value();
    if (enteringGame) {
        viewportVisibleBeforePlay_ = workspace_.visible("viewport");
        workspace_.setVisible("viewport", true);
    } else if (!inGame && viewportVisibleBeforePlay_) {
        if (!*viewportVisibleBeforePlay_) workspace_.setVisible("viewport", false);
        viewportVisibleBeforePlay_.reset();
    }
    // DockSpace measures and renders window titles here, before the panel bodies.
    ui::pushBoldFont();
    drawWorkspace();
    ui::popBoldFont();
    const bool focusHierarchy=session_->selection().consumeHierarchyFocus();
    if(focusHierarchy)workspace_.setVisible("outliner",true);
    const ImGuiIO& io = ImGui::GetIO();
    viewportFocused_=false;viewportAcceptsShortcuts_=false;
    gameCaptureRequested_=false;gameInputAllowed_=false;
    const bool nativeFocus=!io.AppFocusLost;
    if(session_->references().active()&&(!nativeFocus||ImGui::IsKeyPressed(ImGuiKey_Escape,false)))session_->edit("reference.cancel");
    if(!nativeFocus || !workspace_.visible("viewport")) {
        cancelViewportGizmo();navigationButton_=-1;viewportInput_={};
        setNavigationCapture(false);
    }
    const EditorPanelUi panelUi{dpi_, [this](const auto& id) { observeWidget(id); },
        [this](const auto& id, const auto& rect) { observeWidget(id, rect); }};
    const auto drawPanel = [&](const std::unique_ptr<IEditorPanel>& panel) {
        if (!workspace_.offered(std::string(panel->id()))) {
            workspace_.setVisible(std::string(panel->id()), false);
            return;
        }
        if(!workspace_.visible(std::string(panel->id())))return;
#ifdef IMGUI_HAS_DOCK
        const InitialPanelDock dock(panel->id());
#endif
        if (actions_->consumeFocus(panel->id()) || (focusHierarchy && panel->id()=="outliner")) ImGui::SetNextWindowFocus();
        const bool watchControls = session_->playing() && !session_->building() && panel->id()=="gameplay-debug";
        const bool editable=panel->id()=="viewport" || panel->id()=="console" || panel->id()=="capture" ||
                            panel->id()=="render-graph" || watchControls;
        {
            const bool locked = (session_->playing() || session_->building()) && !editable &&
                                panel->id() != "build" && panel->id() != "settings";
            ui::ScopedDisabled disabled(locked, ui::tr("请先停止预览或等待发布结束。"));
            auto panelContext = session_->panelContext();
            panelContext.setUi(panelUi);
            panel->draw(panelContext);
        }
        const std::string id(panel->id());
#ifdef IMGUI_HAS_DOCK
        dock.finish(workspace_, id);
#endif
        if (!workspace_.visible(id)) {
            // ImGui writes the close request into the window's open flag.
            workspace_.setVisible(id, true);
            session_->edit("workspace.panel", {{"id", id}, {"visible", false}});
        }
    };
    for (const auto& panel : panels_) drawPanel(panel);
    for (const auto& panel : session_->plugins().panels()) drawPanel(panel);
    for (const auto& hook : session_->plugins().views().endFrame.entries()) hook.second();
    // A later docked tab can take focus on its first Begin. Select the preview
    // controls only once, after every tab in the new dock has appeared.
    if (focusDrafts_) {
        if (workspace_.visible("workbench-presets")) ImGui::SetWindowFocus("Draft Presets###workbench-presets");
        focusDrafts_ = false;
    }
    if (std::exchange(focusAssets_, false) && workspace_.visible("assets")) {
        ImGui::SetWindowFocus(ui::tr("资源浏览器###assets"));
        if (workspace_.visible("viewport")) ImGui::SetWindowFocus(ui::tr("场景###viewport"));
    }
    if (enteringGame) ImGui::SetWindowFocus(ui::tr("游戏###viewport"));
    drawAssetTransferPanel();
    drawMaterialAssetPanel();
    if (!fileDrops_.empty() && !session_->dropImporting() && !session_->context().importing()) {
        const auto previousError = session_->lastError();
        processFileDrops();
        // Rejected drops never reach the asynchronous task list.
        if (session_->lastError() != previousError && !session_->lastError().empty())
            notifications_.toasts.post("import-error", std::string(ui::tr("资源导入失败")) + "  " +
                                       session_->lastError(), ui::StatusKind::Error);
    }
    if(session_->assetRevealPending()){
        workspace_.setVisible("assets",true);
        ImGui::SetWindowFocus(ui::tr("资源浏览器###assets"));
    }
    const auto* nav=ImGui::GetCurrentContext()->NavWindow;
    const bool sceneFocus=viewportFocused_ || (nav && std::string(nav->Name).find("###outliner")!=std::string::npos);
    const bool modal=ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId|ImGuiPopupFlags_AnyPopupLevel);
    std::map<std::string,std::string> bindings;
    for(const auto& entry:std::vector<std::pair<const char*,const char*>>{{"W","move"},{"E","rotate"},{"R","scale"},{"Q","select"},{"F","frame"}})
        bindings[entry.first]=session_->settings().get(std::string("editor.shortcuts.")+entry.second).get<std::string>();
    for(int key=ImGuiKey_NamedKey_BEGIN;key<ImGuiKey_NamedKey_END;++key) {
        const auto imguiKey=static_cast<ImGuiKey>(key);
        if(!ImGui::IsKeyPressed(imguiKey,false))continue;
        EditorInputEvent event;event.key=ImGui::GetKeyName(imguiKey);event.ctrl=io.KeyCtrl;
        event.text=io.WantTextInput || ImGui::IsAnyItemActive();event.modal=modal;
        event.scene=sceneFocus;event.viewport=viewportFocused_;event.navigating=navigationButton_>=0;
        event.playing=session_->playing();event.simulating=session_->simulating();event.building=session_->building();
        if (actions_->route(event, gameInputAllowed_ || gameCaptureRequested_)) continue;
        const auto routed=EditorInputRouter::route(event,bindings);
        if (routed.consumed && routed.operation == "document.save")
            notifications_.execute(*session_, EditorCommand::Save);
        else if(routed.consumed)session_->edit(routed.operation,routed.mode>=0?nlohmann::json{{"value",routed.mode}}:nlohmann::json::object());
    }
    actions_->draw(dpi_, [this](const auto& id) { observeWidget(id); });
    auto& guard=session_->documentGuard();
    if(guard.state()==DocumentActionState::AwaitingDecision || guard.state()==DocumentActionState::Failed){
        ImGui::OpenPopup(ui::tr("未保存的修改###unsaved-changes"));
        const auto* viewport=ImGui::GetMainViewport();
        const auto width=std::min(520.F*dpi_,viewport->WorkSize.x*.9F);
        ImGui::SetNextWindowPos(viewport->GetWorkCenter(),ImGuiCond_Always,{.5F,.5F});
        ImGui::SetNextWindowSize({width,0},ImGuiCond_Always);
    }
    if(ImGui::BeginPopupModal(ui::tr("未保存的修改###unsaved-changes"),nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("%s",ui::tr(guard.action() == DocumentAction::Close ? "关闭前保存修改吗？" :
            guard.action() == DocumentAction::Open ? "切换项目前保存修改吗？" : "重新加载前保存修改吗？"));
        if (guard.action()!=DocumentAction::Reload) {
            const auto report=session_->documents().dirtyReport();
            if (report.at("pluginCount")!=0) {
                ImGui::TextDisabled("场景 %zu    插件文档 %zu",report.at("sceneCount").get<std::size_t>(),
                                    report.at("pluginCount").get<std::size_t>());
                const auto height=std::min(120.F*dpi_,ImGui::GetTextLineHeightWithSpacing()*
                    (1.F+static_cast<float>(report.at("documents").size())));
                if (ImGui::BeginChild("dirty-documents",{0,height})) {
                    for (const auto& row : report.at("documents")) {
                        auto line=row.at("file").get<std::string>();
                        for (const auto& package : row.at("dirtyPlugins"))
                            line+="   "+package.get<std::string>();
                        ImGui::TextWrapped("%s",line.c_str());
                    }
                }
                ImGui::EndChild();
            }
        }
        if(!guard.diagnostic().empty()){
            const auto size=ImGui::GetMainViewport()->WorkSize;
            const auto height=std::min(130.F*dpi_,size.y*.25F);
            if(ImGui::BeginChild("document-diagnostic",{0,height},ImGuiChildFlags_Borders)){
                ImGui::TextWrapped("%s",guard.diagnostic().c_str());
            }
            ImGui::EndChild();
        }
        for(const auto* decision:{"save","discard","cancel"}) {
            const char* label = std::string_view(decision) == "save" ? "保存" :
                std::string_view(decision) == "discard" ? "放弃修改" : "取消";
            if (ui::button(ui::tr(label))) {
                const auto result = session_->edit("document.decision", {{"value",decision}});
                const bool failed = guard.state() == DocumentActionState::Failed;
                if (std::string_view(decision) == "save")
                    notifications_.saved(result && !failed, failed ? guard.diagnostic() : session_->lastError());
                if (!failed) ImGui::CloseCurrentPopup();
            }
            observeWidget(std::string("document.")+decision);ImGui::SameLine();
        }
        ImGui::NewLine();ImGui::EndPopup();
    }
    EditorChrome::status(*session_,dpi_,[this](const auto& id){observeWidget(id);},[this](const auto& id){
        consoleTaskReveal_=id;
        actions_->focusPanel("console");
    }, &notifications_);
    const auto title = EditorChrome::windowTitle(*context_, session_->activePluginDirty());
    if (title != windowTitle_) {
        windowTitle_ = title;
        glfwSetWindowTitle(frontend_->nativeHandle(), windowTitle_.c_str());
    }
    notifications_.pollCapture();
    ImVec2 noticeCorner{imageRect_[0] + imageRect_[2], imageRect_[1] + imageRect_[3]};
#ifdef IMGUI_HAS_DOCK
    if (const auto* scene = ImGui::FindWindowByName(ui::tr("场景###viewport")); scene && scene->Active)
        noticeCorner = scene->Rect().Max;
#endif
    notifications_.toasts.draw(dpi_, [this](const auto& id){observeWidget(id);}, noticeCorner);
    if(!ImGui::IsAnyItemActive()&&!viewportGizmoDragActive_)context_->closeEditMerge();
#ifdef IMGUI_HAS_DOCK
    for(const auto& panel:workspace_.panels())if(const auto* window=ImGui::FindWindowByName(panel.title.c_str())) {
        widgets_["panelrect."+panel.id]={window->Pos.x,window->Pos.y,window->Size.x,window->Size.y};
        if(window->DockNode && window->DockNode->TabBar) {
            const auto* bar=window->DockNode->TabBar;
            for(const auto& tab:bar->Tabs)if(tab.Window==window)
                {
                widgets_["tab."+panel.id]={bar->BarRect.Min.x+tab.Offset-bar->ScrollingAnim,bar->BarRect.Min.y,tab.Width,bar->BarRect.GetHeight()};
                widgets_["tool."+panel.id]=widgets_["tab."+panel.id];
                }
        }
    }
#endif
    if(!uiActions_.empty()&&uiHistory_.size()<8192)uiHistory_.push_back({{"frame",uiFrame_},{"playing",session_->playing()},
        {"paused",session_->runtime()&&session_->runtime()->state()==RuntimeLifecycle::State::Paused},
        {"selected",context_->selectedNode()?context_->selectedNode()->id:""},{"dirty",context_->dirty()},
        {"nodeCount",context_->scene().nodes.size()},{"translation",context_->gizmoTranslation()},
        {"rotation",context_->gizmoRotation()},{"scale",context_->gizmoScale()},
        {"gizmoMode",static_cast<unsigned>(context_->gizmoMode())},{"camera",cameraPosition_},{"target",cameraTarget_},
        {"navigationButton",navigationButton_},{"gizmoCapture",viewportGizmoDragActive_},{"undoCount",context_->undoCount()},
        {"cursorCaptured",navigationCursorCaptured_},{"flySpeed",session_->settings().get("editor.camera.flySpeed")},
        {"mouse",{io.MousePos.x,io.MousePos.y}},{"mouseDown",io.MouseDown[0]},
        {"activeId",ImGui::GetCurrentContext()->ActiveId},
        {"movingWindow",ImGui::GetCurrentContext()->MovingWindow?ImGui::GetCurrentContext()->MovingWindow->Name:""}});
    if(uiFrame_%12==0)if(const auto path=environmentPath("AZURERENDER_UI_OBSERVATION")) {
        auto snapshot=workspaceSnapshot(false);snapshot["phase"]="Editor";snapshot["frame"]=uiFrame_;
        std::ofstream output(*path);output<<snapshot.dump();
    }
}
void ImGuiEditorLayer::completePreviewTextures(std::uint64_t completed){
    for(auto it=previewTextures_.begin();it!=previewTextures_.end();){
        if(it->second.lastUse<=completed){if(initialized_)ImGui_ImplVulkan_RemoveTexture(it->second.texture);it=previewTextures_.erase(it);}else ++it;
    }
}
VkDescriptorSet ImGuiEditorLayer::previewTexture(std::uint64_t handle){
    if(!session_->developerServices().image)return VK_NULL_HANDLE;
    const auto image=session_->developerServices().image(handle);if(!image.image)return VK_NULL_HANDLE;
    auto& texture=previewTextures_[handle];
    if(!texture.texture)texture.texture=ImGui_ImplVulkan_AddTexture(image.sampler,image.image,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    texture.lastUse=previewSubmission_;return texture.texture;
}

void ImGuiEditorLayer::render(const VkCommandBuffer commandBuffer) {
    if (!initialized_) {
        return;
    }
    ImGui::Render();
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), commandBuffer);
}

void ImGuiEditorLayer::setViewportImages(
    const VkSampler sampler,
    const std::vector<VkImageView>& imageViews,
    const std::uint32_t width,
    const std::uint32_t height) {
    if (!initialized_) {
        return;
    }
    clearViewportImages();
    viewportTextures_.reserve(imageViews.size());
    for (const VkImageView imageView : imageViews) {
        viewportTextures_.push_back(ImGui_ImplVulkan_AddTexture(
            sampler,
            imageView,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));
    }
    viewportWidth_ = std::max(width, 1U);
    viewportHeight_ = std::max(height, 1U);
    viewportImageIndex_ = 0;
}

void ImGuiEditorLayer::clearViewportImages() {
    if (!initialized_) {
        viewportTextures_.clear();
        return;
    }
    for (const VkDescriptorSet texture : viewportTextures_) {
        ImGui_ImplVulkan_RemoveTexture(texture);
    }
    viewportTextures_.clear();
    viewportImageIndex_ = 0;
}

void ImGuiEditorLayer::setViewportImageIndex(
    const std::uint32_t imageIndex) {
    if (imageIndex < viewportTextures_.size()) {
        viewportImageIndex_ = imageIndex;
    }
}

EditorViewportInput ImGuiEditorLayer::consumeViewportInput() noexcept {
    EditorViewportInput input = viewportInput_;
    viewportInput_ = {};
    return input;
}

bool ImGuiEditorLayer::consumeViewportResizeRequest(
    std::uint32_t& width,
    std::uint32_t& height) noexcept {
    if (!viewportResizePending_) {
        return false;
    }
    width = resizeCandidateWidth_;
    height = resizeCandidateHeight_;
    viewportResizePending_ = false;
    resizeStableFrames_ = 0;
    return true;
}

void ImGuiEditorLayer::setNavigationCapture(bool captured){
    if(captured==navigationCursorCaptured_||!frontend_)return;
    auto* window = frontend_->nativeHandle();
    if(captured){glfwGetCursorPos(window,&savedNavigationCursor_[0],&savedNavigationCursor_[1]);navigationRawMouse_=session_->settings().get("editor.camera.rawMouse").get<bool>()&&glfwRawMouseMotionSupported()==GLFW_TRUE;
        glfwSetInputMode(window,GLFW_CURSOR,GLFW_CURSOR_DISABLED);if(navigationRawMouse_)glfwSetInputMode(window,GLFW_RAW_MOUSE_MOTION,GLFW_TRUE);
    }else{if(navigationRawMouse_)glfwSetInputMode(window,GLFW_RAW_MOUSE_MOTION,GLFW_FALSE);glfwSetInputMode(window,GLFW_CURSOR,GLFW_CURSOR_NORMAL);
        if(glfwGetWindowAttrib(window,GLFW_FOCUSED))glfwSetCursorPos(window,savedNavigationCursor_[0],savedNavigationCursor_[1]);
    }
    navigationCursorCaptured_=captured;
}

}  // namespace azurerender
#else

ImGuiEditorLayer::ImGuiEditorLayer(std::shared_ptr<EditorSession> session)
    : session_(std::move(session)),
      workspace_(session_ ? session_->workspace() : throw std::invalid_argument("ImGui editor requires an editor session")) {
    if (session_ != nullptr) {
        context_ = &session_->context();
    }
}

ImGuiEditorLayer::~ImGuiEditorLayer() = default;

void ImGuiEditorLayer::initialize(
    const HostFrontend&, VkInstance, VkPhysicalDevice, VkDevice, std::uint32_t,
    VkQueue, VkRenderPass, std::uint32_t, VkFormat) {}

void ImGuiEditorLayer::shutdownVulkan() {}
void ImGuiEditorLayer::newFrame(float) {}
void ImGuiEditorLayer::drawPanels() {}
void ImGuiEditorLayer::completePreviewTextures(std::uint64_t) {}
void ImGuiEditorLayer::render(VkCommandBuffer) {}
void ImGuiEditorLayer::setViewportImages(
    VkSampler, const std::vector<VkImageView>&, std::uint32_t, std::uint32_t) {}
void ImGuiEditorLayer::clearViewportImages() {}
void ImGuiEditorLayer::setViewportImageIndex(std::uint32_t) {}
EditorViewportInput ImGuiEditorLayer::consumeViewportInput() noexcept {
    return {};
}
bool ImGuiEditorLayer::consumeViewportResizeRequest(
    std::uint32_t&, std::uint32_t&) noexcept {
    return false;
}

}  // namespace azurerender
#endif
