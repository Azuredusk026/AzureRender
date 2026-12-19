#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include "Demo.hpp"
#include "Results.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <memory>
#include <stdexcept>

namespace {
using namespace Gdiplus;
using std::wstring;
using std::to_wstring;
constexpr int W = 1440, H = 900;
constexpr DWORD ink = 0xffedf2ff, muted = 0xffa4b1c8, edge = 0xff30394c;
constexpr DWORD ground = 0xff0d111b, panel = 0xff161e2c, blue = 0xff89bcff, gold = 0xffffc278;
constexpr DWORD active = 0xff294474;
constexpr const char* paths[] = {"traditional", "subpasses", "drlr"};
constexpr const wchar_t* names[] = {L"传统多遍", L"子通道", L"动态局部读取"};
constexpr const wchar_t* views[] = {L"最终画面", L"基础色", L"法线与深度", L"卡通着色", L"内轮廓遮罩"};
constexpr const wchar_t* steps[] = {L"观察模型", L"拆解描边", L"同帧比较", L"配对结果", L"原始记录"};
constexpr const wchar_t* hints[] = {
    L"空格定格，单击软管接缝放大。再次单击恢复全图。",
    L"O 开关内轮廓，V 查看基础色、法线深度和遮罩。",
    L"单击任一图可同步放大同一位置。D 返回单幅。",
    L"以独立运行配对，正值表示相对基线节省时间。",
    L"核对两次运行的设备、参数、时间和文件摘要。"
};

using demo::Results;
using demo::wide;
struct State {
    int path = 0, frame = 0, view = 0, step = 0, count = 1;
    bool outline = false, playing = true, compare = false, replay = false;
    std::string scene = "fox";
};
struct Picture {
    demo::Frame frame;
    void accept(demo::Frame pixels) {
        if (pixels.width <= 0 || pixels.height <= 0 ||
            pixels.rgba.size() != size_t(pixels.width) * pixels.height * 4)
            throw std::runtime_error("Invalid Vulkan readback size");
        for (size_t i = 0; i < pixels.rgba.size(); i += 4)
            std::swap(pixels.rgba[i], pixels.rgba[i+2]); // GDI+ PixelFormat32bppRGB
        frame = std::move(pixels);
    }
};

struct Gallery {
    std::array<Picture, 4> images;
    int different = 0, maximum = 0;
    void load(const State& s) {
        if (!s.compare) {
            images[0].accept(demo::render(s.scene, paths[s.path], s.outline, s.frame, s.view));
            return;
        }
        for (int i = 0; i < 3; ++i)
            images[i].accept(demo::render(s.scene, paths[i], s.outline, s.frame, 0));
        auto& a = images[0].frame;
        auto& b = images[1].frame;
        auto& c = images[2].frame;
        if (a.width != b.width || a.width != c.width || a.height != b.height || a.height != c.height)
            throw std::runtime_error("Frame extents differ");
        auto& d = images[3].frame;
        d.width = a.width;
        d.height = a.height;
        d.rgba.resize(a.rgba.size());
        for (size_t i = 0; i < d.rgba.size(); i += 4) {
            int delta = 0;
            for (size_t j = i; j < i + 4; ++j) {
                const auto range = std::minmax({a.rgba[j], b.rgba[j], c.rgba[j]});
                delta = std::max(delta, range.second - range.first);
            }
            different += delta != 0;
            maximum = std::max(maximum, delta);
            d.rgba[i] = delta ? 84 : 34;
            d.rgba[i + 1] = delta ? 105 : 22;
            d.rgba[i + 2] = delta ? 255 : 17;
            d.rgba[i + 3] = 255;
        }
    }
};

struct Hit {
    RectF box;
    UINT key;
};
struct App {
    HWND window{};
    State state;
    State live;
    float liveX = .5f, liveY = .5f;
    bool liveZoom = false;
    Results report;
    Gallery gallery;
    wstring error;
    float scale = 1, dx = 0, dy = 0;
    float centerX = .5f, centerY = .5f;
    bool zoom = false, fullscreen = false, details = false;
    WINDOWPLACEMENT placement{sizeof(WINDOWPLACEMENT)};
    std::vector<Hit> hits;
    UINT hover = 0;
    enum : UINT { image = 1000, chapter = 1100 };

