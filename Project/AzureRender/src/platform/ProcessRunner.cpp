#include "ProcessRunner.hpp"
#include "WindowsProcess.hpp"
#include <chrono>
#include <stdexcept>

namespace azurerender {

ProcessResult runProcess(const ProcessRequest& request, const std::atomic<bool>& cancelled) {
    ProcessResult result;
    try {
        if (request.timeoutMs == 0 || request.timeoutMs > 300000 || request.outputBytes == 0 ||
            request.outputBytes > 8 * 1024 * 1024)
            throw std::invalid_argument("Invalid process budget");
        if (request.arguments.size() > 256) throw std::invalid_argument("Too many process arguments");
        std::size_t argumentBytes = 0;
        for (const auto& argument : request.arguments) {
            argumentBytes += argument.size();
            if (argument.find('\0') != std::string::npos) throw std::invalid_argument("Invalid process argument");
        }
        if (argumentBytes > 24000) throw std::invalid_argument("Process arguments exceed budget");
        if (cancelled) {
            result.cancelled = true;
            return result;
        }
#ifdef _WIN32
        if (!std::filesystem::is_regular_file(request.executable))
            throw std::runtime_error("Process executable unavailable");
        WindowsProcess process(std::filesystem::absolute(request.executable), request.arguments,
                               request.workingDirectory, WindowsProcess::Streams::MergedOutput);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(request.timeoutMs);
        bool exited = false;
        while (true) {
            if (cancelled || std::chrono::steady_clock::now() >= deadline) {
                result.cancelled = cancelled;
                result.timedOut = !result.cancelled;
                process.stop();
                break;
            }
            char buffer[4096];
            const auto bytes = process.readAvailable(buffer, sizeof(buffer));
            if (bytes) {
                if (bytes > request.outputBytes - result.output.size()) {
                    process.stop();
                    throw std::runtime_error("Process output exceeds budget");
                }
                result.output.append(buffer, bytes);
            } else if (exited) {
                result.exitCode = process.exitCode();
                result.passed = result.exitCode == 0;
                break;
            } else {
                // Always drain once more after exit, including a final short write.
                exited = process.exited(5);
            }
        }
        if (!result.passed)
            result.diagnostic = result.cancelled  ? "Process cancelled"
                                : result.timedOut ? "Process deadline exceeded"
                                                  : "Process failed";
#else
        result.diagnostic = "Controlled process execution is unavailable on this platform";
#endif
    } catch (const std::exception& error) {
        result.diagnostic = error.what();
    }
    return result;
}
} // namespace azurerender
