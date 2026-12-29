#include "runtime/GameUi.hpp"
#include "runtime/UiBitmap.hpp"
#include "runtime/UiCaption.hpp"
#include "runtime/UiStyleFactors.hpp"
#include "runtime/VideoPlayback.hpp"
#include <RmlUi/Core/ElementInstancer.h>
#include "assets/Scene2D.hpp"
#include "assets/Layered2DProjection.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include <RmlUi/Core.h>
#include <RmlUi/Core/ElementText.h>
#include <RmlUi/Core/Elements/ElementFormControl.h>
#include <cmath>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <utility>
namespace azurerender {
namespace {
struct System: Rml::SystemInterface {
    double time=0;
    double GetElapsedTime() override{return time;}
    bool LogMessage(Rml::Log::Type type,const Rml::String& message) override{
        if(type<=Rml::Log::LT_WARNING)RuntimeDiagnostics::instance().warning("game-ui",message);return true;
    }
};
System systemInterface;
// RmlUi's file contract receives UTF-8 paths from project documents.
struct Files: Rml::FileInterface {
    std::filesystem::path documentDirectory;
    Rml::FileHandle Open(const Rml::String& path) override {
        auto file = std::filesystem::u8path(path);
        if (file.is_relative() && !documentDirectory.empty()) {
            const auto relative = documentDirectory / file;
            if (std::filesystem::is_regular_file(relative)) file = relative;
        }
#ifdef _WIN32
        return reinterpret_cast<Rml::FileHandle>(_wfopen(file.c_str(),L"rb"));
#else
        return reinterpret_cast<Rml::FileHandle>(std::fopen(file.c_str(),"rb"));
#endif
    }
    void Close(Rml::FileHandle file) override {std::fclose(reinterpret_cast<FILE*>(file));}
    size_t Read(void* buffer,size_t size,Rml::FileHandle file) override {return std::fread(buffer,1,size,reinterpret_cast<FILE*>(file));}
    bool Seek(Rml::FileHandle file,long offset,int origin) override {return std::fseek(reinterpret_cast<FILE*>(file),offset,origin)==0;}
    size_t Tell(Rml::FileHandle file) override {return std::ftell(reinterpret_cast<FILE*>(file));}
} fileInterface;
struct DocumentDirectoryScope {
    explicit DocumentDirectoryScope(const std::filesystem::path& directory)
        : previous(std::exchange(fileInterface.documentDirectory, directory)) {}
    ~DocumentDirectoryScope() { fileInterface.documentDirectory = std::move(previous); }
    std::filesystem::path previous;
};
Rml::ElementInstancerGeneric<UiBitmap> bitmapInstancer;
unsigned users=0,contextCounter=0;
void indexRow(Rml::Element& element, const std::string& suffix) {
    if (!element.GetId().empty()) element.SetId(element.GetId() + suffix);
    for (int i = 0; i < element.GetNumChildren(); ++i) indexRow(*element.GetChild(i), suffix);
}
}
struct GameUi::Impl: Rml::EventListener {
    std::shared_ptr<const Layered2DScene> layers;
    bool previewing=false;
    Layered2DState layeredState;
    Rml::Context* context=nullptr;
    Rml::ElementDocument* document=nullptr;
    std::function<void(std::string)> action;
    struct Repeater {
        Rml::ElementPtr source;
        unsigned selected = 0;
    };
    std::unordered_map<std::string, Repeater> lists;
    bool previewEnabled = false, requested = false;
    std::string preview;
    struct CaptionView {
        UiCaption line;
        unsigned count = ~0u;
        int tick = -1;
    };
    std::unordered_map<std::string, CaptionView> captions;
    UiStyleFactors style;
    std::unique_ptr<VideoPlayback> video;
    std::string videoTarget;
    bool reportedError = false;
    void updateVideo(double delta) {
        if (!video) return;
        auto* target = dynamic_cast<UiBitmap*>(document->GetElementById(videoTarget));
        if (!target) { video.reset(); videoTarget.clear(); return; }
        if (auto frame = video->update(delta))
            target->setPixels(frame->width,frame->height,std::move(frame->pixels));
        if (!reportedError && video->state()=="failed") {
            RuntimeDiagnostics::instance().warning("video",video->error());
            reportedError=true;
        }
    }
    void rememberRow(Rml::Element* element) {
        for (auto* p = element; p; p = p->GetParentNode()) {
            const auto row = p->GetAttribute<int>("data-azure-index", 0);
            if (row > 0 && p->GetParentNode()) {
                auto list = lists.find(p->GetParentNode()->GetId());
                if (list != lists.end()) list->second.selected = static_cast<unsigned>(row);
            }
        }
    }
    std::optional<Rml::ObserverPtr<Rml::Element>> releaseOwner;
    Rml::String releaseAction;

