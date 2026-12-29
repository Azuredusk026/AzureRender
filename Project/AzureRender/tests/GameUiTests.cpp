#include "runtime/GameUi.hpp"
#include "runtime/InputActions.hpp"
#include "foundation/NativeFilePath.hpp"
#include <RmlUi/Core/RenderInterface.h>
#include <RmlUi/Core/Vertex.h>
#include <iostream>
#include <utility>
#include <vector>
#include <stdexcept>
#include <filesystem>
#include <fstream>
struct TestRenderer: Rml::RenderInterface {
    Rml::ColourbPremultiplied panel{};
    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices,Rml::Span<const int>) override {
        if (vertices.size()==4 && vertices[0].colour.alpha>0) panel=vertices[0].colour;
        return ++next;
    }
    unsigned texturedDraws=0;
    void RenderGeometry(Rml::CompiledGeometryHandle,Rml::Vector2f,Rml::TextureHandle texture)override{
        if (texture) ++texturedDraws;
    }
    void ReleaseGeometry(Rml::CompiledGeometryHandle)override{}
    Rml::TextureHandle LoadTexture(Rml::Vector2i& size,const Rml::String& source)override{if(!std::filesystem::is_regular_file(azurerender::nativeFilePath(std::filesystem::u8path(source))))return 0;lastImage=source;size={16,16};++imageLoads;return ++next;}
    bool previewRendered = false;
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> p,Rml::Vector2i d) override {
        if (d.x == 192 && d.y == 108 && p.size() == 192 * 108 * 4 &&
            p[0] == 232 && p[1] == 101 && p[2] == 12 && p[3] == 255) previewRendered = true;
        return ++next;
    }
    void ReleaseTexture(Rml::TextureHandle)override{}
    void EnableScissorRegion(bool)override{}
    void SetScissorRegion(Rml::Rectanglei)override{}
    std::uintptr_t next=0;
    unsigned imageLoads=0;
    std::string lastImage;
};
static void testOverlayFont(const std::filesystem::path& folder, const std::filesystem::path& font,
                            TestRenderer& renderer) {
    const auto path=folder/"overlay-font.rml";
    std::ofstream(path) << R"(<rml><head><style>
        body { font-family: AzureGame; font-size: 24px; }
    </style></head><body><div id="caption"></div></body></rml>)";
    azurerender::GameUi overlay(path,font,renderer);
    overlay.resize(640,360,1);
    overlay.setText("caption","Line");
    overlay.update(1.0/60.0);
    const auto before=renderer.texturedDraws;
    overlay.render();
    if (renderer.texturedDraws==before) throw std::runtime_error("RML overlay produced no font texture");
}