    void refresh() { InvalidateRect(window, nullptr, FALSE); }
    void apply(State next) {
        try {
            const auto& s = state;
            if (next.replay != demo::offline()) demo::offline(next.replay);
            if (next.replay) {
                next.frame = 0;
                next.playing = false;
                next.count = 1;
            } else if (next.step < 3 && (s.replay || next.scene != s.scene ||
                                         gallery.images[0].frame.rgba.empty())) {
                next.count = demo::frameCount(next.scene);
                if (next.count <= 0) throw std::runtime_error("Invalid scene frame count");
            }
            if (next.step < 3 && (gallery.images[0].frame.rgba.empty() ||
                next.compare != s.compare || next.scene != s.scene || next.replay != s.replay ||
                next.frame != s.frame ||
                next.outline != s.outline || next.view != s.view || next.path != s.path)) {
                Gallery candidate;
                candidate.load(next);
                gallery = std::move(candidate);
                if (!s.replay && next.replay) {
                    live = s;
                    if (live.step >= 3) live.step = live.compare ? 2 : 1;
                    liveZoom = zoom;
                    liveX = centerX;
                    liveY = centerY;
                    zoom = false;
                } else if (s.replay && !next.replay) {
                    zoom = liveZoom;
                    centerX = liveX;
                    centerY = liveY;
                } else if (s.scene != next.scene) zoom = false;
            }
            if (next.step >= 3) report.load();
            state = next;
            error.clear();
        } catch (const std::exception& e) {
            if (demo::offline() != state.replay) demo::offline(state.replay);
            // 无设备时允许从证据页返回空预览，保留鼠标切换回放的入口。
            if (state.step >= 3 && next.step < 3 && gallery.images[0].frame.rgba.empty())
                state.step = 0;
            state.playing = false;
            error = wide(e.what());
        }
        refresh();
    }
    void toggleScreen() {
        fullscreen = !fullscreen;
        if (fullscreen) {
            MONITORINFO info{sizeof(MONITORINFO)};
            GetWindowPlacement(window, &placement);
            GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info);
            const auto& r = info.rcMonitor;
            SetWindowLongPtrW(window, GWL_STYLE, WS_POPUP | WS_VISIBLE);
            SetWindowPos(window, nullptr, r.left, r.top, r.right-r.left, r.bottom-r.top,
                         SWP_NOZORDER | SWP_FRAMECHANGED);
        } else {
            SetWindowLongPtrW(window, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
            SetWindowPlacement(window, &placement);
            SetWindowPos(window, nullptr, 0, 0, 0, 0, SWP_NOZORDER | SWP_NOSIZE | SWP_NOMOVE | SWP_FRAMECHANGED);
        }
    }
    void key(UINT k) {
        auto n = state;
        if (k == VK_F11) { toggleScreen(); return; }
        if (k == 'I') { details = !details; refresh(); return; }
        if (k == VK_ESCAPE) {
            if (!error.empty()) error.clear();
            else if (details) details = false;
            else if (n.step >= 3) { n.step = n.step == 4 ? 3 : n.compare ? 2 : 1; apply(n); }
            else if (zoom) zoom = false;
            else if (n.compare) { n.compare = false; n.step = 1; apply(n); }
            else if (fullscreen) toggleScreen();
            refresh();
            return;
        }
        if (n.step >= 3 && (k == 'T' || k == 'G' || k == 'P' || k == 'N' || k >= 2000)) {
            if (k >= 2000) {
                report.point = k-2000;
                n.step = 4;
            } else {
                report.cycle(k);
                if (k != 'N') n.step = 3;
            }
            apply(n);
            return;
        }
        if (k == VK_LEFT || k == VK_RIGHT)
            k = chapter + std::clamp(n.step + (k == VK_RIGHT ? 1 : -1), 0, 4);
        if (k == 'R') k = chapter + (n.step >= 3 ? (n.compare ? 2 : 1) : 3);
        if (k == 'D') k = chapter + (n.compare ? 1 : 2);
        if (k >= chapter && k < chapter + 5) {
            n.step = int(k - chapter);
            n.playing = n.step == 0;
            if (n.step < 3) {
                n.compare = n.step == 2;
                n.view = 0;
            }
        } else {
            if (n.step >= 3) n.step = n.compare ? 2 : 1;
            switch (k) {
            case 'F':
                if (n.scene == "fox") n.scene = "helmet";
                else if (n.scene == "helmet" && !n.replay && demo::hasPrivate()) n.scene = "private";
                else n.scene = "fox";
                n.frame = 0;
                break;
            case 'L':
                if (n.replay) { n = live; break; }
                n.replay = true;
                if (n.scene == "private") n.scene = "fox";
                n.frame = 0;
                n.playing = false;
                break;
            case VK_OEM_COMMA: case VK_OEM_PERIOD: case 'K':
                if (n.replay) return;
                n.playing = false;
                if (k == 'K') {
                    // Fox Run 的固定书签与 scene_pack.py 导出的场景清单一致。
                    const std::array<int,4> marks = n.scene == "fox"
                        ? std::array<int,4>{0,8,16,26}
                        : std::array<int,4>{0,n.count/3,n.count*2/3,n.count};
                    auto mark = std::upper_bound(marks.begin(),marks.end(),n.frame);
                    n.frame = mark != marks.end() && *mark < n.count ? *mark : 0;
                } else {
                    n.frame = (n.frame + (k == VK_OEM_COMMA ? n.count - 1 : 1)) % n.count;
                }
                break;
            case VK_HOME: zoom = false; n.frame = 0; n.playing = false; break;
            case VK_SPACE:
                if (n.replay) return;
                n.compare = false;
                if (n.step == 2) n.step = 1;
                n.playing = !n.playing;
                break;
            case '1': case '2': case '3':
                n.path = int(k - '1'); n.playing = false; n.compare = false;
                if (n.step == 2) n.step = 1;
                break;
            case 'O':
                n.outline = !n.outline; n.view = 0;
                if (!n.compare) n.step = 1;
                break;
            case 'V':
                n.compare = false; n.step = 1;
                n.view = (n.view + 1) % 5;
                break;
            case 'Z':
                zoom = !zoom; centerX = .5f; centerY = .5f; n.playing = false;
                break;
            default: return;
            }
        }
        apply(n);
    }
    void mouse(int x, int y, bool click) {
        const float u = (x - dx) / scale, v = (y - dy) / scale;
        UINT action = 0;
        for (auto it = hits.rbegin(); it != hits.rend(); ++it) {
            const auto& h = *it;
            if (!h.box.Contains(u, v)) continue;
            if (details && h.key != 'I') break;
            action = h.key;
            if (action == image && click) {
                centerX = std::clamp((u - h.box.X) / h.box.Width, .125f, .875f);
                centerY = std::clamp((v - h.box.Y) / h.box.Height, .125f, .875f);
                zoom = !zoom;
                state.playing = false;
                refresh();
            }
            break;
        }
        if (action != hover) { hover = action; refresh(); }
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(action ? 32649 : 32512)));
        if (click && action != image && action) key(action);
    }
    void draw(Graphics& g);
    void paint(HDC target=nullptr) {
        PAINTSTRUCT ps{};
        auto dc = target ? target : BeginPaint(window, &ps);
        RECT r{};
        GetClientRect(window, &r);
        if (r.right > 0 && r.bottom > 0) {
            scale = std::min(float(r.right) / W, float(r.bottom) / H);
            dx = (r.right - W * scale) * .5f;
            dy = (r.bottom - H * scale) * .5f;
            Bitmap buffer(r.right, r.bottom, PixelFormat32bppRGB);
            {
                Graphics g(&buffer);
                g.Clear(Color(ground));
                g.TranslateTransform(dx, dy);
                g.ScaleTransform(scale, scale);
                g.SetSmoothingMode(SmoothingModeAntiAlias);
                g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
                hits.clear();
                draw(g);
            }
            Graphics(dc).DrawImage(&buffer, 0, 0);
        }
        if (!target) EndPaint(window, &ps);
    }
};

