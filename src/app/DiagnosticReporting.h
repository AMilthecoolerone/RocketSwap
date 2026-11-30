#pragma once

#include <functional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "app/DiagnosticEvidence.h"

namespace rs::app {

// Error reports never leave this PC on their own. Each logged error is
// prepared in the background and the newest ones are kept so the user can
// copy one or open it as a pre-filled GitHub issue.
void QueueDiagnosticReport(const std::string& source, const std::string& publicMessage,
                           const std::string& technicalReason = {});

struct SavedDiagnosticReport {
    std::string reportId;
    std::string fingerprint;   // Same issue, same fingerprint (repeats are merged).
    std::string occurredAt;    // UTC, ISO 8601, of the newest occurrence.
    std::string source;
    std::string message;
    std::string errorCode;     // "RS-X00", or empty.
    int occurrences = 1;
    std::string json;          // The filtered report, ready to copy.
};
// Newest first.
std::vector<SavedDiagnosticReport> RecentDiagnosticReports();
bool ClearDiagnosticReports();
// A GitHub "new issue" link for the report. includesReport is false when the
// report is too long for a link; the caller then copies it to the clipboard.
std::string DiagnosticIssueUrl(const SavedDiagnosticReport& report, bool& includesReport);

// Groups the reports raised during one launch (or other multi-step operation)
// under one random ID. End only clears the ID it began.
std::string BeginDiagnosticAttempt();
void EndDiagnosticAttempt(const std::string& attemptId);

// Context about the app and game at the time of an error. Only the keys in
// DiagnosticContextKeys() are kept; values are filtered like the cause text.
using DiagnosticContext = std::vector<std::pair<std::string, std::string>>;
struct DiagnosticContextKey { const char* name; size_t maximum; };
const std::vector<DiagnosticContextKey>& DiagnosticContextKeys();
// atError runs on the thread that logs the error and must be cheap and
// thread-safe. beforeSend runs once per report on the background thread that
// prepares it (file hashing belongs there).
void SetDiagnosticContextProviders(std::function<DiagnosticContext()> atError,
                                   std::function<DiagnosticContext()> beforeSend);

// The JSON body of one report (exposed for the contract test).
struct DiagnosticReportFields {
    std::string source;
    std::string message;
    std::string reason;
    std::string occurredAt;
    std::string reportId;
    std::string attemptId;
    std::string sessionId;
    DiagnosticEvidence evidence;
    DiagnosticContext context;
    bool reasonCaptured = false;
    int deliveryAttempt = 1;
    nlohmann::json system = nlohmann::json::object();
};
std::string BuildDiagnosticReportJson(const DiagnosticReportFields& fields);

}  // namespace rs::app