static void testStyle(const std::filesystem::path& folder, const std::filesystem::path& font,
                      TestRenderer& renderer) {
    const auto path=folder/"style.rml";
    std::ofstream(path) << R"(<rml><head><style>
        body { margin: 0; width: 100%; height: 100%; }
        div { display: block; }
        #plate { background-color: #ff0000c8; }
        .night #plate { background-color: #0000ffa0; }
        #line { width: 2em; height: 1em; font-size: 4vh; }
    </style></head><body><div id="theme"><div id="plate">
        <div id="line" style="font-size: 5vh;"></div>
    </div></div></body></rml>)";
    azurerender::GameUi ui(path,font,renderer);
    const auto expect=[&](float width,int alpha,bool night) {
        ui.update(0);
        ui.render();
        const auto& color=renderer.panel;
        if (ui.bounds("line")[2]!=width || color.alpha!=alpha || (night ? color.blue : color.red)!=alpha)
            throw std::runtime_error("UI factor did not follow RCSS: width="+std::to_string(ui.bounds("line")[2])+
                                     ", alpha="+std::to_string(color.alpha));
    };
    ui.resize(800,600,1);
    expect(60,200,false);
    ui.setStyleFactor("line","font-scale",1.5);
    ui.setStyleFactor("plate","background-opacity",.5);
    expect(90,100,false);
    ui.setStyleFactor("line","font-scale",1.5);
    ui.setClass("theme","night",true);
    expect(90,80,true);
    ui.resize(600,400,1);
    expect(60,80,true);
    ui.setStyleFactor("line","font-scale",2);
    ui.setStyleFactor("plate","background-opacity",.25);
    expect(80,40,true);
    for (const auto* key : {"font-scale","background-opacity","color"}) {
        bool rejected=false;
        try { ui.setStyleFactor("line",key,-.1); } catch (const std::invalid_argument&) { rejected=true; }
        if (!rejected) throw std::runtime_error("Invalid style factor accepted");
    }
    ui.setStyleFactor("line","font-scale",1);
    ui.setStyleFactor("plate","background-opacity",1);
    expect(40,160,true);
    ui.setClass("theme","night",false);
    expect(40,200,false);
}
static void testCaption(const std::filesystem::path& folder, const std::filesystem::path& font,
                        TestRenderer& renderer) {
    const auto path = folder / "caption.rml";
    std::ofstream(path) << R"(<rml><head><style>
       body { margin: 0; width: 100%; height: 100%; font-family: Lato; }
       div { display: block; }
       </style></head><body><div id="line"></div><azure-bitmap id="film"></azure-bitmap></body></rml>)";
    azurerender::GameUi ui(path, font, renderer);
    ui.resize(800, 600, 1);
    const auto check = [](bool valid) { if (!valid) throw std::runtime_error("Caption or layout contract"); };
    const auto line = ui.caption("line",
        "[color=#f9a93a][b]海[/b][/color][pause=0.5][ruby=hǎi]海[/ruby][shake=2]{who}[/shake]", {{"who","<b>"}} );
    check(line.first == "海海<b>" && line.second == 5);
    check(ui.reveal("line", .1, 10) == 1 && ui.reveal("line", .699, 10) == 1);
    check(ui.reveal("line", .7, 10) == 2 && ui.reveal("line", 1, 10) == 5);
    const auto rendered = ui.text("line");
    check(rendered.find("hǎi") != std::string::npos && rendered.find("&lt;b&gt;") != std::string::npos);
    check(ui.reveal("line", 0, 0) == 5 && ui.text("line") != rendered);
    check(ui.reveal("line", .01, 10) == 0);
    check(ui.caption("", "á🙂[b]{x}[/b]", {{"x","[pause=9]"}}).second == 11);
    check(ui.caption("", "{{number} [[b]", {}).first == "{number} [b]");
    for (const auto* bad : {"[color=red]a[/color]", "[b]hi", "[pause=-.2]", "[b]x[/shake]", "{missing}"}) {
        bool rejected = false;
        try { ui.caption("line", bad, {}); } catch (const std::invalid_argument&) { rejected = true; }
        check(rejected && ui.reveal("line", 0, 0) == 5);
    }
    ui.setBox("line", {.125, .5, .5, .25});
    ui.update(.01);
    auto b = ui.bounds("line");
    check(b[0] == 100 && b[1] == 300 && b[2] == 400 && b[3] == 150);
    ui.resize(400, 300, 1);
    ui.update(.01);
    check(ui.bounds("line")[2] == 200);
    bool rejected = false;
    try { ui.setBox("line", {.75,0,.5,.5}); } catch (const std::invalid_argument&) { rejected = true; }
    check(rejected && ui.bounds("line")[2] == 200);
    check(ui.videoState("film") == "stopped" && !ui.playVideo("film", folder/"missing.mp4"));
    check(ui.playVideo("film", {}) && ui.videoState("film") == "stopped");
}
static void testCards(const std::filesystem::path& folder, const std::filesystem::path& font,
                      TestRenderer& renderer) {
    const auto path = folder / "cards.rml";
    std::ofstream(path) << R"(<rml><head><style>
        .card { display: block; width: 260px; height: 80px; }
        azure-bitmap { display: inline-block; width: 96px; height: 54px; }
        </style></head><body><div id="cards">
        <button id="card" class="card" data-action="pick"><azure-bitmap id="photo"></azure-bitmap><span id="name"></span></button>
        </div></body></rml>)";
    azurerender::GameUi ui(path, font, renderer);
    ui.resize(640,360,1);
    ui.repeatRows("cards", 3);
    ui.setText("name-2", "<b>User</b>");
    int selected = 0;
    ui.setActionHandler([&](std::string action) { if (action == "pick") selected = ui.selectedRow("cards"); });
    ui.update(.016);
    const auto b = ui.bounds("photo-2");
    const int x = static_cast<int>(b[0] + 8), y = static_cast<int>(b[1] + 8);
    ui.pointer(x, y, true);
    ui.pointer(x, y, false);
    if (selected != 2 || ui.text("name-2") != "&lt;b&gt;User&lt;/b&gt;")
        throw std::runtime_error("Rows must route nested hits and escape user text");
    if (ui.requestPreview()) throw std::runtime_error("An unmounted preview captured host UI");
    ui.enablePreview();
    if (!ui.requestPreview() || ui.requestPreview()) throw std::runtime_error("Preview request coalescing");
    const std::uint8_t pixel[] = {232, 101, 12, 50};
    ui.completePreview(1, 1, pixel);
    const auto thumbnail = ui.preview();
    if (ui.needsPreview() || !ui.setBitmap("photo-2", thumbnail) ||
        ui.setBitmap("photo-2", "invalid") || ui.setBitmap("photo-2", thumbnail + "0"))
        throw std::runtime_error("Thumbnail contract");
    ui.update(.016);
    ui.render();
    if (!renderer.previewRendered) throw std::runtime_error("Preview color or extent");
    ui.repeatRows("cards", 0);
    ui.repeatRows("cards", 2);
    if (ui.selectedRow("cards") || !ui.text("name-2").empty()) throw std::runtime_error("Stale row state");
}
static void testInitialText(const std::filesystem::path& folder, const std::filesystem::path& font,
                            TestRenderer& renderer) {
    const auto path = folder / "initial-text.rml";
    std::ofstream(path) << R"(<rml><head></head><body>
        <div id="date" data-initial-text="local-date">Placeholder</div>
        <span id="time" data-initial-text="local-time"></span>
        <div id="static" data-initial-text="unknown">Fallback</div>
        <div data-initial-text="room"><span id="name" data-initial-text="room">Name</span></div>
        </body></rml>)";
    azurerender::GameUi ui(path, font, renderer);
    ui.initializeText({{"local-date", "2030/02/17"}, {"local-time", "06:40"}, {"room", "<em>Blue</em>"}});
    if (ui.text("date") != "2030/02/17" || ui.text("time") != "06:40" || ui.text("static") != "Fallback")
        throw std::runtime_error("Initial text must be ready before the first tick and preserve missing keys");
    if (ui.text("name") != "&lt;em&gt;Blue&lt;/em&gt;")
        throw std::runtime_error("Initial text must escape markup and retain nested controls");
    ui.setText("time", "06:41");
    ui.update(.016);
    ui.render();
    if (ui.text("time") != "06:41")
        throw std::runtime_error("A script update must take precedence after mounting");
}

