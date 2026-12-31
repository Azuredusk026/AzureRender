#pragma once
#include "UnityImportJob.hpp"
#include "editor/documents/EditorTaskService.hpp"
#include "extensions/EditorExtensions.hpp"

namespace azurerender {
class EditorSession;

namespace unity_import {
class Wizard final {
public:
    enum class Step { Source, Preview, Options, Running, Result };
    Json scan(std::string path);
    Json compile(const Json&);
    void cancel(const std::string& task = {});
    void poll();
    Json status(bool details = false) const;
    bool busy() const { return job_ != nullptr; }
    std::deque<std::string> log() const { return job_ ? job_->log() : log_; }
    float progress() const { return job_ ? job_->progress() : progress_; }

    Step step = Step::Source;
    std::string source, scene, target, profiles, runtime, error, project;
    int workers = 1;
    bool strict = false, preserve = false;
    Json inventory, summary;
private:
    Json start(const Json&);
    std::unique_ptr<ImportJob> job_;
    EditorTaskService tasks_{[this](const auto&, const auto& message) { error = message; }};
    std::string id_, phase_, state_ = "idle";
    std::deque<std::string> log_;
    float progress_ = 0;
};

std::unique_ptr<IEditorPanel> makePanel(EditorSession&, Wizard&);
}
}