struct Canvas {
    Graphics& g;
    App& app;
    void box(float x, float y, float w, float h, DWORD color, float r = 0) {
        SolidBrush fill{Color(color)};
        if (!r) { g.FillRectangle(&fill, x, y, w, h); return; }
        GraphicsPath p;
        const float d = 2*r;
        p.AddArc(x,y,d,d,180,90);
        p.AddArc(x+w-d,y,d,d,270,90);
        p.AddArc(x+w-d,y+h-d,d,d,0,90);
        p.AddArc(x,y+h-d,d,d,90,90);
        p.CloseFigure();
        g.FillPath(&fill, &p);
    }
    void text(const wstring& s, float x, float y, float w, float h,
              float size = 18, DWORD color = ink, bool bold = false,
              StringAlignment align = StringAlignmentNear, bool wrap = false) {
        Font font(L"Microsoft YaHei UI", size, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
        SolidBrush fill{Color(color)};
        StringFormat fmt;
        fmt.SetAlignment(align);
        fmt.SetLineAlignment(StringAlignmentCenter);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        if (!wrap) fmt.SetFormatFlags(StringFormatFlagsNoWrap);
        g.DrawString(s.c_str(), -1, &font, RectF(x,y,w,h), &fmt, &fill);
    }
    void button(UINT key, const wstring& title, float x, float y, float w, float h, bool on = false) {
        const bool hot = key == app.hover;
        box(x,y,w,h,hot ? 0xff395786 : on ? active : 0xff222c3d,7);
        text(title,x,y,w,h,17,on ? 0xffc9e1ff : ink,on,StringAlignmentCenter);
        app.hits.push_back({{x,y,w,h},key});
    }
    void photo(Picture& pic, RectF rect, const wstring& label) {
        auto& f = pic.frame;
        if (f.rgba.empty()) return;
        Bitmap img(f.width,f.height,f.width*4,PixelFormat32bppRGB,f.rgba.data());
        const float w = float(f.width), h = float(f.height);
        g.SetInterpolationMode(app.zoom ? InterpolationModeNearestNeighbor : InterpolationModeBilinear);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        if (app.zoom) {
            g.DrawImage(&img,rect,w*(app.centerX-.125f),h*(app.centerY-.125f),w*.25f,h*.25f,UnitPixel);
        } else {
            g.DrawImage(&img,rect,0.f,0.f,w,h,UnitPixel);
        }
        g.SetPixelOffsetMode(PixelOffsetModeDefault);
        app.hits.push_back({rect,App::image});
        box(rect.X+14,rect.Y+14,166,34,0xdb0d111b,5);
        text(label,rect.X+14,rect.Y+14,166,34,16,ink,true,StringAlignmentCenter);
    }
};

wstring number(double v, int digits = 4) {
    std::wostringstream ss;
    ss << std::fixed << std::setprecision(digits) << v;
    return ss.str();
}

void chart(Canvas& c, Results& data, bool detail) {
    c.box(28,94,1384,630,panel,12);
    if (data.sets.empty()) {
        c.text(data.invalid ? L"记录缺失或摘要不符" : L"Flight Helmet   /   待采集",
               28,345,1384,68,32,ink,true,StringAlignmentCenter);
        c.text(data.invalid ? L"已停止显示。请重新审计并导出结果。" : L"暂无已核验的同负载记录",
               28,413,1384,48,20,muted,false,StringAlignmentCenter);
        return;
    }
    auto& s = data.sets[data.selected];
    auto& p = s.points[data.point];
    Bitmap img(s.scene == L"过程球体" ? L"results/sphere.png" :
               s.group == L"A" || s.group == L"AB" ? L"results/A.png" : L"results/C.png");
    c.g.DrawImage(&img,46,108,152,86);
    c.text(L"场景示意",46,194,152,26,14,muted,false,StringAlignmentCenter);
    c.text(s.scene+L"    /    "+s.device,216,110,906,45,25,ink,true);
    c.text(s.batch+L"    ·    "+s.size+L"    ·    "+s.group,216,156,906,45,19,muted);
    c.button('T',L"T   切换设备与批次",1154,112,234,46);
    c.button('G',L"G   切换尺寸与组别",1154,168,234,46);
    c.box(52,227,1336,1,edge);
    auto compare = s.baseline+L"   −   "+s.variant;
    c.text(compare,54,239,703,46,24,blue,true);
    c.button('P',L"P   切换对照",966,239,194,43);
    c.button('N',L"N   下一个配对点",1171,239,217,43);
    if (detail) {
        auto card = [&](float x, const Results::Run& r, const wstring& name) {
            c.box(x,302,656,316,ground,10);
            x += 18;
            c.text(name+L"   /   "+r.id,x,313,610,34,18,ink,true);
            c.text(number(r.mean,6)+L" ms    ·    "+r.count+L" 帧    ·    顺序 "+r.position,
                   x,353,610,41,22,gold,true);
            c.text(L"驱动 "+r.driver+L"    ·    区组 "+p.block,x,405,616,32,18,muted);
            c.text(r.before+L"   →   "+r.after,x,439,616,32,18,muted);
            c.text(L"前五帧  /  ms     "+r.frames,x,475,616,32,17);
            c.text(L"raw/   ·   SHA-256   ·   .json",x,514,616,30,16,blue,true);
            c.text(r.sha,x,548,616,49,15,ink,false,StringAlignmentNear,true);
        };
        card(52,p.a,s.baseline);
        card(732,p.b,s.variant);
        c.text(L"差值  "+number(p.delta(),6)+L" ms      相对基线  "+number(100*p.delta()/p.a.mean,2)
               +L"%      占 60 Hz 帧预算  "+number(p.delta()*6,2)+L"%",56,642,1040,54,22,ink,true);
        c.button(App::chapter+3,L"返回配对图",1171,642,217,48,true);
        return;
    }
    auto bounds = std::minmax_element(s.points.begin(),s.points.end(),
                    [](auto& a, auto& b){return a.delta()<b.delta();});
    auto low = bounds.first->delta(), high = bounds.second->delta();
    double extent = std::max({std::abs(low),std::abs(high),.001});
    c.text(L"GPU 时间差  /  ms",56,300,300,35,17,muted);
    c.text(L"每点为一个区组    ·    单击查看两次运行",371,300,535,35,17,muted,false,StringAlignmentFar);
    for (int i = -1; i <= 1; ++i) {
        const float y = 471.f - i*112;
        c.text(i ? number(i*extent) : L"0",45,y-18,90,36,16,i ? muted : ink,false,StringAlignmentFar);
        c.box(148,y,765,i ? 1.f : 2.f,i ? edge : blue);
    }
    const size_t start = data.point/10*10, count = std::min<size_t>(10,s.points.size()-start);
    for (size_t i = 0; i < count; ++i) {
        auto& item = s.points[start+i];
        float x = 148.f+(float(i)+.5f)*765/float(count);
        float y = 471.f-112.f*float(item.delta()/extent);
        bool on = start+i == data.point;
        UINT key = 2000+UINT(start+i);
        if (on || c.app.hover == key) c.box(x-15,y-15,30,30,active,15);
        c.box(x-8,y-8,16,16,on ? gold : blue,8);
        c.text(item.block,x-32,603,64,32,16,on ? gold : muted,true,StringAlignmentCenter);
        c.app.hits.push_back({{x-29,337,58,304},key});
    }
    c.text(L"区组",56,603,84,32,16,muted);
    c.box(966,302,422,324,ground,10);
    c.text(L"区组 "+p.block+L"    /    n = "+to_wstring(s.points.size()),986,321,381,38,19,muted,true);
    c.text(number(p.delta())+L" ms",986,364,381,59,36,gold,true);
    c.text(L"范围    "+number(low)+L" 至 "+number(high),986,438,381,42,18);
    c.text(L"参考漂移    "+s.drift,986,482,381,42,18);
    c.button(App::chapter+4,L"展开原始记录   →",986,551,381,50,true);
    c.text(s.scene == L"过程球体" ? L"历史球体负载，仅作漂移诊断。头盔测量独立分组。" :
           L"配对点比较同一批次和分辨率，仅适用于当前设备与负载。",
           54,650,1322,42,18,muted);
}

void App::draw(Graphics& g) {
    Canvas c{g,*this};
    const auto& s = state;
    const bool results = s.step >= 3;
    // 画布以逻辑像素布局。缩放只作用于呈现，差异始终在原始读回上计算。
    c.box(28,22,8,36,blue,4);
    c.box(41,30,8,28,0xff5279de,4);
    c.box(54,38,8,20,gold,4);
    c.text(L"AzureRender",74,15,205,48,28,ink,true);
    c.text(L"角色描边与渲染成本",288,20,235,42,21,muted);
    c.button('I',L"I   参数",538,21,94,40,details);
    c.text(results ? L"配对证据   /   离线浏览" :
           s.replay ? L"预录画面   /   固定帧 0" : wide(demo::gpu()),
           644,20,401,42,17,muted,false,StringAlignmentFar);
    const bool ready = !gallery.images[0].frame.rgba.empty();
    if (results) {
        c.box(1065,23,191,36,active,18);
        c.text(report.sets.empty() ? L"实验结果" : report.sets[report.selected].source,
               1065,23,191,36,17,ink,true,StringAlignmentCenter);
    } else {
        c.button('L',s.replay ? L"L   离线回放" : ready ? L"L   Vulkan 实时" : L"L   启用离线回放",
                 1065,21,191,40,s.replay);
    }
    c.button(VK_F11,fullscreen ? L"退出全屏  F11" : L"全屏  F11",1274,21,138,40);
    c.box(28,78,1384,1,edge);
    if (results) {
        chart(c,report,s.step == 4);
    } else {
        if (s.compare) {
            for (int i = 0; i < 4; ++i) {
                RectF rect(28.f + 564*(i%2),94.f + 318*(i/2),556,312.75f);
                c.photo(gallery.images[i],rect,i == 3 ? L"差异  /  RGBA" : names[i]);
            }
        } else if (ready) {
            c.photo(gallery.images[0],{28,94,1120,630},views[s.view]);
        } else {
            c.text(L"当前设备未能生成预览",28,320,1120,60,31,ink,true,StringAlignmentCenter);
            c.text(L"按 L 切换离线回放，或按 R 查看已有记录。",28,380,1120,48,20,muted,false,StringAlignmentCenter);
        }
        if (ready && !s.compare && (s.view == 2 || s.view == 4)) {
            c.box(46,166,246,233,0xe60d111b,9);
            c.text(L"内轮廓  /  五点采样",59,175,220,40,18,ink,true,StringAlignmentCenter);
            for (int i = -1; i <= 1; ++i)
                for (int j = -1; j <= 1; ++j)
                    c.box(153.f+37*i,262.f+37*j,32,32,!i && !j ? gold : !i || !j ? blue : edge,5);
            c.text(L"中心与上下左右四点比较\n法线和深度的变化",58,337,222,55,16,ink,false,StringAlignmentCenter,true);
        }
        if (zoom) {
            c.box(43,663,192,45,0xdb0d111b,7);
            c.text(L"4×   单击恢复全图",43,663,192,45,17,gold,true,StringAlignmentCenter);
        }
        c.box(1166,94,246,630,panel,12);
        c.button('F',s.scene == "fox" ? L"F    Fox  /  Run" :
                     s.scene == "helmet" ? L"F    Flight Helmet" : L"F    本机私有角色",1182,105,214,42,true);
        auto& f = gallery.images[0].frame;
        c.text(ready ? to_wstring(f.width)+L" × "+to_wstring(f.height)+L"  ·  帧 "+to_wstring(s.frame)
                     : L"预览不可用",1182,150,218,28,17,muted);
        if (s.replay) {
            c.text(L"静帧回放   /   本地捕获",1182,184,214,37,17,gold,true,StringAlignmentCenter);
            c.button('L',L"L   返回实时预览",1182,226,214,38);
        } else {
            c.button(VK_SPACE,s.playing ? L"空格    暂停" : L"空格    播放",1182,182,214,38,s.playing);
            c.button(VK_OEM_COMMA,L", 前帧",1182,226,62,38);
            c.button(VK_OEM_PERIOD,L". 后帧",1250,226,62,38);
            c.button('K',L"K 书签",1318,226,78,38);
        }
        c.button(VK_HOME,L"Home  复位",1182,270,115,38);
        c.button('Z',zoom ? L"Z  还原" : L"Z  放大",1305,270,91,38,zoom);
        c.text(s.view == 4 ? L"遮罩诊断   /   C" : s.outline ? L"画质组   /   C" : L"画质组   /   A",
               1182,318,214,31,16,muted,true);
        c.button('O',s.outline ? L"O    内轮廓  ·  开" : L"O    内轮廓  ·  关",1182,356,214,41,s.outline);
        c.button('V',L"V    切换中间图",1182,405,214,41,s.view != 0);
        c.text(L"渲染路径",1182,459,214,31,16,muted,true);
        if (s.compare) {
            c.text(L"三路径  /  逐像素核对",1182,496,214,34,18,ink,true);
            c.text(L"不同像素    "+to_wstring(gallery.different),1182,541,214,34,19,gold,true);
            c.text(L"最大通道差    "+to_wstring(gallery.maximum),1182,585,214,34,19,gold,true);
        } else {
            for (int i = 0; i < 3; ++i)
                c.button('1'+i,to_wstring(i+1)+L"    "+names[i],1182,497.f+i*48,214,40,ready && s.path==i);
        }
        c.button('D',s.compare ? L"D    返回单幅" : L"D    同帧比较",1182,656,214,48,s.compare);
    }
    c.box(28,748,1384,1,edge);
    for (int i = 0; i < 5; ++i) {
        const float x = 28.f+i*278;
        const bool current = s.step == i;
        c.box(x,746,270,4,current ? blue : edge);
        c.text(L"0"+to_wstring(i+1),x,760,47,46,18,current ? gold : muted,true);
        c.text(steps[i],x+47,760,210,46,21,current ? ink : muted,current);
        hits.push_back({{x,746,270,64},chapter + UINT(i)});
    }
    const wchar_t* prompt = hints[s.step];
    if (s.step == 0) {
        if (s.replay) prompt = L"F 切换公开场景，L 返回实时预览。离线回放不参与计时。";
        else if (s.scene == "fox") prompt = L"空格定格，单击腿部交叠处放大。K 切换书签，F 切换场景。";
        else if (s.scene == "private") prompt = L"本机私有资源，仅供授权展示。单击发束或衣领放大。";
    }
    c.text(prompt,28,822,862,48,19,ink);
    c.button('R',results ? L"R  返回" : L"R  结果",901,823,123,46,results);
    c.button(VK_LEFT,L"←   上一步",1036,823,156,46);
    c.button(VK_RIGHT,L"下一步   →",1204,823,208,46,true);
    if (details) {
        c.box(328,186,752,411,0xfa172338,16);
        c.text(L"预览参数   /   Esc 关闭",366,210,660,54,25,ink,true);
        c.button('I',L"关闭",946,215,96,40);
        c.text(L"固定条件",366,285,152,43,19,gold,true);
        c.text(L"单采样  ·  固定方向光  ·  三档明暗",527,285,506,43,20);
        c.text(L"画质 A",366,340,152,43,19,gold,true);
        c.text(L"基础色和法线深度用于当前像素的卡通着色。",527,340,506,43,20);
        c.text(L"画质 C",366,395,152,43,19,gold,true);
        c.text(L"再读取中心和四邻域的法线深度，绘制轮廓。",527,395,506,43,20);
        c.text(L"等价门槛",366,450,152,43,19,gold,true);
        c.text(L"三路径同帧 RGBA 逐通道相等，差异为零。",527,450,506,43,20);
        c.text(s.scene == "private" ? L"本机私有角色只供授权展示，未纳入公开包与性能统计。" :
               s.replay ? L"公开场景的第 0 帧离线捕获，仅用于展示，不参与性能统计。" :
               L"窗口缩放和读回仅用于展示，现场预览不参与性能统计。",
               366,515,660,40,18,muted);
    }
    if (!error.empty()) {
        c.box(50,543,1076,160,0xfa361e28,12);
        c.text(L"请求未完成    /    Esc 关闭",73,555,1024,41,20,gold,true);
        c.text(error,73,595,1024,96,18,ink,false,StringAlignmentNear,true);
    }
}

LRESULT CALLBACK message(HWND window, UINT id, WPARAM w, LPARAM l) {
    auto app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (id == WM_NCCREATE) {
        app = static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        app->window = window;
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(app));
    }
    if (app) {
        switch (id) {
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {820,550};
            return 0;
        case WM_TIMER:
            if (app->state.playing && !IsIconic(window)) {
                auto next = app->state;
                next.frame = (next.frame + 1) % next.count;
                app->apply(next);
            }
            return 0;
        case WM_KEYDOWN:
            if (!(l & (1L << 30))) app->key(UINT(w));
            return 0;
        case WM_LBUTTONDOWN:
        case WM_MOUSEMOVE:
            app->mouse(short(LOWORD(l)),short(HIWORD(l)),id == WM_LBUTTONDOWN);
            return 0;
        case WM_SIZE: app->refresh(); return 0;
        case WM_PRINTCLIENT: app->paint(reinterpret_cast<HDC>(w)); return 0;
        case WM_PAINT: app->paint(); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_DESTROY: KillTimer(window,1); PostQuitMessage(0); return 0;
        }
    }
    return DefWindowProcW(window,id,w,l);
}