static void testPointerRelease(const std::filesystem::path& folder, const std::filesystem::path& font,
                               TestRenderer& renderer) {
    const auto document = folder / "pointer-release.rml";
    std::ofstream(document) << R"(<rml><head><style>
        body { font-family: LatoLatin; }
        input, button, #only { display: block; width: 240px; height: 24px; margin-bottom: 8px; }
        slidertrack { height: 24px; }
        sliderbar { width: 20px; height: 24px; }
        </style></head><body>
        <input id="range" type="range" min="0" max="100" value="100"
               data-action="save" data-action-on-release="save"/>
        <button id="normal" data-action="normal">Legacy</button>
        <button id="both" data-action="toggle" data-action-on-release="toggle">Toggle</button>
        <div id="owner"><div id="only" data-action-on-release="end">End</div></div>
        <button id="disabled" disabled="disabled" data-action-on-release="disabled">Disabled</button>
        </body></rml>)";

    azurerender::GameUi ui(document, font, renderer);
    ui.update(.016);
    std::vector<std::string> actions;
    ui.setActionHandler([&](std::string value) { actions.push_back(value); });
    const auto pointer = [&](const char* id, bool down) {
        const auto area = ui.bounds(id);
        const int x = static_cast<int>(area[0] + area[2] * .5F);
        const int y = static_cast<int>(area[1] + area[3] * .5F);
        if (!ui.wantsPointer(x, y)) throw std::runtime_error(std::string("Unreachable control: ") + id);
        ui.pointer(x, y, down);
        ui.update(.016);
    };
    const auto expect = [&](const std::vector<std::string>& wanted) {
        if (actions != wanted) throw std::runtime_error("Unexpected actions after pointer gesture");
        actions.clear();
    };

    pointer("range", true);
    expect({});
    const float value = std::stof(ui.formValue("range"));
    if (value <= 0 || value >= 100) throw std::runtime_error("Track did not update the thumb");
    pointer("range", false);
    expect({"save"});
    pointer("range", true);
    for (int x = 130; x < 290; x += 10) ui.pointer(x, 10, true);
    expect({});
    ui.pointer(600, 340, false);
    ui.pointer(600, 340, false);
    expect({"save"});

    pointer("both", true);
    pointer("both", false);
    expect({"toggle"});
    pointer("normal", true);
    pointer("normal", false);
    expect({"normal"});
    pointer("normal", true);
    ui.pointer(600, 340, false);
    expect({});
    pointer("only", true);
    pointer("normal", false);
    expect({"end"});
    ui.pointer(600, 340, true);
    pointer("only", false);
    expect({});
    pointer("disabled", true);
    ui.pointer(600, 340, false);
    expect({});

    pointer("only", true);
    ui.setVisible("owner", false);
    ui.update(.016);
    ui.pointer(600, 340, false);
    expect({});
    ui.setVisible("owner", true);
    ui.update(.016);
    pointer("only", true);
    ui.setText("owner", "Replacement");
    ui.update(.016);
    ui.pointer(600, 340, false);
    expect({});
}

