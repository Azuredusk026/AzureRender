#include "NativePreview.hpp"
#include "MockBindings.hpp"
#include "GeometryRecorder.hpp"
#include "resources/ResourceLocator.hpp"
#include "runtime/Project.hpp"

#include <RmlUi/Core.h>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace azurerender::ui_editor {
namespace {
namespace fs = std::filesystem;

class Diagnostics final : public Rml::SystemInterface {
public:
    explicit Diagnostics(PreviewFrame& frame) : frame_(frame) {}
    double GetElapsedTime() override { return 0.; }
    bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
        if (type <= Rml::Log::LT_WARNING && frame_.warnings.size() < 8) frame_.warnings.push_back(message);
        return true;
    }
private:
    PreviewFrame& frame_;
};

// Serve the current drafts at their real paths. Templates, images and font
// references then resolve relative to the same source URLs as in GameUi.
class Files final : public Rml::FileInterface {
public:
    explicit Files(const PreviewRequest& request) : request_(request) {}
    Rml::FileHandle Open(const Rml::String& name) override {
        auto path = fs::u8path(name);
        if (path.is_relative()) path = request_.files.path.parent_path() / path;
        path = path.lexically_normal();
        for (const auto& [href, file] : request_.files.sheets)
            if (path == file) return handle(std::make_unique<std::istringstream>(request_.model.sources().sheets.at(href)));
        auto file = std::make_unique<std::ifstream>(path, std::ios::binary);
        if (!*file) return 0;
        return handle(std::move(file));
    }
    void Close(Rml::FileHandle file) override { delete stream(file); }
    size_t Read(void* bytes, size_t count, Rml::FileHandle file) override {
        auto& input = *stream(file);
        input.read(static_cast<char*>(bytes), static_cast<std::streamsize>(count));
        return static_cast<size_t>(input.gcount());
    }
    bool Seek(Rml::FileHandle file, long offset, int origin) override {
        auto& input = *stream(file);
        input.clear();
        return bool(input.seekg(offset, origin == SEEK_END ? std::ios::end :
                                       origin == SEEK_CUR ? std::ios::cur : std::ios::beg));
    }
    size_t Tell(Rml::FileHandle file) override { return static_cast<size_t>(stream(file)->tellg()); }
private:
    static Rml::FileHandle handle(std::unique_ptr<std::istream> file) {
        return reinterpret_cast<Rml::FileHandle>(file.release());
    }
    static std::istream* stream(Rml::FileHandle file) { return reinterpret_cast<std::istream*>(file); }
    const PreviewRequest& request_;
};

struct Runtime {
    Runtime(Diagnostics& diagnostics, Files& files, GeometryRecorder& renderer) {
        // GameUi manages RmlUi's process-wide interfaces. Never reset them
        // when Play or a different stage is currently using the library.
        if (Rml::GetSystemInterface()) throw std::runtime_error("Another game UI preview is active");
        Rml::SetSystemInterface(&diagnostics);
        Rml::SetFileInterface(&files);
        Rml::SetRenderInterface(&renderer);
        if (!Rml::Initialise()) throw std::runtime_error("RmlUi initialization failed");
    }
    ~Runtime() { Rml::Shutdown(); }
};

std::string marked(const UiDocumentModel& model) {
    const auto& source = model.sources().rml;
    std::string result;
    result.reserve(source.size() + model.elements().size() * 24);
    std::size_t previous = 0;
    for (Key key = model.root(); key < model.elements().size(); ++key) {
        if (!model.editable(key)) continue;
        const auto at = model.at(key).insertion;
        result.append(source, previous, at - previous);
        result += " azure-source-key=\"" + std::to_string(key) + "\"";
        previous = at;
    }
    result.append(source, previous);
    return result;
}

Rect bounds(Rml::Element& e, Rml::BoxArea area) {
    const auto p = e.GetAbsoluteOffset(area);
    const auto size = e.GetBox().GetSize(area);
    return {p.x, p.y, size.x, size.y};
}

Rect containingBlock(Rml::Element& element, Rect viewport) {
    // Moving an in-flow child converts it to absolute positioning. The
    // nearest positioning ancestor can differ from its old offset parent.
    auto* parent = element.GetParentNode();
    while (parent && parent->GetParentNode()) {
        const auto& c = parent->GetComputedValues();
        if (parent->GetPosition() != Rml::Style::Position::Static || c.has_local_transform() ||
            c.has_local_perspective() || c.has_filter() || c.has_backdrop_filter() || c.has_mask_image()) {
            auto r = bounds(*parent, Rml::BoxArea::Padding);
            r[0] -= parent->GetScrollLeft();
            r[1] -= parent->GetScrollTop();
            return r;
        }
        parent = parent->GetParentNode();
    }
    return viewport;
}

