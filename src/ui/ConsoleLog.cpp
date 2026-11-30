#include "ui/ConsoleLog.h"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <sstream>
#include <mutex>
#include <algorithm>
#include <atomic>
#include <windows.h>
#include "ui/PublicError.h"
#include "app/DiagnosticReporting.h"

namespace rs::ui {
namespace {
std::vector<LogEntry> entries;
std::mutex entriesMutex;
std::atomic<HelperDetailProvider> helperDetailProvider{nullptr};
struct HelperErrors {
    const wchar_t* names[5] = {L"Local\\RocketSwapRS.Error.Titles", L"Local\\RocketSwapRS.Error.Name",
        L"Local\\RocketSwapRS.Error.Rank", L"Local\\RocketSwapRS.Error.Tracker", L"Local\\RocketSwapRS.Error.Banner"};
    const char* sources[5] = {"Items and titles", "Name customization", "Rank display", "Tracker", "Menu appearance"};
    HANDLE events[5]{};
    HelperErrors() { for (int i=0;i<5;++i) events[i]=CreateEventW(nullptr,FALSE,FALSE,names[i]); }
    ~HelperErrors() { for (auto event:events) if(event) CloseHandle(event); }
};
HelperErrors& Helpers() { static HelperErrors value; return value; }
}

void InitializeHelperErrors() { (void)Helpers(); }
void SetHelperDetailProvider(HelperDetailProvider provider) { helperDetailProvider.store(provider); }
void PollHelperErrors() {
    auto& helpers=Helpers();
    for(int i=0;i<5;++i) if(helpers.events[i] && WaitForSingleObject(helpers.events[i],0)==WAIT_OBJECT_0) {
        std::string message = "This feature could not complete an operation. Retry it; if the issue continues, report this error code. [RS-H0" + std::to_string(i+1) + "]";
        const auto provider = helperDetailProvider.load();
        const std::string detail = provider ? provider(i) : std::string{};
        if (i == 0 && detail.find("Local TLS handshake failed:") != std::string::npos)
            message = LocalTlsMessage(detail);
        if (detail.empty()) LogError(helpers.sources[i], message);
        else LogErrorDetailed(helpers.sources[i], message, detail);
    }
}

void Log(LogLevel level, const std::string& source, const std::string& message) {
    // Technical details removed from the console can still be useful to the
    // reporter. A public message alone does not establish a captured cause.
    const std::string safeMessage = PublicError(message);
    const bool generic = message.empty() || message == "Not available" ||
        message.find("This feature could not complete an operation") != std::string::npos;
    const bool hasDiagnosticDetail = level != LogLevel::Info && !generic && message != safeMessage;
    LogDetailed(level, source, safeMessage,
                hasDiagnosticDetail ? message : std::string{});
}

void LogDetailed(LogLevel level, const std::string& source, const std::string& message,
                 const std::string& technicalReason) {
    const std::string safeMessage = PublicError(message);
    if (level == LogLevel::Info && safeMessage != message) return;
    {
        std::lock_guard<std::mutex> lock(entriesMutex);
        if (entries.empty() || entries.back().source != source || entries.back().message != safeMessage) {
            const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
            std::tm local{}; localtime_s(&local, &now);
            char time[16]{}; std::strftime(time, sizeof(time), "%H:%M:%S", &local);
            entries.push_back({time, level, PublicError(source)==source ? source : "Application", safeMessage});
            if (entries.size() > 1000) entries.erase(entries.begin(), entries.begin() + 200);
        }
    }
    if (level == LogLevel::Error ||
        (level == LogLevel::Warning && safeMessage.find("[RS-") != std::string::npos))
        app::QueueDiagnosticReport(source, safeMessage, technicalReason);
}

std::vector<LogEntry> ConsoleEntries() { std::lock_guard<std::mutex> lock(entriesMutex); return entries; }

std::string ConsoleText() {
    std::ostringstream text;
    for (const LogEntry& entry : ConsoleEntries()) {
        const char* level = entry.level == LogLevel::Error
                                ? "ERROR"
                                : entry.level == LogLevel::Warning ? "WARNING" : "INFO";
        text << '[' << entry.time << "] [" << level << "] [" << entry.source << "] "
             << entry.message << '\n';
    }
    return text.str();
}

void ClearConsole() { std::lock_guard<std::mutex> lock(entriesMutex); entries.clear(); }
}  // namespace rs::ui