static void testTargetClicks(const std::filesystem::path& folder, const std::filesystem::path& font,
                             TestRenderer& renderer) {
    const auto document=folder/"target-click.rml";
    std::ofstream(document) << R"(<rml><head><style>
        body { font-family: LatoLatin; }
        .control { position: absolute; left: 20dp; top: 20dp; width: 120dp; height: 44dp; }
        #icon, #inner { position: absolute; left: 0; top: 0; width: 100%; height: 100%; }
        #label { pointer-events: none; }
        #list { position: absolute; left: 180dp; top: 20dp; width: 120dp; height: 70dp;
                overflow-x: hidden; overflow-y: auto; }
        #list scrollbarvertical { width: 8dp; }
        #space { display: block; height: 360dp; width: 80dp; }
        #tail { display: block; width: 80dp; height: 30dp; }
        </style></head><body>
        <button id="primary" class="control" data-action="launch"><span id="icon">Icon</span>
            <span id="inner" data-action="details">Details</span></button>
        <button id="cover" class="control" data-action="other">Other</button>
        <button id="disabled" class="control" disabled="disabled" data-action="blocked">Blocked</button>
        <div id="caption" class="control">Caption</div>
        <div id="label" class="control">Transparent</div>
        <div id="list"><div id="space">First</div><button id="tail" data-action="tail">Last</button></div>
        </body></rml>)";
    azurerender::GameUi ui(document,font,renderer);
    std::vector<std::string> actions;
    ui.setActionHandler([&](std::string name){ actions.push_back(std::move(name)); });
    for (float density : {1.F,1.5F,2.F}) {
        ui.resize(640,360,density);
        for (const auto* name : {"primary","inner","cover","disabled","caption"}) ui.setVisible(name,true);
        ui.update(.016);
        const auto area=ui.bounds("primary");
        const int x=static_cast<int>(area[0]+area[2]*.5F), y=static_cast<int>(area[1]+area[3]*.5F);
        auto check=[&](const char* name,bool accepted) {
            if (ui.clickTarget(name,x,y)!=accepted)
                throw std::runtime_error(std::string("Invalid click ownership: ")+name);
        };
        auto hide=[&](const char* name) {ui.setVisible(name,false);ui.update(.016);};
        check("primary",false);
        hide("caption");
        check("disabled",false);
        hide("disabled");
        if (!ui.wantsPointer(x,y)) throw std::runtime_error("Overlay must receive pointer input");
        check("primary",false);
        check("cover",true);
        hide("cover");
        check("cover",false);
        check("primary",false);
        check("inner",true);
        hide("inner");
        check("primary",true);
        if (ui.viewportPointer().valid) throw std::runtime_error("Click leaked through a control");
        ui.pointer(x,y,true);
        ui.pointer(480,270,true);
        if (ui.viewportPointer().valid) throw std::runtime_error("Drag escaped a control");
        ui.pointer(480,270,false);
        ui.pointer(480,270,true);
        const auto sample=ui.viewportPointer();
        if (!sample.valid || !sample.down || sample.x!=.75 || sample.y!=.75 || sample.aspect!=640./360.)
            throw std::runtime_error("Incorrect viewport coordinates");
        ui.pointer(-1,270,false);
        if (ui.viewportPointer().valid || ui.viewportPointer().down)
            throw std::runtime_error("Off-screen pointer remained active");
        ui.pointer(x,y,true);
        check("primary",false);
        if (ui.scrollIntoView("tail")) throw std::runtime_error("Scroll interrupted a pointer gesture");
        ui.pointer(x,y,false);
        ui.resetScroll("list");
        ui.update(.016);
        const auto before=ui.bounds("tail");
        if (ui.scrollIntoView("cover") || !ui.scrollIntoView("tail"))
            throw std::runtime_error("Scroll visibility check failed");
        const auto after=ui.bounds("tail");
        const int tx=static_cast<int>(after[0]+after[2]*.5F), ty=static_cast<int>(after[1]+after[3]*.5F);
        if (before[1]<=after[1] || !ui.clickTarget("tail",tx,ty)) {
            const auto list=ui.bounds("list");
            std::cerr<<"Scroll at density "<<density<<" list: "<<list[0]<<","<<list[1]<<","<<list[2]<<","<<list[3]
                     <<" top: "<<before[1]<<" -> "<<after[1]<<" center: "<<tx<<","<<ty
                     <<" interactive: "<<ui.wantsPointer(tx,ty)<<"\n";
            throw std::runtime_error("Last control in a scrolling list is unreachable");
        }
        if (actions!=std::vector<std::string>{"other","details","launch","launch","tail"})
            throw std::runtime_error("A rejected target dispatched an action or interrupted a gesture");
        actions.clear();
    }
    std::cout<<"GameUi click ownership passed at three pixel densities\n";
}

