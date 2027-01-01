#include "GraphFiles.hpp"
#ifdef _WIN32
#include "foundation/NativeFilePath.hpp"
#include <chrono>
#include <cstring>
#include <memory>
#include <new>
#include <thread>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace azurerender::material_graph::files {
#ifdef FILE_RENAME_FLAG_POSIX_SEMANTICS
namespace {
using FileHandle=std::unique_ptr<void,decltype(&CloseHandle)>;

// Windows' ordinary rename can reject a target even when every reader
// explicitly shared delete access. Accept only those readers, exclude writers
// and compare the bytes again through the same handles used for publication.
FileHandle verifiedHandle(const fs::path& file,const std::string& expected) {
    const auto raw=CreateFileW(nativeFilePath(file).c_str(),GENERIC_READ|DELETE,FILE_SHARE_READ|FILE_SHARE_DELETE,
                               nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    FileHandle handle(raw==INVALID_HANDLE_VALUE ? nullptr : raw,&CloseHandle);
    if (!handle) return handle;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(raw,&info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_READONLY|FILE_ATTRIBUTE_REPARSE_POINT)) ||
        info.nFileSizeHigh || info.nFileSizeLow!=expected.size()) return {nullptr,&CloseHandle};
    std::string bytes(expected.size(),'\0');
    DWORD count=0;
    if (!ReadFile(raw,bytes.data(),info.nFileSizeLow,&count,nullptr) || count!=info.nFileSizeLow || bytes!=expected)
        return {nullptr,&CloseHandle};
    return handle;
}

bool publishToSharedReaders(const fs::path& temp,const std::string& data,
                            const fs::path& file,const std::string& expected) {
    const auto target=verifiedHandle(file,expected);
    if (!target) return false;
    const auto source=verifiedHandle(temp,data);
    if (!source) return false;
    const auto path=nativeFilePath(file);
    const auto bytes=static_cast<DWORD>(path.native().size()*sizeof(wchar_t));
    const auto length=static_cast<DWORD>(sizeof(FILE_RENAME_INFO)+bytes);
    auto storage=std::make_unique<unsigned char[]>(length);
    auto* rename=new(storage.get()) FILE_RENAME_INFO{};
    rename->Flags=FILE_RENAME_FLAG_REPLACE_IF_EXISTS|FILE_RENAME_FLAG_POSIX_SEMANTICS;
    rename->FileNameLength=bytes;
    std::memcpy(rename->FileName,path.c_str(),bytes);
    return SetFileInformationByHandle(source.get(),FileRenameInfoEx,rename,length)!=FALSE;
}
}
#endif

void replace(const fs::path& file,const std::string& data,const std::string& expected) {
    auto temp = file;
    temp += "."+newDocumentIdentity()+".tmp";
    fs::create_directories(file.parent_path());
    try {
        std::ofstream out(temp,std::ios::binary);
        out.write(data.data(),static_cast<std::streamsize>(data.size()));
        out.close();
        if (!out) throw EditRejection("材质图文件写入失败。");
        if (expected.empty()) {
            std::error_code ec;
            fs::create_hard_link(temp,file,ec);
            if (ec) fs::copy_file(temp,file,fs::copy_options::none);
            fs::remove(temp,ec);
        } else {
            // Readers on Windows can briefly deny delete sharing. Never reuse
            // the old conflict check across a wait, even during rollback.
            check(file,expected);
#ifdef _WIN32
            for (const int delay : {4,8,16,32,64,96,128}) {
                std::error_code error;
                fs::rename(temp,file,error);
                if (!error) return;
                if (error!=std::errc::permission_denied && error!=std::errc::device_or_resource_busy)
                    throw fs::filesystem_error("Shader Graph rename",temp,file,error);
#ifdef FILE_RENAME_FLAG_POSIX_SEMANTICS
                if (publishToSharedReaders(temp,data,file,expected)) return;
#endif
                std::this_thread::sleep_for(std::chrono::milliseconds(delay));
                check(temp,data);
                check(file,expected);
            }
#endif
            fs::rename(temp,file);
        }
    } catch (...) {
        std::error_code ec;
        fs::remove(temp,ec);
        throw;
    }
}

} // namespace azurerender::material_graph::files