    struct RegionView {
        std::string id, label;
        Rml::Element* element;
        std::array<float, 4> bounds{};
        bool visible = true;
    };
    std::vector<RegionView> views;

    void updateRegions() {
        const auto& regions = layeredState.regions;
        if (!layers || (regions.empty() && views.empty())) return;
        // Keep the same DOM elements across consecutive samples. RmlUi can
        // then cancel a press if the pointer leaves a moving target.
        const bool same = regions.size() == views.size() &&
            std::equal(regions.begin(), regions.end(), views.begin(), [](const auto& row, const auto& view) {
                return row.id == view.id && row.label == view.label;
            });
        if (!same) {
            for (auto& view : views) document->RemoveChild(view.element);
            views.clear();
            auto* first = document->GetFirstChild();
            for (const auto& row : regions) {
                auto box = document->CreateElement("div");
                box->SetId("azure-region-" + row.id);
                box->SetClass("azure-region", true);
                box->SetProperty("position", "absolute");
                box->SetProperty("box-sizing", "border-box");
                box->SetAttribute("data-action", "ui-region:" + row.id);
                if (!row.label.empty()) {
                    auto caption = document->CreateElement("span");
                    caption->SetClass("azure-region-label", true);
                    caption->SetProperty("pointer-events", "none");
                    caption->SetInnerRML(Rml::StringUtilities::EncodeRml(row.label));
                    box->AppendChild(std::move(caption));
                }
                // Normal dialogue and modal controls remain above the scene.
                auto* element = first ? document->InsertBefore(std::move(box), first)
                                      : document->AppendChild(std::move(box));
                views.push_back({row.id, row.label, element});
            }
        }
        const auto size = context->GetDimensions();
        for (std::size_t i = 0; i < regions.size(); ++i) {
            auto& view = views[i];
            const auto p = Layered2DProjection::make(*layers, layeredState,
                {static_cast<float>(size.x), static_cast<float>(size.y)}, regions[i].layer);
            if (view.visible != p.visible) {
                if (p.visible) view.element->RemoveProperty("display");
                else view.element->SetProperty("display", "none");
                view.visible = p.visible;
            }
            const auto rect = p.project(regions[i].rect);
            static constexpr const char* properties[] = {"left", "top", "width", "height"};
            for (unsigned j = 0; j < 4; ++j)
                if (!same || view.bounds[j] != rect[j])
                    view.element->SetProperty(properties[j], std::to_string(rect[j]) + "px");
            view.bounds = rect;
        }
    }

    static bool acceptsRelease(const Rml::Element& target) {
        return target.IsVisible(true) && !target.HasAttribute("disabled") && !target.IsPseudoClassSet("disabled");
    }

    Rml::Element* pointerOwner(int x, int y) const {
        if (!context) return nullptr;
        const Rml::Vector2f position{static_cast<float>(x),static_cast<float>(y)};
        for (auto* hit=context->GetElementAtPoint(position); hit; hit=hit->GetParentNode()) {
            const auto& tag=hit->GetTagName();
            if (tag=="button" || tag=="input" || tag=="textarea" || tag=="select" ||
                hit->HasAttribute("data-action") || hit->HasAttribute("data-action-on-release"))
                return hit;
        }
        return nullptr;
    }

    void beginPointer() {
        releaseOwner.reset();
        releaseAction.clear();
        for (auto* element = context->GetHoverElement(); element; element = element->GetParentNode()) {
            if (!element->HasAttribute("data-action-on-release")) continue;
            if (acceptsRelease(*element)) {
                releaseOwner.emplace(element->GetObserverPtr());
                releaseAction = element->GetAttribute<Rml::String>("data-action-on-release", "");
            }
            break;
        }
    }