static void testVerticalNavigation(const std::filesystem::path& folder,
                                   const std::filesystem::path& font,
                                   TestRenderer& renderer) {
    const auto document = folder / "vertical-navigation.rml";
    std::ofstream(document) << R"(<rml><head><style>
        body { font-family: LatoLatin; }
        button { display: block; tab-index: auto; }
        #first { nav-down: #second; }
        #second { nav-up: #first; }
        </style></head><body>
        <button id="first" data-action="first">First</button>
        <button id="second" data-action="second">Second</button>
        </body></rml>)";

    std::string action;
    unsigned actionCount = 0;
    azurerender::GameUi ui(document, font, renderer);
    ui.update(1.0 / 60.0);
    ui.focus("first");
    ui.setActionHandler([&](std::string value) {
        action = value;
        ++actionCount;
    });

    constexpr int enter = 257;
    constexpr int down = 264;
    constexpr int up = 265;
    const auto press = [&](int key) {
        ui.key(key, true);
        ui.key(key, false);
        ui.update(1.0 / 60.0);
    };
    const auto verifyStep = [&](const char* step, int key, bool routed, const char* focused) {
        if (ui.wantsNavigationKey(key) != routed)
            throw std::runtime_error(std::string(step) + ": unexpected key ownership");
        actionCount = 0;
        press(key);
        if (actionCount != 0)
            throw std::runtime_error(std::string(step) + ": direction key dispatched an action");
        press(enter);
        if (actionCount != 1 || action != focused)
            throw std::runtime_error(std::string(step) + ": Enter did not activate the expected focus");
    };

    verifyStep("Up at the first button", up, false, "first");
    verifyStep("Down to the second button", down, true, "second");
    verifyStep("Down at the second button", down, false, "second");
    verifyStep("Up to the first button", up, true, "first");
    std::cout << "GameUi vertical navigation passed four focus and action checks\n";
}

