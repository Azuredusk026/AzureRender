#include "PreviewTextures.hpp"
#include <imgui_internal.h>
#if __has_include(<backends/imgui_impl_vulkan.h>)
#include <backends/imgui_impl_vulkan.h>
#else
#include <imgui_impl_vulkan.h>
#endif

namespace azurerender::material_graph {
namespace {
// A project switch can occur while the previous frame is still submitted.
// Keep only in-flight descriptors until that fence, never a plugin or session.
struct Retirement {
    std::function<nlohmann::json()> report;
    std::vector<VkDescriptorSet> descriptors;
    std::uint64_t fence = 0;
    ImGuiID tick{}, shutdown{};
    static void poll(ImGuiContext* context,ImGuiContextHook* hook) {
        auto* job = static_cast<Retirement*>(hook->UserData);
        if (hook->Type==ImGuiContextHookType_Shutdown) {
            // The renderer owns and has already destroyed the descriptor pool.
            delete job;
            return;
        }
        try {
            if (job->report().at("completedSubmission")<job->fence) return;
        } catch (...) { return; }
        for (auto slot:job->descriptors) ImGui_ImplVulkan_RemoveTexture(slot);
        ImGui::RemoveContextHook(context,job->tick);
        ImGui::RemoveContextHook(context,job->shutdown);
        delete job;
    }
};
}

ImTextureID PreviewTextures::sample(const DeveloperServices& api,std::uint64_t handle) {
    if (!handle || !api.image || !api.operation || !api.report || !ImGui::GetCurrentContext()) return {};
    const auto image = api.image(handle);
    if (!image.image) return {};
    if (context_!=ImGui::GetCurrentContext() || backend_!=ImGui::GetIO().BackendRendererUserData) {
        entries_.clear();
        context_=ImGui::GetCurrentContext();
        backend_=ImGui::GetIO().BackendRendererUserData;
    }
    report_=api.report;
    const auto status = api.operation("preview.inspect",{{"handle",handle}});
    auto& entry=entries_[handle];
    if (entry.descriptor && entry.image!=image.image) {
        if (entry.submission>status.at("completedSubmission")) return {};
        ImGui_ImplVulkan_RemoveTexture(entry.descriptor);
        entry={};
    }
    if (!entry.descriptor) {
        entry.image=image.image;
        entry.descriptor=ImGui_ImplVulkan_AddTexture(image.sampler,image.image,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    entry.submission=status.at("lastUseSubmission").get<std::uint64_t>();
    return static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(entry.descriptor));
}

void PreviewTextures::collect() {
    if (entries_.empty()) return;
    if (!context_ || ImGui::GetCurrentContext()!=context_ || ImGui::GetIO().BackendRendererUserData!=backend_) {
        entries_.clear();
        return;
    }
    const auto complete = report_().at("completedSubmission").get<std::uint64_t>();
    for (auto it=entries_.begin();it!=entries_.end();) {
        if (it->second.submission<=complete) {
            ImGui_ImplVulkan_RemoveTexture(it->second.descriptor);
            it=entries_.erase(it);
        } else ++it;
    }
}

PreviewTextures::~PreviewTextures() {
    try {
        collect();
        if (entries_.empty()) return;
        auto job=std::make_unique<Retirement>();
        job->report=std::move(report_);
        for (const auto& [id,entry]:entries_) {
            job->descriptors.push_back(entry.descriptor);
            job->fence=std::max(job->fence,entry.submission);
        }
        ImGuiContextHook hook;
        hook.UserData=job.get();
        hook.Callback=Retirement::poll;
        hook.Type=ImGuiContextHookType_NewFramePre;
        job->tick=ImGui::AddContextHook(context_,&hook);
        hook.Type=ImGuiContextHookType_Shutdown;
        job->shutdown=ImGui::AddContextHook(context_,&hook);
        job.release();
    } catch (...) {}
}
}
