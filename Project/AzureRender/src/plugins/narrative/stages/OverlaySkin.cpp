#include "OverlaySkin.hpp"
#include "runtime/GameUi.hpp"

#include <set>
#include <stdexcept>

namespace azurerender::narrative {

OverlaySkin::OverlaySkin(const nlohmann::json& config, Provider provider)
    : provider_(std::move(provider)), root_(config.at("root").get<std::string>()),
      speaker_(config.at("speaker").get<std::string>()), text_(config.at("text").get<std::string>()),
      advance_(config.at("advance").get<std::string>()), choices_(config.value("choices","")),
      row_(config.value("row","")) {
    std::set<std::string> ids;
    for (const auto& name : {root_,speaker_,text_,advance_})
        if (!gameplay::identifier(name) || !ids.insert(name).second)
            throw std::invalid_argument("Invalid or duplicated dialogue control " + name);
    if (!provider_) throw std::invalid_argument("Missing UI provider");
    if (!choices_.empty() || !row_.empty()) {
        if (!gameplay::identifier(choices_) || !gameplay::identifier(row_) ||
            !ids.insert(choices_).second || !ids.insert(row_).second)
            throw std::invalid_argument("Invalid option list or control");
    }
}

void OverlaySkin::show(const DialoguePage& page) {
    auto& ui = provider_();
    if (!page.options.empty() && choices_.empty())
        throw std::invalid_argument("This skin has no option list binding");
    ui.setVisible(root_,!page.waiting && !page.ended);
    if (page.waiting || page.ended) {
        initialized_ = false;
        options_.clear();
        return;
    }
    std::vector<std::string> ids;
    for (const auto* option : page.options) ids.push_back(option->id);
    if (!initialized_ || page.node != node_ || ids != options_) {
        ui.setText(speaker_,page.speaker);
        ui.setText(text_,page.text);
        ui.setVisible(advance_,ids.empty());
        if (!choices_.empty()) {
            ui.repeatRows(choices_,static_cast<unsigned>(ids.size()));
            ui.setVisible(choices_,!ids.empty());
            for (std::size_t i=0; i<ids.size(); ++i)
                ui.setText(row_+"-"+std::to_string(i+1),page.options[i]->text);
        }
        node_ = page.node;
        options_ = std::move(ids);
        initialized_ = true;
    }
}

std::string OverlaySkin::selected() const {
    if (choices_.empty()) return {};
    const auto index = provider_().selectedRow(choices_);
    return index && index<=options_.size() ? options_[index-1] : std::string{};
}
} // namespace azurerender::narrative
