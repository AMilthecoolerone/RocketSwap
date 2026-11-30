#pragma once

#include <string>
#include <vector>

namespace rs::ui {

enum class LogLevel { Info, Warning, Error };

struct LogEntry {
    std::string time;
    LogLevel level = LogLevel::Info;
    std::string source;
    std::string message;
};

void Log(LogLevel level, const std::string& source, const std::string& message);
void LogDetailed(LogLevel level, const std::string& source, const std::string& message,
                 const std::string& technicalReason);
inline void LogInfo(const std::string& source, const std::string& message) { Log(LogLevel::Info, source, message); }
inline void LogWarning(const std::string& source, const std::string& message) { Log(LogLevel::Warning, source, message); }
inline void LogError(const std::string& source, const std::string& message) { Log(LogLevel::Error, source, message); }
inline void LogErrorDetailed(const std::string& source, const std::string& message,
                             const std::string& technicalReason) {
    LogDetailed(LogLevel::Error, source, message, technicalReason);
}
inline void LogWarningDetailed(const std::string& source, const std::string& message,
                               const std::string& technicalReason) {
    LogDetailed(LogLevel::Warning, source, message, technicalReason);
}
std::vector<LogEntry> ConsoleEntries();
void InitializeHelperErrors();
void PollHelperErrors();
using HelperDetailProvider = std::string(*)(int helperIndex);
void SetHelperDetailProvider(HelperDetailProvider provider);
std::string ConsoleText();
void ClearConsole();

}  // namespace rs::ui
