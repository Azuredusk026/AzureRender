#include "AzureRenderApp.hpp"
#include "diagnostics/RuntimeDiagnostics.hpp"
#include "runtime/ProjectSettings.hpp"
void AzureRenderApp::initializeSettings() {
    using namespace azurerender;
    engineSettings_=applicationFrontend_->settingsRegistry();
    if(!engineSettings_){registerEngineSettings(kernel_.settings);engineSettings_=&kernel_.settings;}
    const auto load=[this](const std::string& path,SettingSource source,bool required) {
        if(path.empty())return;
        const auto result=engineSettings_->load(std::filesystem::u8path(path),source);
        if(!result.passed) {
            if(required)throw std::invalid_argument(result.diagnostic);
            RuntimeDiagnostics::instance().info("settings","User settings rejected: "+result.diagnostic);
        }
    };
    load(runOptions_.defaultSettingsFile,SettingSource::DefaultFile,true);
    const auto user=applicationFrontend_->userSettingsPath(runOptions_.settingsFile);
    load(user,SettingSource::UserFile,false);
    if(runOptions_.projectSettingsFile.empty()&&!runOptions_.projectFile.empty()){
        const auto result=loadProjectSettings(*engineSettings_,Project::load(std::filesystem::u8path(runOptions_.projectFile)));
        if(!result.passed)throw std::invalid_argument(result.diagnostic);
    }else load(runOptions_.projectSettingsFile,SettingSource::Project,true);
    const auto result=engineSettings_->replaceLayer(runOptions_.settingOverrides,SettingSource::CommandLine);
    if(!result.passed)throw std::invalid_argument(result.diagnostic);
    engineSettings_->start();
    applicationFrontend_->settingsStarted();
}
