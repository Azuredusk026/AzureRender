// Off-screen use only. Android hwvulkan.h arm64 module and device ABI.
#include "Benchmark.hpp"
#include <android/asset_manager_jni.h>
#include <dlfcn.h>
#include <fstream>
#include <stdexcept>
#include <jni.h>
#include <memory>
#include <string>
#include <vector>

int qualifyMain(int, char**);
namespace {
struct Module {
    uint64_t tagAndVersion;
    const char *id, *name, *author;
    struct Methods { int (*open)(Module*, const char*, void**); } *methods;
};
struct Hal {
    uint64_t common[15];
    PFN_vkEnumerateInstanceExtensionProperties extensions;
    PFN_vkCreateInstance create;
    PFN_vkGetInstanceProcAddr get;
};

void openTurnip() {
    void* handle = dlopen("libtu.so", RTLD_NOW | RTLD_LOCAL);
    if (!handle) throw std::runtime_error(dlerror());
    auto module = static_cast<Module*>(dlsym(handle, "HMI"));
    void* raw = nullptr;
    if (!module || !module->methods || module->methods->open(module, "vk0", &raw)
        || !raw || !static_cast<Hal*>(raw)->get)
        throw std::runtime_error("Turnip HAL open failure");
    vkGetInstanceProcAddr = static_cast<Hal*>(raw)->get;
}

void execute(AAssetManager* assets, const std::filesystem::path& dir) {
    std::string name;
    std::ifstream request(dir / "running");
    request >> name;
    openTurnip();
    if (name == "qualification") {
        std::string file = (dir / "cap.json").string();
        char command[] = "qualification", flag[] = "--attempt-local-read";
        char* argv[] = {command, file.data(), flag};
        if (qualifyMain(3, argv)) throw std::runtime_error("qualification failed");
        return;
    }
    thesis::Options o;
    o.gpu = "Turnip Adreno (TM) 750";
    o.output = o.shaders = dir;
    o.path = name;
    if (!(request >> o.width >> o.complexity >> o.warmup >> o.frames)
        || (o.width != 1920 && o.width != 2560)
        || (o.complexity != "low" && o.complexity != "high")
        || o.warmup > 300 || o.frames > 1000 || !o.frames)
        throw std::runtime_error("invalid job");
    o.height = o.width * 9 / 16;
    std::unique_ptr<AAssetDir, decltype(&AAssetDir_close)> files(
        AAssetManager_openDir(assets, ""), AAssetDir_close);
    if (!files) throw std::runtime_error("missing shaders");
    while (auto f = AAssetDir_getNextFileName(files.get())) {
        std::unique_ptr<AAsset, decltype(&AAsset_close)> asset(
            AAssetManager_open(assets, f, AASSET_MODE_BUFFER), AAsset_close);
        if (!asset || !AAsset_getBuffer(asset.get())) throw std::runtime_error("invalid shader");
        std::ofstream out(dir / f, std::ios::binary);
        out.write(static_cast<const char*>(AAsset_getBuffer(asset.get())), AAsset_getLength(asset.get()));
        if (!out) throw std::runtime_error("shader write failed");
    }
    thesis::Benchmark benchmark(o);
    benchmark.run();
}
}
extern "C" JNIEXPORT jstring JNICALL Java_org_azure_thesislocal_Study_execute(
        JNIEnv* env, jclass, jobject assets, jstring path) {
    auto value = env->GetStringUTFChars(path, nullptr);
    if (!value) return nullptr;
    std::string root(value);
    env->ReleaseStringUTFChars(path, value);
    try { execute(AAssetManager_fromJava(env, assets), root); }
    catch (const std::exception& e) { return env->NewStringUTF(e.what()); }
    return env->NewStringUTF("OK");
}