    void finishPointer() {
        // Dragging can end outside the control or over a different anonymous child.
        // A matching native click has already consumed the pending action.
        if (!releaseOwner) return;
        auto target = std::move(*releaseOwner);
        releaseOwner.reset();
        auto command = std::move(releaseAction);
        if (target && action && !command.empty() && target->GetOwnerDocument() == document &&
            acceptsRelease(*target.get()) && target->GetAttribute<Rml::String>("data-action-on-release", "") == command)
            { rememberRow(target.get()); action(std::move(command)); }
    }
    bool down=false,registered=false;
    ViewportPointer viewport;
    bool uiDrag = false;
    Impl(const std::filesystem::path& path,const std::filesystem::path& font,Rml::RenderInterface& renderer,
         std::shared_ptr<const Layered2DScene> preview) : layers(std::move(preview)),previewing(bool(layers)) {
        if (!std::filesystem::is_regular_file(path)) throw std::runtime_error("Game UI document missing");
        std::optional<Scene2D> scene;
        auto uiPath = path;
        if (path.extension() == ".azure2d") {
            if (!previewing) {
                scene = Scene2D::load(path);
                layers = scene->layers();
            }
            // A native scene without a UI must leave navigation and input with the game.
            if (layers && layers->ui.empty()) return;
            if (layers) uiPath = path.parent_path() / std::filesystem::u8path(layers->ui);
        }
        if (!std::filesystem::is_regular_file(font)) throw std::runtime_error("Game UI font missing");
        if(users==0){Rml::SetSystemInterface(&systemInterface);Rml::SetRenderInterface(&renderer);Rml::SetFileInterface(&fileInterface);if(!Rml::Initialise())throw std::runtime_error("RmlUi initialization failed");
            Rml::Factory::RegisterElementInstancer("azure-bitmap", &bitmapInstancer);
        }
        ++users;registered=true;
        try{
            if(!Rml::LoadFontFace(font.generic_u8string()))throw std::runtime_error("Game UI font failed to load");
            // RML overlays share the same project font alias on every scene type.
            if (!Rml::LoadFontFace(font.generic_u8string(),"AzureGame",Rml::Style::FontStyle::Normal))
                throw std::runtime_error("Game UI font alias failed to load");
            const auto cjk=font.parent_path()/"NotoSansCJKsc-Regular.otf";
            if(std::filesystem::is_regular_file(cjk)&&!Rml::LoadFontFace(cjk.generic_u8string(),true))throw std::runtime_error("Chinese fallback font failed to load");
            context=Rml::CreateContext("azure-ui-"+std::to_string(++contextCounter),{640,360},&renderer);
            if(!context)throw std::runtime_error("Game UI context failed to initialize");
            const DocumentDirectoryScope documentDirectory(uiPath.parent_path());
            document = scene && uiPath == path
                ? context->LoadDocumentFromMemory(scene->toRml(), Rml::StringUtilities::Replace(path.generic_u8string(), ':', '|'))
                : context->LoadDocument(uiPath.generic_u8string());
            if (!document) throw std::runtime_error("Game UI document failed to load: " + uiPath.generic_u8string());
            document->AddEventListener("click",this);
            document->AddEventListener("blur",this,true);
            document->Show();
        }catch(...){clear();throw;}
    }
    void clear() {
        video.reset();
        style.clear();
        lists.clear();
        releaseOwner.reset();
        if (context) {
            Rml::RemoveContext(context->GetName());
            context = nullptr;
            document = nullptr;
        }
        if (registered) {
            registered = false;
            if (--users == 0) Rml::Shutdown();
        }
    }
    ~Impl(){clear();}
    void ProcessEvent(Rml::Event& event) override {
        const auto* attribute=event.GetType()=="blur"?"data-action-on-blur":"data-action";
        for(auto* target=event.GetTargetElement();target;target=target->GetParentNode()){
            const auto command = target->GetAttribute<Rml::String>(attribute, "");
            if (command.empty()) continue;
            if (releaseOwner && target == releaseOwner->get() && command == releaseAction) releaseOwner.reset();
            rememberRow(event.GetTargetElement());
            if (action) action(command);
            break;
        }
    }
    Rml::Element* element(const std::string& id) const {
        auto* value = document ? document->GetElementById(id) : nullptr;
        if (!value) throw std::invalid_argument("Unknown game UI element: " + id);
        return value;
    }
};
GameUi::GameUi(const std::filesystem::path& document,const std::filesystem::path& font,Rml::RenderInterface& renderer,
               std::shared_ptr<const Layered2DScene> preview)
    : impl_(std::make_unique<Impl>(document,font,renderer,std::move(preview))) {}
bool GameUi::isPreview() const {return impl_->previewing;}
GameUi::~GameUi()=default;
std::shared_ptr<const Layered2DScene> GameUi::layers() const { return impl_->layers; }
Layered2DState& GameUi::layeredState() { return impl_->layeredState; }
std::pair<std::string, unsigned> GameUi::caption(const std::string& id, const std::string& source,
                                                   const TextFields& fields) {
    UiCaption line(source,fields);
    auto result=std::make_pair(line.text(),line.size());
    if (!id.empty()) {
        auto* element = impl_->element(id);
        if (!impl_->captions.count(id) && impl_->captions.size()>=128)
            throw std::invalid_argument("Too many active UI captions");
        impl_->captions.insert_or_assign(id,Impl::CaptionView{std::move(line)});
        element->SetInnerRML("");
    }
    return result;
}
unsigned GameUi::reveal(const std::string& id, double seconds, double speed) {
    auto& view=impl_->captions.at(id);
    const unsigned count=view.line.visible(seconds,speed);
    const int tick=view.line.animated()?static_cast<int>(seconds*24):0;
    if (count!=view.count || tick!=view.tick) {
        impl_->element(id)->SetInnerRML(view.line.markup(count,seconds));
        view.count=count;
        view.tick=tick;
    }
    return count;
}
void GameUi::setBox(const std::string& id, const std::array<double,4>& r) {
    if (!(r[0]>=0 && r[1]>=0 && r[2]>0 && r[3]>0 && r[0]+r[2]<=1.000001 && r[1]+r[3]<=1.000001))
        throw std::invalid_argument("Expected a normalized UI rectangle");
    auto* element=impl_->element(id);
    element->SetProperty("position","absolute");
    element->SetProperty("box-sizing","border-box");
    element->SetProperty("bottom","auto");
    element->SetProperty("right","auto");
    element->SetProperty("max-height","none");
    element->SetProperty("max-width","none");
    element->SetProperty("min-width","0px");
    element->SetProperty("min-height","0px");
    static constexpr const char* names[]={"left","top","width","height"};
    for (unsigned i=0;i<4;++i) element->SetProperty(names[i],std::to_string(r[i]*100)+"%");
}
void GameUi::setStyleFactor(const std::string& id, const std::string& property, double factor) {
    impl_->style.set(*impl_->element(id),property,factor);
}
bool GameUi::playVideo(const std::string& id,const std::filesystem::path& path) {
    auto* element=dynamic_cast<UiBitmap*>(impl_->element(id));
    if (!element || (impl_->video && impl_->videoTarget!=id)) return false;
    if (path.empty()) {
        impl_->video.reset();
        impl_->videoTarget.clear();
    } else {
        try { impl_->video=std::make_unique<VideoPlayback>(path); }
        catch (const std::exception& e) {
            RuntimeDiagnostics::instance().warning("video",e.what());
            return false;
        }
        impl_->videoTarget=id;
        impl_->reportedError=false;
    }
    element->replace({});
    return true;
}
void GameUi::pauseVideo(const std::string& id,bool paused) {
    if (impl_->video && impl_->videoTarget==id) impl_->video->pause(paused);
}
std::string GameUi::videoState(const std::string& id) const {
    return impl_->video && impl_->videoTarget==id ? impl_->video->state() : "stopped";
}
void GameUi::repeatRows(const std::string& id, unsigned count) {
    if (count > 512) throw std::invalid_argument("UI list exceeds 512 rows");
    auto* parent = impl_->element(id);
    auto& list = impl_->lists[id];
    if (!list.source) {
        if (parent->GetNumChildren() != 1) throw std::invalid_argument("Expected one UI row template: " + id);
        list.source = parent->RemoveChild(parent->GetChild(0));
    }
    std::vector<Rml::ElementPtr> rows;
    rows.reserve(count);
    for (unsigned i = 1; i <= count; ++i) {
        auto row = list.source->Clone();
        if (!row) throw std::runtime_error("Failed to clone UI row template");
        indexRow(*row, "-" + std::to_string(i));
        row->SetAttribute("data-azure-index", static_cast<int>(i));
        rows.push_back(std::move(row));
    }
    list.selected = 0;
    while (parent->GetNumChildren()) parent->RemoveChild(parent->GetChild(parent->GetNumChildren() - 1));
    for (auto& row : rows) parent->AppendChild(std::move(row));
    parent->ScrollTo({0,0});
}
unsigned GameUi::selectedRow(const std::string& id) const {
    const auto found = impl_->lists.find(id);
    return found == impl_->lists.end() ? 0u : found->second.selected;
}
void GameUi::enablePreview() { impl_->previewEnabled = true; }
bool GameUi::requestPreview() {
    if (!impl_->previewEnabled || impl_->requested) return false;
    impl_->preview.clear();
    impl_->requested = true;
    return true;
}
bool GameUi::needsPreview() const { return impl_->requested; }
void GameUi::completePreview(unsigned width, unsigned height, const std::uint8_t* rgba) {
    if (!impl_->requested) return;
    impl_->preview = ui_snapshot::encode(width, height, rgba);
    impl_->requested = false;
}
const std::string& GameUi::preview() const { return impl_->preview; }
bool GameUi::setBitmap(const std::string& id, const std::string& encoded) {
    auto* bitmap = dynamic_cast<UiBitmap*>(impl_->element(id));
    if (!bitmap) throw std::invalid_argument("Expected an azure-bitmap element: " + id);
    return bitmap->replace(encoded);
}
void GameUi::setImage(const std::string& id,const std::filesystem::path& image){
    auto* element=impl_->element(id);
    if(element->GetTagName()!="img")throw std::invalid_argument("Expected a game UI image: "+id);
    if(image.empty()){element->RemoveAttribute("src");return;}
    if(!std::filesystem::is_regular_file(image))throw std::invalid_argument("Game UI image is unavailable");
    auto source=image.generic_u8string();
#ifdef _WIN32
    // RmlUi normalizes URLs. Keep the Win32 namespace prefix at the native
    // decoder boundary, where it cannot be collapsed into a relative URL.
    if(source.rfind("//?/UNC/",0)==0)source="//"+source.substr(8);
    else if(source.rfind("//?/",0)==0)source=source.substr(4);
#endif
    if(element->GetAttribute<Rml::String>("src","")!=source)element->SetAttribute("src",source);
}
void GameUi::resize(int width,int height,float density){
    if(width<=0||height<=0||!std::isfinite(density)||density<=0)throw std::invalid_argument("Invalid game UI dimensions");
    if (!impl_->context) return;
    if (impl_->context->GetDimensions()!=Rml::Vector2i(width,height) ||
        impl_->context->GetDensityIndependentPixelRatio()!=density) impl_->style.invalidate();
    if (impl_->context->GetDimensions()!=Rml::Vector2i(width,height))
        impl_->viewport.valid = impl_->viewport.down = false;
    impl_->context->SetDimensions({width,height});
    impl_->context->SetDensityIndependentPixelRatio(density);
}
void GameUi::initializeText(const std::unordered_map<std::string, std::string>& values) {
    if (!impl_->document || values.empty()) return;
    Rml::ElementList labels;
    impl_->document->QuerySelectorAll(labels, "[data-initial-text]");
    for (auto* label : labels) {
        const auto key = label->GetAttribute<Rml::String>("data-initial-text", "");
        const auto value = values.find(key);
        if (key.empty() || value == values.end()) continue;
        // Replacing a container would remove its controls and invalidate any
        // nested label pointers still in the query result.
        bool textOnly = true;
        for (int i = 0; i < label->GetNumChildren(); ++i)
            if (!dynamic_cast<Rml::ElementText*>(label->GetChild(i))) { textOnly = false; break; }
        if (textOnly) label->SetInnerRML(Rml::StringUtilities::EncodeRml(value->second));
    }
}
void GameUi::setText(const std::string& id,const std::string& text){auto* element=impl_->element(id);const auto encoded=Rml::StringUtilities::EncodeRml(text);if(element->GetInnerRML()!=encoded)element->SetInnerRML(encoded);}
std::string GameUi::text(const std::string& id)const{return impl_->element(id)->GetInnerRML();}
std::string GameUi::formValue(const std::string& id) const {
    auto* control = dynamic_cast<Rml::ElementFormControl*>(impl_->element(id));
    if (!control) throw std::invalid_argument("Expected a game UI form control: " + id);
    return control->GetValue();
}
void GameUi::setFormValue(const std::string& id, const std::string& value) {
    auto* control = dynamic_cast<Rml::ElementFormControl*>(impl_->element(id));
    if (!control) throw std::invalid_argument("Expected a game UI form control: " + id);
    if (control->GetValue() != value) control->SetValue(value);
}
void GameUi::setVisible(const std::string& id, bool visible) {
    auto* element = impl_->element(id);
    if (element->IsVisible()!=visible) impl_->style.invalidate();
    if (visible) element->RemoveProperty("display");
    else element->SetProperty("display", "none");
}
void GameUi::setClass(const std::string& id, const std::string& name, bool enabled) {
    auto* element=impl_->element(id);
    if (element->IsClassSet(name)!=enabled) impl_->style.invalidate();
    element->SetClass(name,enabled);
}
void GameUi::resetScroll(const std::string& id) {
    impl_->element(id)->ScrollTo({0, 0});
}
bool GameUi::scrollIntoView(const std::string& id) {
    if (!impl_->context || impl_->down) return false;
    impl_->context->Update();
    auto* target=impl_->element(id);
    if (!target->IsVisible(true)) return false;
    target->ScrollIntoView(Rml::ScrollIntoViewOptions{Rml::ScrollAlignment::Adaptive,
                                                     Rml::ScrollAlignment::Adaptive});
    impl_->context->Update();
    return true;
}
void GameUi::focus(const std::string& id) {
    auto* element = impl_->element(id);
    // Apply visibility changes before testing the target and its ancestors.
    impl_->context->Update();
    if (element->IsVisible(true)) element->Focus(true);
}
std::array<float,4> GameUi::bounds(const std::string& id)const{auto* element=impl_->element(id);const auto offset=element->GetAbsoluteOffset(Rml::BoxArea::Border);const auto size=element->GetBox().GetSize(Rml::BoxArea::Border);return {offset.x,offset.y,size.x,size.y};}
void GameUi::setActionHandler(std::function<void(std::string)> handler){impl_->action=std::move(handler);}
bool GameUi::wantsPointer(int x,int y)const{
    return impl_->pointerOwner(x,y)!=nullptr;
}
bool GameUi::clickTarget(const std::string& id, int x, int y) {
    auto* target=impl_->element(id);
    if (impl_->down || !Impl::acceptsRelease(*target) || impl_->pointerOwner(x,y)!=target) return false;
    pointer(x,y,true);
    pointer(x,y,false);
    return true;
}
GameUi::ViewportPointer GameUi::viewportPointer() const { return impl_->viewport; }
bool GameUi::pointer(int x, int y, bool down) {
    if (!impl_->context) return false;
    impl_->context->ProcessMouseMove(x, y, 0);
    if (down != impl_->down) {
        impl_->down = down;
        if (down) {
            impl_->uiDrag = wantsPointer(x,y);
            impl_->beginPointer();
            impl_->context->ProcessMouseButtonDown(0, 0);
        } else {
            impl_->context->ProcessMouseButtonUp(0, 0);
            impl_->finishPointer();
            impl_->uiDrag = false;
        }
    }
    const auto size = impl_->context->GetDimensions();
    const bool owned = wantsPointer(x, y);
    auto& sample = impl_->viewport;
    sample.valid = !owned && !impl_->uiDrag && x >= 0 && x < size.x && y >= 0 && y < size.y;
    sample.down = sample.valid && down;
    if (sample.valid) {
        sample.x = static_cast<double>(x) / size.x;
        sample.y = static_cast<double>(y) / size.y;
        sample.aspect = static_cast<double>(size.x) / size.y;
    }
    return owned;
}
bool GameUi::wheel(int x, int y, float horizontal, float vertical) {
    if (!impl_->context) return false;
    if (!std::isfinite(horizontal) || !std::isfinite(vertical) || (horizontal == 0 && vertical == 0))
        return false;

    impl_->context->ProcessMouseMove(x, y, 0);
    // Window input uses up for a positive vertical delta; RmlUi uses down.
    const bool consumed = !impl_->context->ProcessMouseWheel({horizontal, -vertical}, 0);
    const auto size = impl_->context->GetDimensions();
    if (!consumed && !impl_->uiDrag && x >= 0 && x < size.x && y >= 0 && y < size.y && !wantsPointer(x,y))
        impl_->viewport.wheel += vertical;
    return consumed;
}
void GameUi::update(double delta){
    if(!std::isfinite(delta)||delta<0)throw std::invalid_argument("Invalid game UI delta");
    if (!impl_->context) return;
    systemInterface.time+=delta;
    impl_->updateVideo(delta);
    impl_->updateRegions();
    impl_->style.refresh(*impl_->document);
    impl_->context->Update();
}
void GameUi::render(){if (impl_->context) impl_->context->Render();}
bool GameUi::wantsKeyboard() const {
    auto* element = impl_->context ? impl_->context->GetFocusElement() : nullptr;
    return element&&(element->GetTagName()=="input"||element->GetTagName()=="textarea"||element->GetTagName()=="select");
}
bool GameUi::wantsNavigationKey(int key) const {
    if (!impl_->context) return false;
    Rml::PropertyId direction;
    switch (key) {
    case 256:
        return !impl_->document->GetAttribute<Rml::String>("data-action-on-escape", "").empty();
    case 32:
    case 257:
    case 258:
    case 335:
        return true;
    case 262: direction = Rml::PropertyId::NavRight; break;
    case 263: direction = Rml::PropertyId::NavLeft; break;
    case 264: direction = Rml::PropertyId::NavDown; break;
    case 265: direction = Rml::PropertyId::NavUp; break;
    default:
        return false;
    }

    auto* focus = impl_->context->GetFocusElement();
    if (!focus || !focus->IsVisible(true)) return false;
    if (wantsKeyboard()) return true;
    const auto* navigation = focus->GetLocalProperty(direction);
    return navigation && (navigation->unit != Rml::Unit::KEYWORD
        || navigation->Get<Rml::Style::Nav>() != Rml::Style::Nav::None);
}
bool GameUi::key(int key, bool down, bool repeated) {
    if (!impl_->context) return false;
    using namespace Rml::Input;
    if (key == 256) {
        const auto command = impl_->document->GetAttribute<Rml::String>("data-action-on-escape", "");
        if (command.empty() || !impl_->action) return false;
        if (down && !repeated) impl_->action(command);
        return true;
    }
    KeyIdentifier code = KI_UNKNOWN;
    switch (key) {
    case 32: code = KI_SPACE; break;
    case 257: code = KI_RETURN; break;
    case 258: code = KI_TAB; break;
    case 259: code = KI_BACK; break;
    case 261: code = KI_DELETE; break;
    case 262: code = KI_RIGHT; break;
    case 263: code = KI_LEFT; break;
    case 264: code = KI_DOWN; break;
    case 265: code = KI_UP; break;
    case 268: code = KI_HOME; break;
    case 269: code = KI_END; break;
    case 335: code = KI_NUMPADENTER; break;
    }
    if (code == KI_RETURN || code == KI_NUMPADENTER) {
        if (auto* element = impl_->context->GetFocusElement()) {
            const auto command = element->GetAttribute<Rml::String>("data-action-on-blur", "");
            if (!command.empty()) {
                if (down && impl_->action) impl_->action(command);
                return true;
            }
        }
    }
    if (down) {
        const bool consumed = !impl_->context->ProcessKeyDown(code, 0);
        // GLFW does not produce a character event for Enter.
        if (code == KI_RETURN || code == KI_NUMPADENTER) character(U'\n');
        return consumed;
    }
    return !impl_->context->ProcessKeyUp(code, 0);
}
void GameUi::character(char32_t value){if (impl_->context) impl_->context->ProcessTextInput(static_cast<Rml::Character>(value));}
} // namespace azurerender
