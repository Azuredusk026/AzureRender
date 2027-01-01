#pragma once
#include "editor/commands/EditContracts.hpp"
#include <filesystem>
#include <fstream>

namespace azurerender::material_graph::files {
namespace fs = std::filesystem;
inline fs::path child(const fs::path& root,const fs::path& suffix) {
    const auto file = fs::weakly_canonical(root/suffix);
    const auto relative = file.lexically_relative(fs::canonical(root));
    if (relative.empty() || relative.is_absolute() || *relative.begin()==".." || file!=fs::canonical(root)/suffix)
        throw EditRejection("材质图文件应位于工程内的普通目录。");
    return file;
}

inline std::string read(const fs::path& file) {
    const auto size = fs::file_size(file);
    if (size>2*1024*1024) throw EditRejection("材质图文件超过 2 MiB。");
    std::string data(static_cast<std::size_t>(size),'\0');
    std::ifstream in(file,std::ios::binary);
    if (!in.read(data.data(),static_cast<std::streamsize>(size)) || in.peek()!=EOF)
        throw EditRejection("文件读取期间发生变化。");
    return data;
}

inline void check(const fs::path& file,const std::string& expected) {
    if (expected.empty() ? fs::exists(file) : (!fs::exists(file) || read(file)!=expected))
        throw EditRejection("检测到外部修改，已保留原文件。请重新打开 "+file.filename().u8string());
}

inline void replace(const fs::path& file,const std::string& data,bool createOnly=false) {
    auto temp = file;
    temp += "."+newDocumentIdentity()+".tmp";
    fs::create_directories(file.parent_path());
    try {
        std::ofstream out(temp,std::ios::binary);
        out.write(data.data(),static_cast<std::streamsize>(data.size()));
        out.close();
        if (!out) throw EditRejection("材质图文件写入失败。");
        if (createOnly) {
            std::error_code ec;
            fs::create_hard_link(temp,file,ec);
            if (ec) fs::copy_file(temp,file,fs::copy_options::none);
            fs::remove(temp,ec);
        } else fs::rename(temp,file);
    } catch (...) {
        std::error_code ec;
        fs::remove(temp,ec);
        throw;
    }
}

// Restore only our own version if the material transaction rejects the edit.
struct Replacement {
    const fs::path& file;
    std::string& previous;
    std::string data;
    bool applied = false;
    Replacement(const fs::path& path,std::string& old,std::string next)
        : file(path),previous(old),data(std::move(next)) {
        check(file,previous);
        if (previous!=data) { replace(file,data,previous.empty()); applied = true; }
    }
    void accept() noexcept { previous.swap(data); applied = false; }
    ~Replacement() {
        if (!applied) return;
        try {
            check(file,data);
            if (previous.empty()) fs::remove(file);
            else replace(file,previous);
        } catch (...) {} // An intervening external edit takes precedence.
    }
};
}