static void testLayeredRegions(const std::filesystem::path& folder, const std::filesystem::path& font,
                               TestRenderer& renderer) {
    std::ofstream(folder/"investigation.rml") << R"(<rml><head><style>
        body { margin: 0; width:100%; height:100%; }
        #modal { position:absolute; left:122px; top:60px; width:25px; height:30px; }
        </style></head><body><button id="modal" data-action="accept">OK</button></body></rml>)";
    std::ofstream(folder/"office.azure2d") << R"({
        "schemaVersion":2, "size":[640,360], "ui":"investigation.rml",
        "items":[{"kind":"rectangle","id":"safe","parallax":0.5,"rect":[100,50,80,60],"color":"#222233"}]
    })";
    azurerender::GameUi ui(folder/"office.azure2d",font,renderer);
    azurerender::InputActions actions;
    actions.configure({{"accept",{32}}});
    ui.setActionHandler([&](const std::string& name) {
        if (name=="ui-region:safe") actions.activateRegion("safe");
        else if (!actions.activate(name)) throw std::runtime_error("Unknown scene action");
    });
    ui.resize(640,360,1);
    auto& state=ui.layeredState();
    state.regions.push_back({"safe", "<button id='fake'>A & B</button>", "safe", {100,50,80,60}});
    ui.update(.016);
    bool escaped=false;
    try { (void)ui.bounds("fake"); } catch (const std::invalid_argument&) { escaped=true; }
    if (!escaped || ui.wantsPointer(210,60)) throw std::runtime_error("Region label inserted a control");
    const auto click=[&](int x,int y) { ui.pointer(x,y,true); ui.pointer(x,y,false); ui.update(.016); };
    click(136,76);
    if (!actions.pressed("accept") || actions.pressed("ui-region:safe"))
        throw std::runtime_error("A dialogue control did not occlude a region");
    actions.endStep();
    ui.pointer(114,76,true);
    state.camera[0]=4;
    ui.update(.016);
    ui.pointer(114,76,false);
    if (!actions.pressed("ui-region:safe") || actions.down("ui-region:safe"))
        throw std::runtime_error("A moving region lost its pointer capture");
    actions.endStep();
    if (actions.pressed("ui-region:safe")) throw std::runtime_error("A region survived a fixed step");
    ui.pointer(114,76,true);
    state.camera[0]=160;
    ui.update(.016);
    ui.pointer(114,76,false);
    if (actions.pressed("ui-region:safe") || ui.wantsPointer(114,76))
        throw std::runtime_error("Released over a stale location");
    ui.resize(1280,720,2);
    ui.update(.016);
    const auto rect=ui.bounds("azure-region-safe");
    if (rect!=std::array<float,4>{40,100,160,120}) throw std::runtime_error("Region scaled twice at 2x DPI");
    click(70,130);
    if (!actions.pressed("ui-region:safe")) throw std::runtime_error("Resized region missed");
    actions.endStep();
    state.poses["safe"].opacity=0;
    ui.update(.016);
    if (ui.wantsPointer(70,130)) throw std::runtime_error("Invisible layer captured input");
    state.poses.clear();
    ui.update(.016);
    ui.pointer(70,130,true);
    state.regions.clear();
    ui.update(.016);
    ui.pointer(70,130,false);
    if (ui.wantsPointer(70,130) || actions.pressed("ui-region:safe"))
        throw std::runtime_error("Removed region activated on release");
}