Measurement measure(Rml::Element& element, Rect viewport) {
    Measurement result;
    result.border = bounds(element, Rml::BoxArea::Border);
    result.containing = containingBlock(element, viewport);
    result.visible = element.IsVisible(true) && usable(result.border);
    const auto& box = element.GetBox();
    using Edge = Rml::BoxEdge;
    using Area = Rml::BoxArea;
    const auto edges = [&](Area area) {
        return Rect{box.GetEdge(area, Edge::Left), box.GetEdge(area, Edge::Top),
                    box.GetEdge(area, Edge::Right), box.GetEdge(area, Edge::Bottom)};
    };
    result.margins = edges(Area::Margin);
    result.padding = edges(Area::Padding);
    for (const char* property : {"position", "display", "top", "left", "right", "bottom", "width", "height",
            "padding-top", "padding-right", "padding-bottom", "padding-left", "margin-top", "margin-right",
            "margin-bottom", "margin-left", "background-color", "border-top-width", "border-top-color",
            "border-top-left-radius", "opacity", "color", "font-size", "font-family", "text-align",
            "overflow-x", "overflow-y", "white-space", "line-height", "text-overflow"}) {
        if (const auto* value = element.GetProperty(property)) result.computed[property] = value->ToString();
    }
    result.overflowX = element.GetScrollWidth() > element.GetClientWidth() + .5f;
    result.overflowY = element.GetScrollHeight() > element.GetClientHeight() + .5f;
    result.clipped = (result.overflowX && result.computed["overflow-x"] == "hidden") ||
                     (result.overflowY && result.computed["overflow-y"] == "hidden");
    if (element.GetNumChildren() == 1) {
        if (auto* text = dynamic_cast<Rml::ElementText*>(element.GetChild(0)))
            result.text = Rml::StringUtilities::DecodeRml(text->GetText());
    }
    const auto& r = result.border;
    result.outside = r[0] < -.5f || r[1] < -.5f ||
                     r[0] + r[2] > viewport[2] + .5f || r[1] + r[3] > viewport[3] + .5f;
    return result;
}

void collect(PreviewFrame& result, Rml::Element& element, Rect viewport, const UiDocumentModel& model) {
    const int key = element.GetAttribute<int>("azure-source-key", -1);
    if (key >= 0 && model.editable(Key(key))) {
        result.order.push_back(Key(key));
        result.boxes.emplace(Key(key), measure(element, viewport));
    }
    for (int i = 0; i < element.GetNumChildren(); ++i) collect(result, *element.GetChild(i), viewport, model);
}
} // namespace

const Measurement* PreviewFrame::find(Key key) const {
    const auto it = boxes.find(key);
    return it == boxes.end() ? nullptr : &it->second;
}

PreviewFrame renderPreview(const PreviewRequest& request) {
    PreviewFrame frame;
    Diagnostics diagnostics(frame);
    Files files(request);
    GeometryRecorder recorder(request, frame);
    Runtime lifetime(diagnostics, files, recorder);
    const auto font = ResourceLocator{}.publicAsset("fonts/LatoLatin-Regular.ttf");
    if (!Rml::LoadFontFace(font.generic_u8string()) ||
        !Rml::LoadFontFace(font.generic_u8string(), "AzureGame", Rml::Style::FontStyle::Normal))
        throw std::runtime_error("Missing AzureGame font");
    const auto cjk = font.parent_path() / "NotoSansCJKsc-Regular.otf";
    if (fs::is_regular_file(cjk)) Rml::LoadFontFace(cjk.generic_u8string(), true);
    auto* context = Rml::CreateContext("ui-editor", {request.width, request.height}, &recorder);
    if (!context) throw std::runtime_error("Cannot create RmlUi design context");
    context->SetDensityIndependentPixelRatio(request.density);
    auto path = request.files.path.generic_u8string();
    std::replace(path.begin(), path.end(), ':', '|');
    auto* doc = context->LoadDocumentFromMemory(marked(request.model), path);
    if (!doc) throw std::runtime_error("Cannot load RML for preview");
    doc->Show();
    if (request.mock) request.mock->apply(*doc);
    context->Update();
    context->Render();
    collect(frame, *doc, {0, 0, float(request.width), float(request.height)}, request.model);
    return frame;
}
} // namespace azurerender::ui_editor
