#include "DirectorPreview.hpp"
#include "plugins/narrative/NarrativeDocument.hpp"
#include "plugins/narrative/panels/StoryLabels.hpp"
#include "plugins/narrative/stages/StoryAsset.hpp"
#include "plugins/narrative/stages/StoryDirectorPlayback.hpp"
#include "editor/EditorSession.hpp"
#include "editor/plugins/EditorPluginContext.hpp"
#include "runtime/GameRuntime.hpp"
#include "runtime/LevelSession.hpp"
#include "runtime/StoryDirector.hpp"
#include "ui/Containers.hpp"
#include "ui/ThemeTokens.hpp"
#include "ui/UiScopes.hpp"
#include "ui/Widgets.hpp"
#include <algorithm>
#include <imgui.h>

namespace azurerender::narrative {
namespace {
using Json = nlohmann::json;

StoryDirectorPlayback* playback(EditorSession& session) {
    if (!session.playing() || session.simulating() || !session.game() || !session.levels()) return nullptr;
    auto& services = session.game()->services();
    if (auto* running = services.find<StoryDirectorPlayback>()) return running;
    if (!session.runtime()->world().findComponentArray<game::StoryDirector>()) return nullptr;
    auto& service = services.mount<StoryDirectorPlayback>(session.levels()->assets());
    if (service.active() || !service.error().empty()) {
        session.workspace().setVisible("viewport",true);
        session.workspace().requestPanelFocus("viewport");
    }
    return &service;
}

void drawDialogue(EditorSession& session, const EditorViewportCanvas& canvas) {
    auto* service = playback(session);
    if (!service || canvas.sampling) return;
    const auto* player = service->active();
    if ((!player || player->request()) && service->error().empty()) return;
    const auto& image = canvas.image;
    const float margin = 10.F * canvas.ui.dpi;
    if (image[2] <= 4 * margin || image[3] <= 4 * margin) return;
    const auto choices = player ? player->options() : std::vector<const Choice*>{};
    const float width = std::min(image[2] - margin * 2, 46 * ImGui::GetFontSize());
    const float wrap = std::max(1.F,width - 4 * margin);
    const auto& text = player ? player->current().text : service->error();
    const float caption = ImGui::CalcTextSize(text.c_str(),nullptr,false,wrap).y;
    const auto rows = static_cast<float>(std::max<std::size_t>(choices.size(),1));
    const float content = 3 * margin + ImGui::GetTextLineHeightWithSpacing() + caption +
                          ImGui::GetFrameHeightWithSpacing()*rows;
    const float height = std::min(content,std::min(image[3] - margin * 2,std::max(12*margin,image[3]*.45F)));
    ImGui::SetCursorScreenPos({image[0]+(image[2]-width)*.5F,image[1]+image[3]-height-margin});
    const auto& colors = ui::ThemeTokens::dark();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{1.5F*margin,margin});
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding,6.F*canvas.ui.dpi);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, colors.surface);
    {
        ui::ChildScope box("##story-dialogue",{width,height},ImGuiChildFlags_Borders);
        if (box && player && !player->request()) {
            const auto& line = player->current();
            if (!line.speaker.empty()) ImGui::TextColored(colors.accent,"%s",line.speaker.c_str());
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted(line.text.c_str());
            ImGui::PopTextWrapPos();
            const bool running=session.runtime()->state()==RuntimeLifecycle::State::Running;
            const auto* wait=running ? story::label("Wait for the current action to finish.","請等候目前動作完成。")
                                     : story::label("Resume Play to continue.","請恢復播放以繼續。");
            ui::ScopedDisabled disabled(!running || !player->canAdvance(),wait);
            std::optional<std::string> input;
            if (choices.empty() && !line.ending && !line.next && line.cues.empty()) {
                ImGui::TextWrapped("%s",story::label("No available choices. Check the branch conditions.",
                                                    "沒有可用的選項，請檢查分支條件。"));
            } else if (choices.empty()) {
                const auto* action=line.ending ? story::label("Finish","結束") : story::label("Next","下一句");
                const float button=std::max(ui::buttonWidth(action),7.F*ImGui::GetFontSize());
                ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.F,ImGui::GetContentRegionAvail().x-button));
                const auto* help=line.ending ? story::label("End this story preview.","結束這段故事預覽。")
                                             : story::label("Continue to the next line.","繼續下一句對話。");
                if (ui::button(action,{ui::ButtonVariant::Primary,false,false,help,{button,0}}))
                    input = "";
                canvas.ui.observe("story.play.next");
            } else {
                for (const auto* choice : choices) {
                    ImGui::PushID(choice->id.c_str());
                    if (ui::button(choice->text.c_str(),{ui::ButtonVariant::Default,false,false,
                        story::label("Continue along this branch.","沿此分支繼續。"),{-1,0}})) input = choice->id;
                    canvas.ui.observe("story.play.choice."+choice->id);
                    ImGui::PopID();
                }
            }
            if (input) {
                ImGui::SetScrollY(0);
                service->advance(*input);
            }
        } else if (box) {
            ImGui::TextWrapped("%s",service->error().c_str());
        }
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}
} // namespace

void playDirectorFrom(EditorSession& session, const std::string& node, double seconds) {
    auto& asset = source(session);
    if (asset.pendingRoutes()) throw std::invalid_argument("Connect the remaining outputs before playing.");
    StoryDirectorPlayback::Preview preview{story::compileAsset(asset.document()),asset.asset(),asset.director(),node,seconds};
    preview.program->entry(node);
    if (session.playing() || !session.execute(EditorCommand::Play))
        throw std::invalid_argument(session.lastError().empty() ? "Stop the current preview first." : session.lastError());
    try {
        session.game()->services().mount<StoryDirectorPlayback>(session.levels()->assets(),std::move(preview));
        session.workspace().setVisible("viewport",true);
        session.workspace().requestPanelFocus("viewport");
    } catch (...) {
        static_cast<void>(session.execute(EditorCommand::Stop));
        throw;
    }
}

void registerDirectorPreview(EditorPluginContext& context) {
    // End-of-frame is also dispatched while the viewport and Story Graph are
    // hidden. Stop destroys the game's services along with its runtime world.
    auto& session = context.session;
    context.views.endFrame.add("story-director",[&session] { playback(session); });
    context.overlays.addCanvas("story-director",[&session](const EditorViewportCanvas& canvas) {
        drawDialogue(session,canvas);
    });
    context.views.observations.add("storyPlayback",[&session] {
        if (auto* game=session.game())
            if (auto* service=game->services().find<StoryDirectorPlayback>()) return service->status();
        return Json{{"playing",false},{"instances",Json::array()},{"error",""}};
    });
}
} // namespace azurerender::narrative
