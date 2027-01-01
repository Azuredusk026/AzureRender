#include "plugins/narrative/authoring/StorySourceFiles.hpp"
#include "editor/EditorContext.hpp"
#include "editor/commands/DocumentVersion.hpp"
#include "foundation/NativeFilePath.hpp"

#include <algorithm>
#include <fstream>
#ifdef _WIN32
#include <chrono>
#include <thread>
#endif
#include <set>
#include <stdexcept>
#include <utility>

namespace azurerender::story::source {
namespace {
namespace fs=std::filesystem;
struct Change {
    fs::path path, pending, recovery;
    Bytes before, after;
};

void stage(const fs::path& file, const std::string& text) {
    std::ofstream stream(file,std::ios::binary | std::ios::trunc);
    stream.exceptions(std::ios::failbit | std::ios::badbit);
    stream.write(text.data(),static_cast<std::streamsize>(text.size()));
    stream.close();
}

void checkCurrent(const fs::path& path, const Bytes& data) {
    const auto status=fs::symlink_status(path);
    if (!data && !fs::exists(status)) return;
    if (data && fs::is_regular_file(status) && fs::file_size(path)==data->size()) {
        std::ifstream stream(path,std::ios::binary);
        std::string text(data->size(),'\0');
        if (stream.read(text.data(),static_cast<std::streamsize>(text.size())) &&
            stream.peek()==std::ifstream::traits_type::eof() && !stream.bad() && text==*data) return;
    }
    throw std::runtime_error("Story path occupied or changed: "+path.filename().u8string());
}

// A short-lived Windows reader can deny delete sharing during a rename.
// Revalidate both names after every wait, including during recovery.
void moveChecked(const fs::path& source, const fs::path& target, const Bytes& from, const Bytes& to) {
#ifdef _WIN32
    for (const int delay : {4,8,16,24}) {
        std::error_code error;
        fs::rename(source,target,error);
        if (!error) return;
        if (error!=std::errc::permission_denied && error!=std::errc::device_or_resource_busy)
            throw fs::filesystem_error("Story rename",source,target,error);
        std::this_thread::sleep_for(std::chrono::milliseconds(delay));
        checkCurrent(source,from);
        checkCurrent(target,to);
    }
#else
    (void)from;
    (void)to;
#endif
    fs::rename(source,target);
}

void publish(const Change& edit) {
    checkCurrent(edit.path,edit.before);
    if (!edit.after) moveChecked(edit.path,edit.recovery,edit.before,{});
    else if (edit.before) moveChecked(edit.pending,edit.path,edit.after,edit.before);
    else {
        // A hard link publishes a complete new file without replacing an
        // existing name. Filesystems without links use exclusive copy.
        std::error_code error;
        fs::create_hard_link(edit.pending,edit.path,error);
        if (error) fs::copy_file(edit.pending,edit.path,fs::copy_options::none);
    }
}

void clean(const std::vector<Change>& edits) {
    std::error_code ignored;
    for (const auto& edit : edits) {
        fs::remove(edit.pending,ignored);
        fs::remove(edit.recovery,ignored);
    }
}
}

void publishNew(const fs::path& file, std::string bytes, const std::function<void()>& finish) {
    const auto path = nativeFilePath(file);
    const auto pending = path.parent_path()/(".story-"+newDocumentIdentity()+".tmp");
    const Change change{path,pending,{},nullptr,std::make_shared<const std::string>(std::move(bytes))};
    auto metadata = path;
    metadata += ".azmeta";
    checkCurrent(metadata,{});
    std::error_code ignored;
    bool published = false;
    try {
        stage(pending,*change.after);
        publish(change);
        published = true;
        fs::remove(pending,ignored);
        finish();
    } catch (...) {
        fs::remove(pending,ignored);
        if (published) {
            checkCurrent(path,change.after);
            fs::remove(path);
            fs::remove(metadata,ignored);
        }
        throw;
    }
}

// Stage all changed destinations, compare the complete source set again,
// then publish in dependency order. Undo uses this same path in reverse.
void replace(const EditorContext& context, const Files& expected, const Files& next, bool removingLayers) {
    if (!expected.table || !next.table || !expected.binding.sameRoot(next.binding))
        throw std::invalid_argument("Story binding changed");
    if (next.gameplay != expected.gameplay) throw std::invalid_argument("A story edit cannot replace gameplay bindings");
    if (next.stage != expected.stage) throw std::invalid_argument("A story edit cannot replace stage bindings");
    if (next.commands != expected.commands)
        throw std::invalid_argument("A story edit cannot replace the command catalog");
    const auto& from=expected.binding;
    const auto& to=next.binding;
    if (!from.modules.empty() && !to.modules.empty() && from.modules!=to.modules)
        throw std::invalid_argument("Reload to accept a different chapter list");
    std::vector<Change> changes;
    std::set<fs::path> destinations;
    const auto add=[&](const Module& file, const Bytes& oldData, const Bytes& newData) {
        if (oldData==newData || (oldData && newData && *oldData==*newData)) return;
        const auto& ref=file.reference;
        const auto mount=ref.substr(0,ref.find(":/"));
        if (!context.isProject() || mount=="engine" || !context.project().mounts.count(mount) ||
            context.project().resolve(ref)!=file.path || !destinations.insert(file.path).second)
            throw std::invalid_argument("Story writes require a unique project destination: "+ref);
        const auto target=nativeFilePath(file.path);
        checkCurrent(target,oldData);
        const auto temp=[&] { return target.parent_path()/(".story-"+newDocumentIdentity()+".tmp"); };
        changes.push_back({target,temp(),temp(),oldData,newData});
    };
    // A new cast member may refer to sprites created in this edit.
    // Publish sprites before their first use. On undo, drop the references
    // first. Only the already bound project-owned scene can be written.
    const Module scene{from.layersReference,from.layers};
    if (static_cast<bool>(expected.layers) != static_cast<bool>(next.layers))
        throw std::invalid_argument("The scene binding changed");
    if (!removingLayers) add(scene,expected.layers,next.layers);
    for (std::size_t i=0; i<to.modules.size(); ++i)
        add(to.modules[i],from.modules.empty()?nullptr:expected.modules.at(i),next.modules.at(i));
    add({from.reference,from.table},expected.table,next.table);
    add(from.manifest,expected.manifest,next.manifest);
    if (to.modules.empty())
        for (std::size_t i=0; i<from.modules.size(); ++i) add(from.modules[i],expected.modules.at(i),nullptr);

    if (removingLayers) add(scene,expected.layers,next.layers);
    std::size_t done=0;
    try {
        for (const auto& edit : changes) {
            if (edit.after) stage(edit.pending,*edit.after);
            if (edit.before && edit.after) stage(edit.recovery,*edit.before);
        }
        verify(context,expected);
        for (const auto& edit : changes) {
            publish(edit);
            ++done;
        }
        verify(context,next);
    } catch (...) {
        std::string conflict;
        while (done) {
            const auto& edit=changes[--done];
            try {
                checkCurrent(edit.path,edit.after);
                if (edit.before) moveChecked(edit.recovery,edit.path,edit.before,edit.after);
                else fs::remove(edit.path);
            } catch (const std::exception&) {
                conflict+=" "+edit.path.u8string();
            }
        }
        if (!conflict.empty())
            throw std::runtime_error("Concurrent edits during rollback. Preserved recovery files beside:"+conflict);
        clean(changes);
        throw;
    }
    clean(changes);
}
} // namespace azurerender::story::source
