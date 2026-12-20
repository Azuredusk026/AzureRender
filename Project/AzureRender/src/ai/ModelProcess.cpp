#include "ModelClient.hpp"
#include "platform/WindowsProcess.hpp"
#include <atomic>
#include <chrono>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace azurerender {
namespace {
using Clock = std::chrono::steady_clock;
std::shared_future<ModelResponse> failure(std::string message) {
    std::promise<ModelResponse> result;
    result.set_value({false, {}, std::move(message), {}});
    return result.get_future().share();
}
#ifdef _WIN32
class ModelSession {
public:
    ModelSession(const ModelProcessOptions& options, Clock::time_point deadline,
                 const std::atomic<bool>& cancelled)
        : process_(options.executable, options.arguments, options.workingDirectory,
                   WindowsProcess::Streams::Duplex),
          deadline_(deadline), cancelled_(cancelled), monitor_([this] {
              // A launcher can exit while its descendants still hold a blocked pipe.
              while (!finished_) {
                  if (cancelled_ || Clock::now() >= deadline_) {
                      process_.stop();
                      return;
                  }
                  std::this_thread::sleep_for(std::chrono::milliseconds(5));
              }
          }) {}

    ~ModelSession() {
        finished_ = true;
        monitor_.join();
        process_.closeInput();
        if (!process_.exited(100)) process_.stop();
    }

    ModelResponse run(const ModelRequest& request) {
        send(1, "initialize", {{"protocolVersion", 1}});
        validateModelHandshake(nlohmann::json::parse(line()), 1);
        send(2, "llm.chat",
             {{"runId", request.runId},
              {"prompt", request.prompt},
              {"schema", request.schema},
              {"history", request.history},
              {"profile", request.profile},
              {"timeoutMs", request.timeoutMs}});
        ModelFrameDecoder decoder(2, request.runId);
        try {
            for (;;) {
                if (auto response = decoder.accept(line())) {
                    if (!cancelled_) send(4, "shutdown", nlohmann::json::object());
                    return std::move(*response);
                }
            }
        } catch (...) {
            if (cancelled_) {
                try {
                    send(3, "run.cancel", {{"runId", request.runId}});
                } catch (const std::exception&) {
                    // The monitor may already have closed the other end of the pipe.
                }
            }
            throw;
        }
    }

private:
    void send(unsigned id, const char* method, const nlohmann::json& params) {
        const nlohmann::json frame = {{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", params}};
        const auto bytes = frame.dump() + "\n";
        if (bytes.size() > 8 * 1024 * 1024) throw std::invalid_argument("Model output frame exceeds budget");
        process_.write(bytes);
    }

    std::string line() {
        bool exited = false;
        for (;;) {
            if (cancelled_) throw std::runtime_error("Cancelled: Model request cancelled");
            if (Clock::now() >= deadline_) throw std::runtime_error("Timeout: Model request deadline exceeded");
            const auto newline = buffer_.find('\n');
            if (newline != std::string::npos) {
                auto result = buffer_.substr(0, newline);
                buffer_.erase(0, newline + 1);
                return result;
            }
            char bytes[65536];
            if (const auto read = process_.readAvailable(bytes, sizeof(bytes))) {
                buffer_.append(bytes, read);
                if (buffer_.size() > 8 * 1024 * 1024) throw std::runtime_error("Model input frame exceeds budget");
            } else if (exited) {
                throw std::runtime_error("Model process exited before its response");
            } else {
                exited = process_.exited(5);
            }
        }
    }

    WindowsProcess process_;
    const Clock::time_point deadline_;
    const std::atomic<bool>& cancelled_;
    std::string buffer_;
    std::atomic<bool> finished_{false};
    std::thread monitor_;
};
#endif
} // namespace

struct ModelProcess::State {
    ModelProcessOptions options;
    std::mutex mutex;
    std::atomic<bool> busy{false}, cancelled{false};
    std::string runId;
    std::thread worker;
};

ModelProcess::ModelProcess(ModelProcessOptions options) : state_(std::make_unique<State>()) {
    state_->options = std::move(options);
}

ModelProcess::~ModelProcess() {
    state_->cancelled = true;
    if (state_->worker.joinable()) state_->worker.join();
}

std::shared_future<ModelResponse> ModelProcess::request(const ModelRequest& request) {
    try {
        validateModelRequest(request);
    } catch (const std::exception& error) {
        return failure(error.what());
    }
    std::lock_guard<std::mutex> guard(state_->mutex);
    if (state_->busy) return failure("Model transport already owns a request");
    if (state_->worker.joinable()) state_->worker.join();
    std::promise<ModelResponse> promise;
    auto future = promise.get_future().share();
    state_->cancelled = false;
    state_->runId = request.runId;
    auto execute = [this, request, promise = std::move(promise)]() mutable {
        ModelResponse response;
        const auto deadline = Clock::now() + std::chrono::milliseconds(request.timeoutMs);
        try {
#ifdef _WIN32
            if (state_->cancelled) throw std::runtime_error("Cancelled: Model request cancelled");
            response = ModelSession(state_->options, deadline, state_->cancelled).run(request);
#else
            response.diagnostic = "Optional model process requires Windows";
#endif
        } catch (const std::exception& error) {
            response.passed = false;
            response.diagnostic = state_->cancelled          ? "Cancelled: Model request cancelled"
                                  : Clock::now() >= deadline ? "Timeout: Model request deadline exceeded"
                                                             : error.what();
        }
        state_->busy = false;
        promise.set_value(std::move(response));
    };
    state_->busy = true;
    try {
        state_->worker = std::thread(std::move(execute));
    } catch (const std::exception& error) {
        state_->busy = false;
        return failure(error.what());
    }
    return future;
}

void ModelProcess::cancel(const std::string& runId) {
    std::lock_guard<std::mutex> guard(state_->mutex);
    if (state_->busy && state_->runId == runId) state_->cancelled = true;
}
} // namespace azurerender
