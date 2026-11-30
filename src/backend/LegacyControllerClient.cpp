#include "backend/LegacyControllerClient.h"
#include "backend/ControllerHostProtocol.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <vector>

namespace rs::backend::detail {
namespace {
using Clock = std::chrono::steady_clock;
struct Child {
    HANDLE process{}, input{}, output{};
    ~Child() { Stop(); }
    void Stop() {
        if (input) { CloseHandle(input); input = nullptr; }
        if (process) {
            if (WaitForSingleObject(process, 0) != WAIT_OBJECT_0) TerminateProcess(process, 1);
            WaitForSingleObject(process, 100);
            CloseHandle(process); process = nullptr;
        }
        if (output) { CloseHandle(output); output = nullptr; }
    }
    bool Start(const std::filesystem::path& path, const std::wstring& arguments) {
        if (!path.is_absolute() || !std::filesystem::is_regular_file(path)) return false;
        SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
        HANDLE childInput{}, childOutput{};
        if (!CreatePipe(&childInput, &input, &security, 0)) return false;
        if (!CreatePipe(&output, &childOutput, &security, 0)) { CloseHandle(childInput); Stop(); return false; }
        SetHandleInformation(input, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(output, HANDLE_FLAG_INHERIT, 0);
        SIZE_T size{};
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<unsigned char> storage(size);
        auto* attributes = reinterpret_cast<PPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        bool initialized = InitializeProcThreadAttributeList(attributes, 1, 0, &size) != FALSE;
        std::array<HANDLE,2> handles{childInput, childOutput};
        bool ready = initialized && UpdateProcThreadAttribute(attributes, 0,
            PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(), sizeof(handles), nullptr, nullptr);
        STARTUPINFOEXW startup{}; startup.StartupInfo.cb = sizeof(startup);
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = childInput;
        startup.StartupInfo.hStdOutput = childOutput;
        startup.StartupInfo.hStdError = childOutput;
        startup.lpAttributeList = attributes;
        PROCESS_INFORMATION created{};
        std::wstring command = L"\"" + path.wstring() + L"\"";
        if (!arguments.empty()) command += L" " + arguments;
        bool started = ready && CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, TRUE,
            CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, path.parent_path().c_str(),
            &startup.StartupInfo, &created);
        if (initialized) DeleteProcThreadAttributeList(attributes);
        CloseHandle(childInput); CloseHandle(childOutput);
        if (!started) { Stop(); return false; }
        process = created.hProcess; CloseHandle(created.hThread);
        return true;
    }
};
}
LegacyControllerClient::LegacyControllerClient(std::filesystem::path helper, std::wstring arguments)
    : helper_(std::move(helper)), arguments_(std::move(arguments)) {}
LegacyControllerClient::~LegacyControllerClient() {
    { std::lock_guard lock(mutex_); stopping_ = true; wake_.notify_all(); }
    if (worker_.joinable()) worker_.join();
}
bool LegacyControllerClient::Stopping() { std::lock_guard lock(mutex_); return stopping_; }
ControllerSample LegacyControllerClient::Read() {
    std::lock_guard lock(mutex_);
    requestedAt_ = Clock::now(); requested_ = true;
    if (!worker_.joinable()) worker_ = std::thread(&LegacyControllerClient::Run, this);
    wake_.notify_all();
    if (observed_ == Clock::time_point{} || Clock::now() - observed_ > std::chrono::milliseconds(100)) return {};
    return sample_;
}
void LegacyControllerClient::Run() {
    Child child;
    unsigned failures = 0;
    auto retry = Clock::time_point{};
    auto lastRead = Clock::time_point{};
    auto clear = [&] { std::lock_guard lock(mutex_); sample_ = {}; observed_ = {}; };
    try {
        for (;;) {
            {
                std::unique_lock lock(mutex_);
                wake_.wait_for(lock, std::chrono::milliseconds(100), [&] { return stopping_ || requested_; });
                if (stopping_) break;
                if (!requested_) {
                    if (child.process && Clock::now() - requestedAt_ > std::chrono::seconds(2)) {
                        lock.unlock(); child.Stop(); clear();
                    }
                    continue;
                }
                if (Clock::now() < retry || Clock::now() - lastRead < std::chrono::milliseconds(8)) {
                    auto due = std::max(retry, lastRead + std::chrono::milliseconds(8));
                    wake_.wait_until(lock, due, [&] { return stopping_; });
                    if (stopping_) break;
                }
                // A request may have stopped while retry backoff was running.
                // Do not relaunch a driver helper after the consumer went idle.
                if (Clock::now() - requestedAt_ > std::chrono::milliseconds(250)) {
                    requested_ = false; continue;
                }
                requested_ = false;
            }
            const bool starting = !child.process;
            if (starting && !child.Start(helper_, arguments_)) {
                clear();
                retry = Clock::now() + std::chrono::milliseconds(500u << std::min(failures++, 4u));
                continue;
            }
            bool ok = WaitForSingleObject(child.process, 0) == WAIT_TIMEOUT;
            const unsigned char command = 1; DWORD transferred{};
            if (ok) ok = WriteFile(child.input, &command, 1, &transferred, nullptr) && transferred == 1;
            ControllerFrame frame{};
            // Driver discovery can be slower on the first request. It still
            // runs off the UI thread and cancellation remains immediate.
            const auto deadline = Clock::now() + std::chrono::milliseconds(starting ? 1500 : 200);
            while (ok) {
                DWORD available{};
                if (!PeekNamedPipe(child.output, nullptr, 0, nullptr, &available, nullptr)) { ok = false; break; }
                if (available >= sizeof(frame)) {
                    ok = ReadFile(child.output, &frame, sizeof(frame), &transferred, nullptr) &&
                        transferred == sizeof(frame) && ValidControllerFrame(frame);
                    break;
                }
                if (Stopping() || Clock::now() >= deadline || WaitForSingleObject(child.process, 0) != WAIT_TIMEOUT) {
                    ok = false; break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            lastRead = Clock::now();
            if (!ok) {
                child.Stop(); clear();
                retry = Clock::now() + std::chrono::milliseconds(500u << std::min(failures++, 4u));
                continue;
            }
            ControllerSample next; next.connected = frame.connected != 0;
            for (unsigned bit = 0; bit < 32; ++bit) if (frame.buttons & (1u << bit)) next.buttons.push_back(0x400 + bit);
            for (int button : {1,2,4,8}) if (frame.dpad & button) next.buttons.push_back(button);
            { std::lock_guard lock(mutex_); sample_ = std::move(next); observed_ = Clock::now(); }
            failures = 0; retry = {};
        }
    } catch (...) { clear(); }
}
}