int run(HINSTANCE instance, int show) {
    std::vector<wchar_t> path(32768);
    if (!GetModuleFileNameW(nullptr,path.data(),DWORD(path.size()))) return 1;
    std::filesystem::current_path(std::filesystem::path(path.data()).parent_path());
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = message;
    wc.lpszClassName = L"AzureThesisDemo";
    wc.hIcon = LoadIconW(nullptr,MAKEINTRESOURCEW(32512));
    if (!RegisterClassW(&wc)) return 1;
    RECT area{};
    SystemParametersInfoW(SPI_GETWORKAREA,0,&area,0);
    const int w = std::min(1456L,area.right-area.left-40);
    const int h = std::min(940L,area.bottom-area.top-40);
    App app;
    auto window = CreateWindowW(wc.lpszClassName,L"AzureThesisDemo  |  角色描边与渲染成本",
        WS_OVERLAPPEDWINDOW, (area.left+area.right-w)/2,(area.top+area.bottom-h)/2,
        w,h,nullptr,nullptr,instance,&app);
    if (!window) return 1;
    app.apply(app.state);
    ShowWindow(window,show);
    SetTimer(window,1,33,nullptr);
    MSG msg{};
    while (GetMessageW(&msg,nullptr,0,0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return int(msg.wParam);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDPIAware();
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token{};
    if (Gdiplus::GdiplusStartup(&token,&input,nullptr) != Gdiplus::Ok) return 1;
    int result = run(instance,show);
    Gdiplus::GdiplusShutdown(token);
    return result;
}
