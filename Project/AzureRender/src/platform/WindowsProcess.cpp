#include "WindowsProcess.hpp"
#ifdef _WIN32
#include <algorithm>
#include <stdexcept>
#define NOMINMAX
#include <windows.h>

namespace azurerender {
namespace {
struct Handle {
    HANDLE value = nullptr;
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { close(); }
    void close() noexcept {
        if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
        value = nullptr;
    }
};

std::wstring quote(const std::wstring& text) {
    std::wstring result = L"\"";
    std::size_t slashes = 0;
    for (const auto c : text) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        result.append(c == L'"' ? 2 * slashes + 1 : slashes, L'\\');
        result += c;
        slashes = 0;
    }
    result.append(2 * slashes, L'\\');
    return result + L'"';
}

void pipe(Handle& read, Handle& write, Handle& parentEnd, SECURITY_ATTRIBUTES& security) {
    if (!CreatePipe(&read.value, &write.value, &security, 0) ||
        !SetHandleInformation(parentEnd.value, HANDLE_FLAG_INHERIT, 0))
        throw std::runtime_error("Process pipe creation failed");
}
} // namespace

struct WindowsProcess::State {
    Handle process, job, input, output;
};

WindowsProcess::WindowsProcess(const std::filesystem::path& executable, const std::vector<std::string>& arguments,
                               const std::filesystem::path& workingDirectory, Streams streams)
    : state_(std::make_unique<State>()) {
    auto& state = *state_;
    state.job.value = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!state.job.value ||
        !SetInformationJobObject(state.job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
        throw std::runtime_error("Process job creation failed");

    const bool duplex = streams == Streams::Duplex;
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle childInput, childOutput, nullDevice;
    nullDevice.value = CreateFileW(L"NUL", duplex ? GENERIC_WRITE : GENERIC_READ,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE, &security, OPEN_EXISTING, 0, nullptr);
    if (nullDevice.value == INVALID_HANDLE_VALUE) throw std::runtime_error("Process null device unavailable");
    pipe(state.output, childOutput, state.output, security);
    if (duplex) pipe(childInput, state.input, state.input, security);

    STARTUPINFOEXW startup{};
    auto& io = startup.StartupInfo;
    io.cb = sizeof(startup);
    io.dwFlags = STARTF_USESTDHANDLES;
    io.hStdInput = duplex ? childInput.value : nullDevice.value;
    io.hStdOutput = childOutput.value;
    io.hStdError = duplex ? nullDevice.value : childOutput.value;

    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    std::vector<unsigned char> storage(bytes);
    startup.lpAttributeList = reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &bytes))
        throw std::runtime_error("Process attributes unavailable");
    struct Guard {
        PPROC_THREAD_ATTRIBUTE_LIST list;
        ~Guard() { DeleteProcThreadAttributeList(list); }
    } guard{startup.lpAttributeList};
    HANDLE inherited[] = {io.hStdInput, io.hStdOutput, io.hStdError};
    const auto count = duplex ? 3u : 2u; // Merged stderr and stdout share one handle.
    if (!UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                   count * sizeof(HANDLE), nullptr, nullptr))
        throw std::runtime_error("Process handle selection failed");

    std::wstring command = quote(executable.native());
    for (const auto& argument : arguments)
        command += L" " + quote(std::filesystem::u8path(argument).native());
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(executable.is_absolute() ? executable.c_str() : nullptr, command.data(), nullptr, nullptr,
                        TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                        workingDirectory.empty() ? nullptr : workingDirectory.c_str(), &io, &info))
        throw std::runtime_error("Process creation failed");
    state.process.value = info.hProcess;
    Handle thread;
    thread.value = info.hThread;
    // A launcher can spawn a worker immediately. Establish ownership before it runs.
    if (!AssignProcessToJobObject(state.job.value, state.process.value)) {
        TerminateProcess(state.process.value, 1);
        exited(5000);
        throw std::runtime_error("Process job ownership failed");
    }
    if (ResumeThread(thread.value) == static_cast<DWORD>(-1)) throw std::runtime_error("Process start failed");
}

WindowsProcess::~WindowsProcess() = default;

std::size_t WindowsProcess::readAvailable(char* buffer, std::size_t capacity) {
    DWORD available = 0;
    const auto pipe = state_->output.value;
    if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) {
        if (GetLastError() == ERROR_BROKEN_PIPE) return 0;
        throw std::runtime_error("Process output pipe unavailable");
    }
    if (!available) return 0;
    DWORD read = 0;
    const auto bytes = static_cast<DWORD>(std::min<std::size_t>(available, capacity));
    if (!ReadFile(pipe, buffer, bytes, &read, nullptr)) throw std::runtime_error("Process read failed");
    return read;
}

void WindowsProcess::write(std::string_view bytes) {
    while (!bytes.empty()) {
        DWORD written = 0;
        const auto count = static_cast<DWORD>(std::min<std::size_t>(bytes.size(), 65536));
        if (!WriteFile(state_->input.value, bytes.data(), count, &written, nullptr) || !written)
            throw std::runtime_error("Process input pipe closed");
        bytes.remove_prefix(written);
    }
}

void WindowsProcess::closeInput() noexcept { state_->input.close(); }

bool WindowsProcess::exited(std::uint32_t waitMs) const noexcept {
    return WaitForSingleObject(state_->process.value, waitMs) == WAIT_OBJECT_0;
}

std::uint32_t WindowsProcess::exitCode() const {
    DWORD code = 1;
    if (!GetExitCodeProcess(state_->process.value, &code)) throw std::runtime_error("Process status unavailable");
    return code;
}

bool WindowsProcess::requestWindowClose() const noexcept {
    struct Request { HANDLE job; bool sent; } request{state_->job.value, false};
    EnumWindows([](HWND window, LPARAM context) -> BOOL {
        auto& owner = *reinterpret_cast<Request*>(context);
        if (GetWindow(window, GW_OWNER) || !IsWindowVisible(window)) return TRUE;
        DWORD pid = 0;
        if (!GetWindowThreadProcessId(window, &pid) || !pid) return TRUE;
        Handle process;
        process.value = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        BOOL member = FALSE;
        if (!process.value || !IsProcessInJob(process.value, owner.job, &member) || !member) return TRUE;
        DWORD current = 0;
        if (GetWindowThreadProcessId(window, &current) && current == pid && PostMessageW(window, WM_CLOSE, 0, 0))
            owner.sent = true;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&request));
    return request.sent;
}

void WindowsProcess::stop() noexcept {
    TerminateJobObject(state_->job.value, 1);
    exited(5000);
}
} // namespace azurerender
#endif