int main(int argc,char** argv){
 if(argc!=3)return 2;
 try{TestRenderer renderer;azurerender::GameUi ui(argv[1],argv[2],renderer);
  ui.resize(640,360,1);ui.setText("status","destination");ui.update(1.0/60.0);
  if(ui.text("status")!="destination")throw std::runtime_error("UI text binding failed");
  std::string action;ui.setActionHandler([&](std::string value){action=value;});
  const auto button=ui.bounds("pause");std::cout<<"button: "<<button[0]<<","<<button[1]<<","<<button[2]<<","<<button[3]<<'\n';
  const auto x=static_cast<int>(button[0]+button[2]/2),y=static_cast<int>(button[1]+button[3]/2);
  if(!ui.wantsPointer(x,y)||ui.wantsPointer(630,350))throw std::runtime_error("UI pointer focus must be limited to interactive controls");
  ui.pointer(x,y,true);ui.pointer(x,y,false);ui.update(1.0/60.0);
  if(action!="pause")throw std::runtime_error("UI button action failed");
  ui.resize(1280,720,2);ui.update(1.0/60.0);ui.render();
  bool rejected=false;try{ui.setText("missing","text");}catch(const std::exception&){rejected=true;}
  if(!rejected)throw std::runtime_error("Unknown UI element must be rejected");
  const auto folder=std::filesystem::temp_directory_path()/std::filesystem::u8path(u8"azure-ui 中文 🌟 relative-image");std::filesystem::create_directories(folder);
  testOverlayFont(folder,argv[2],renderer);
  const auto font=folder/"font.ttf";std::filesystem::copy_file(argv[2],font,std::filesystem::copy_options::overwrite_existing);
  const auto image=folder/std::filesystem::u8path(u8"精灵.svg");std::ofstream(image)<<"<svg width='16' height='16'/>";
  std::ofstream(folder/"scene.azure2d")<<u8R"({"schemaVersion":1,"size":[640,360],"items":[{"id":"tile","kind":"sprite","rect":[0,0,16,16],"image":"精灵.svg"}]})";
  {azurerender::GameUi sprites(folder/"scene.azure2d",font,renderer);sprites.update(.016);sprites.render();}
  if(renderer.imageLoads!=1||std::filesystem::u8path(renderer.lastImage)!=image)throw std::runtime_error("Windows 2D documents must resolve relative Unicode textures against their own directory");
  testLayeredRegions(folder,font,renderer);
  const auto form=folder/"notes.rml";
  std::ofstream(form)<<"<rml><head></head><body><div id='note'><textarea id='body'></textarea></div><img id='preview' width='16' height='16'/></body></rml>";
  {
   azurerender::GameUi notes(form,font,renderer);notes.resize(640,360,1);notes.update(.016);
   const auto replacement=azurerender::nativeFilePath(folder/std::string(80,'p')/std::filesystem::u8path(u8"本机 图片.svg"));
   std::filesystem::create_directories(replacement.parent_path());std::ofstream(replacement)<<"<svg width='16' height='16'/>";
   const auto before=renderer.imageLoads;
   notes.setImage("preview",azurerender::nativeFilePath(replacement));notes.update(.016);notes.render();
   if(renderer.imageLoads!=before+1||azurerender::nativeFilePath(std::filesystem::weakly_canonical(std::filesystem::u8path(renderer.lastImage)))!=azurerender::nativeFilePath(std::filesystem::weakly_canonical(replacement)))
       throw std::runtime_error("Dynamic images must resolve native Unicode paths");
   bool wrongImage=false;try{notes.setImage("note",replacement);}catch(const std::invalid_argument&){wrongImage=true;}
   if(!wrongImage)throw std::runtime_error("Image binding must reject ordinary elements");
   notes.setImage("preview",{});notes.update(.016);notes.render();
   notes.setFormValue("body",u8"笔记\n<&>");
   if(notes.formValue("body")!=u8"笔记\n<&>")throw std::runtime_error("UI UTF-8 form text changed");
   notes.setFormValue("body","");
   const auto field=notes.bounds("body");
   const auto fieldX=static_cast<int>(field[0]+field[2]/2);
   const auto fieldY=static_cast<int>(field[1]+field[3]/2);
   notes.pointer(fieldX,fieldY,true);notes.pointer(fieldX,fieldY,false);
   if(!notes.wantsKeyboard())throw std::runtime_error("UI textarea did not receive focus");
   notes.character(U'一');notes.key(257,true);notes.key(257,false);notes.character(U'二');
   if(notes.formValue("body")!=u8"一\n二")throw std::runtime_error("Enter did not insert a line break");
   notes.setVisible("note",false);notes.update(.016);
   if(notes.wantsPointer(12,12))throw std::runtime_error("Hidden form receives pointer input");
   notes.setVisible("note",true);notes.update(.016);
   bool wrongElement=false;try{notes.formValue("note");}catch(const std::invalid_argument&){wrongElement=true;}
   if(!wrongElement)throw std::runtime_error("UI form binding must reject ordinary elements");
  }
  const auto navigation=folder/"navigation.rml";
  std::ofstream(navigation)<<"<rml><head><style>body { font-family: LatoLatin; } button { tab-index: auto; } #room { nav-right: #menu; } #menu { nav-left: #room; }</style></head>"
      "<body data-action-on-escape='back'><button id='room' data-action='open'>Room</button>"
      "<div id='panel' style='display: none'><button id='menu' data-action='menu'>Menu</button></div></body></rml>";
  {
   azurerender::GameUi study(navigation,font,renderer);study.update(.016);
   study.setActionHandler([&](std::string value){action=value;});
   if(!study.wantsNavigationKey(258)||!study.wantsNavigationKey(257)||!study.wantsNavigationKey(256)
       ||study.wantsNavigationKey('F')||ui.wantsNavigationKey(256))
       throw std::runtime_error("Focused game documents own navigation keys and their configured Escape action");
   study.focus("room");
   study.key(257,true);study.key(257,false);
   if(action!="open")throw std::runtime_error("Focused room control must receive Enter");
   study.focus("menu");
   study.key(257,true);study.key(257,false);
   if(action!="open")throw std::runtime_error("A hidden descendant must not receive focus");
   study.setVisible("panel",true);
   study.focus("room");
   if(!study.wantsNavigationKey(262)||study.wantsNavigationKey(264))
       throw std::runtime_error("Only configured directions belong to the focused game control");
   study.key(262,true);study.key(262,false);
   study.key(257,true);study.key(257,false);
   if(action!="menu")throw std::runtime_error("Right must transfer focus to the configured target");
   study.key(263,true);study.key(263,false);
   study.key(257,true);study.key(257,false);
   if(action!="open")throw std::runtime_error("Left must return focus to the source");
   study.key(258,true);study.key(258,false);
   study.key(257,true);study.key(257,false);
   if(action!="menu")throw std::runtime_error("Tab must move focus to the next visible button");
   study.focus("menu");
   study.key(257,true);study.key(257,false);
   if(action!="menu")throw std::runtime_error("Focus must follow visibility changes in the same update");
   if(!study.key(256,true)||action!="back")throw std::runtime_error("Document Escape action missing");
   action.clear();
   study.key(256,true,true);study.key(256,false);
   if(!action.empty())throw std::runtime_error("Escape must dispatch once per key press");
   study.setVisible("panel",false);
   study.focus("room");
   study.key(257,true);study.key(257,false);
   if(action!="open")throw std::runtime_error("Enter must return to the original trigger");
  }
  testVerticalNavigation(folder, font, renderer);
  testStyle(folder, font, renderer);
  testCaption(folder, font, renderer);
  testCards(folder, font, renderer);
  testInitialText(folder, font, renderer);
  testPointerRelease(folder, font, renderer);
  testTargetClicks(folder, font, renderer);
  const auto scrollDocument=folder/"wheel.rml";
  std::ofstream(scrollDocument)<<R"(<rml><head><style>
      body { font-family: LatoLatin; }
      #scroll { position:absolute;left:20px;top:20px;width:160px;height:100px;overflow-y:scroll; }
      .card { display:inline-block;width:25px;height:40px; }
      .large .card { width:40px; }
      #tail { height:440px; }
      </style></head><body id="theme"><div id="scroll"><span class="card" id="a">A</span><span class="card" id="b">B</span><span class="card" id="c">C</span><span class="card" id="d">D</span><div id="tail"></div></div></body></rml>)";
  {
   azurerender::GameUi scroll(scrollDocument,font,renderer);scroll.resize(640,360,1);scroll.update(.016);
   const auto regular=scroll.bounds("a");
   scroll.setClass("theme","large",true);scroll.update(.016);
   const auto start=scroll.bounds("a");
   if(start[2]<=regular[2])throw std::runtime_error("Theme must restyle existing elements");
   if(!scroll.wheel(40,40,0,1)||scroll.bounds("a")!=start)throw std::runtime_error("Scroll container must own up at the top");
   if(scroll.wheel(560,310,0,-1))throw std::runtime_error("Outside wheel must be available to the host");
   if(!scroll.wheel(40,40,0,-1))throw std::runtime_error("Scroll container did not consume the wheel");
   if(scroll.viewportPointer().wheel!=-1)throw std::runtime_error("A panel wheel event leaked into the viewport");
   for(int frame=0;frame<24;++frame)scroll.update(.016);
   if(scroll.bounds("a")[1]>=start[1])throw std::runtime_error("Wheel must move the card up");
   scroll.resetScroll("scroll");scroll.update(.016);
   if(scroll.bounds("a")[1]!=start[1])throw std::runtime_error("Reopened scroll area must start at the top");
   scroll.setClass("theme","large",false);scroll.update(.016);
   if(scroll.bounds("a")[2]!=regular[2])throw std::runtime_error("Class removal must restore the original layout");
   scroll.setVisible("scroll",false);scroll.update(.016);
   if(scroll.wheel(40,40,0,-1))throw std::runtime_error("Hidden scroll container consumed the wheel");
   scroll.pointer(480,270,true);
   if(!scroll.viewportPointer().down || scroll.viewportPointer().wheel!=-2)
       throw std::runtime_error("Viewport wheel or drag lost after closing a panel");
   scroll.resize(800,360,1.5F);
   if(scroll.viewportPointer().valid || scroll.viewportPointer().down)
       throw std::runtime_error("Resize retained stale viewport dimensions");
   scroll.pointer(400,180,false);
   if(!scroll.viewportPointer().valid || scroll.viewportPointer().x!=.5 || scroll.viewportPointer().y!=.5)
       throw std::runtime_error("DPI scale was applied twice");
  }
  std::filesystem::remove_all(folder);
  if(renderer.imageLoads!=2)throw std::runtime_error("Relative and dynamic Unicode images must both reach the renderer");
  std::cout<<"RmlUi document, text binding, button action, DPI resize and invalid element handling passed\n";
 }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
