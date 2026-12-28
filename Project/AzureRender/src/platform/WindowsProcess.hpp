#pragma once
#ifdef _WIN32
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace azurerender {

// The owner handles one byte stream. A monitor may call stop() while a write blocks.
// Destruction closes the job and all remaining descendants. Join the monitor first.
class WindowsProcess {
public:
    enum class Streams { MergedOutput, Duplex };
    WindowsProcess(const std::filesystem::path& executable, const std::vector<std::string>& arguments,
                   const std::filesystem::path& workingDirectory, Streams streams);
    ~WindowsProcess();

    std::size_t readAvailable(char* buffer, std::size_t capacity);
    void write(std::string_view bytes);
    void closeInput() noexcept;
    bool exited(std::uint32_t waitMs) const noexcept;
    std::uint32_t exitCode() const;
    // Ask top-level windows in this child job to close. No focus change or forced exit.
    bool requestWindowClose() const noexcept;
    void stop() noexcept;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace azurerender
#endif
