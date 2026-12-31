#pragma once
#include <nlohmann/json.hpp>
#include <atomic>
#include <deque>
#include <filesystem>
#include <future>
#include <mutex>
#include <string>
#include <vector>

namespace azurerender::unity_import {
using Json = nlohmann::json;

// One child job, including clip workers. Only finish() may publish the private
// staging directory. The editor thread owns finish, cancellation and teardown.
class ImportJob final {
public:
    ImportJob(const std::filesystem::path& source, const Json& options);
    ~ImportJob();
    float progress() const { return fraction_.load(); }
    bool ready() const;
    void cancel() { cancelled_ = true; }
    Json finish();
    std::deque<std::string> log() const;
private:
    Json run(const std::vector<std::string>& arguments);
    void record(std::string message);
    void cleanup() noexcept;
    std::filesystem::path staging_, destination_;
    std::atomic<bool> cancelled_{false};
    std::atomic<float> fraction_{0};
    mutable std::mutex mutex_;
    std::deque<std::string> log_;
    std::future<Json> result_;
};
}
