// Error report contract: structured evidence, context and IDs, the local
// store across app runs (repeats merge, newest first, at most ten), retired
// delivery files are removed, Clear, and the GitHub issue link.
//
// argv[1] is a new scratch folder. The test runs the real reporter in child
// processes ("app runs") with LOCALAPPDATA pointed at that folder. Nothing is
// sent anywhere: RocketSwap no longer has a report service.
#include "app/DiagnosticReporting.h"
#include "app/ProjectLinks.h"
#include "backend/InstallCheck.h"
#include <miniz.h>
#include <windows.h>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <nlohmann/json.hpp>

namespace fs = std::filesystem;

namespace {
void Check(bool ok, const std::string& what) { if (!ok) throw std::runtime_error(what); }

const std::string kShell = "46a29e4415bf1dacb3eeb3a7e4de21bfd312dba01dc4bc6bd762acdb240888bc";
const std::string kMessage = "Profile Pictures and Instant Suite do not support this game version yet. [RS-P04]";

void Queue(const std::string& extra) {
    rs::app::QueueDiagnosticReport("Launch", kMessage, kMessage + "\nTechnical cause:\nstage=package_compatibility "
        "package=GFxShell_SF.upk observed_sha256=" + kShell + " " + extra + " where=C:\\Users\\someone\\Game");
}

// Waits for the background thread to finish preparing reports.
bool WaitFor(const std::function<bool(const std::vector<rs::app::SavedDiagnosticReport>&)>& done) {
    for (int i = 0; i < 1200; ++i) {
        if (done(rs::app::RecentDiagnosticReports())) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return false;
}

int Child(const std::string& phase) {
    using namespace rs::app;
    if (phase == "record") {
        // Providers as the app registers them; one key is not allowlisted and
        // one value carries a local path.
        SetDiagnosticContextProviders(
            [] { return DiagnosticContext{{"launcher", "steam"}, {"features", "profile_pictures,instant_suite"},
                                          {"recoveryPending", "NativeInventory"}, {"notAllowed", "dropped"},
                                          {"gameVersion", "C:\\Games\\rl"}}; },
            [] { return DiagnosticContext{{"installCheck", "mismatch"},
                                          {"installMismatches", "save-data/RocketSwap.SaveDataBridge.exe(size)"}}; });
        QueueDiagnosticReport("Menu appearance", "Menu not supported. [RS-H05]",
            "Menu not supported. [RS-H05]\nTechnical cause:\nDetected=" + kShell);
        const auto attempt = BeginDiagnosticAttempt();
        Queue("run=1");
        EndDiagnosticAttempt(attempt);
        return WaitFor([](const auto& reports) { return reports.size() == 2; }) ? 0 : 10;
    }
    if (phase == "repeat") {  // The same issue in a later run: merged, moved to the top.
        QueueDiagnosticReport("Menu appearance", "Menu not supported. [RS-H05]",
            "Menu not supported. [RS-H05]\nTechnical cause:\nDetected=" + kShell);
        return WaitFor([](const auto& reports) {
            return !reports.empty() && reports.front().occurrences == 2;
        }) ? 0 : 11;
    }
    if (phase == "many") {  // Only the ten newest distinct issues are kept.
        for (int i = 0; i < 14; ++i) Queue("run=many-" + std::to_string(i));
        return WaitFor([](const auto& reports) {
            return reports.size() == 10 && reports.front().json.find("run=many-13") != std::string::npos;
        }) ? 0 : 12;
    }
    if (phase == "clear") return ClearDiagnosticReports() && RecentDiagnosticReports().empty() ? 0 : 13;
    return 99;
}

int Run(const fs::path& exe, const fs::path& root, const std::string& phase) {
    SetEnvironmentVariableW(L"LOCALAPPDATA", root.c_str());
    std::wstring command = L"\"" + exe.wstring() + L"\" --phase " + std::wstring(phase.begin(), phase.end());
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    Check(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process),
          "child start");
    Check(WaitForSingleObject(process.hProcess, 120000) == WAIT_OBJECT_0, "child timeout: " + phase);
    DWORD code = 1; GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hThread); CloseHandle(process.hProcess);
    return static_cast<int>(code);
}

nlohmann::json ReadStore(const fs::path& root) {
    const auto path = root / L"RocketSwapRS" / L"error-reports.json";
    if (!fs::exists(path)) return nullptr;
    nlohmann::json value; std::ifstream(path, std::ios::binary) >> value; return value;
}

void WriteZip(const fs::path& path, const std::vector<std::pair<std::string, std::string>>& files) {
    mz_zip_archive zip{};
    Check(mz_zip_writer_init_file(&zip, path.string().c_str(), 0) != 0, "zip init");
    for (const auto& [name, bytes] : files)
        Check(mz_zip_writer_add_mem(&zip, name.c_str(), bytes.data(), bytes.size(), MZ_DEFAULT_COMPRESSION) != 0, "zip add");
    Check(mz_zip_writer_finalize_archive(&zip) != 0 && mz_zip_writer_end(&zip) != 0, "zip finish");
}

void InstallCheckContracts(const fs::path& root) {
    const auto tools = root / L"tools";
    fs::create_directories(tools / L"save-data");
    const auto write = [&](const char* name, const std::string& bytes) {
        std::ofstream(tools / fs::u8path(name), std::ios::binary) << bytes; };
    write("save-data/RocketSwap.SaveDataBridge.exe", "release helper");
    write("runtime.dll", "dll");
    write("swapper.exe", "abc");
    const auto archive = root / L"helpers.zip";
    // The archive's release file is not an installed helper and is not counted.
    WriteZip(archive, {{"save-data/RocketSwap.SaveDataBridge.exe", "release helper"}, {"runtime.dll", "dll"},
                       {"swapper.exe", "abc"}, {"repair-release.json", R"({"schema":1,"version":"2.6.3","buildId":""})"}});
    auto check = rs::backend::CheckInstalledHelpers(tools, archive);
    Check(check.result == "ok" && check.checked == 3 && check.mismatches.empty(), "matching install");

    // An old save helper (other size), a same-size executable with other bytes
    // and a file the update never copied.
    write("save-data/RocketSwap.SaveDataBridge.exe", "older release helper");
    write("swapper.exe", "xyz");
    WriteZip(archive, {{"save-data/RocketSwap.SaveDataBridge.exe", "release helper"}, {"runtime.dll", "dll"},
                       {"swapper.exe", "abc"}, {"native-avatar/RocketSwap.NativeAvatar.exe", "new"}});
    check = rs::backend::CheckInstalledHelpers(tools, archive);
    Check(check.result == "mismatch" && check.checked == 4 && check.mismatchCount == 3, "mixed install");
    Check(check.mismatches == std::vector<std::string>{"save-data/RocketSwap.SaveDataBridge.exe(size)", "swapper.exe(crc)",
                                                       "native-avatar/RocketSwap.NativeAvatar.exe(missing)"}, "mismatch list");
    Check(rs::backend::CheckInstalledHelpers(tools, root / L"absent.zip").result == "no_archive", "no archive");
    { std::ofstream(archive, std::ios::binary | std::ios::trunc) << "not a zip"; }
    Check(rs::backend::CheckInstalledHelpers(tools, archive).result == "error", "damaged archive");
}

void ParserContracts() {
    using rs::app::ParseDiagnosticEvidence;
    // Report 13 (2.6.2): key=value plus an embedded JSON object.
    const auto pending = ParseDiagnosticEvidence("installed_save_bridge_sha256_prefix=8fd4176b0197 operation=restore_inventory "
        "{\"detail\":\"FileNotFoundError\",\"outcome\":\"recovery_pending\",\"stage\":\"required_recovery_target\","
        "\"underlying\":{\"stage\":\"snapshot\",\"winerror\":null}}");
    const rs::app::DiagnosticEvidence expected{{"detail", "FileNotFoundError"}, {"outcome", "recovery_pending"},
        {"stage", "required_recovery_target"}, {"underlying_stage", "snapshot"},
        {"installed_save_bridge_sha256_prefix", "8fd4176b0197"}, {"operation", "restore_inventory"}};
    Check(pending == expected, "report 13 evidence");
    // Reports 14 and 17: a bare package name and an upper-case key with a hash.
    Check(ParseDiagnosticEvidence("it was preserved: ProjectX.upk") ==
          rs::app::DiagnosticEvidence{{"package", "ProjectX.upk"}}, "bare package");
    Check(ParseDiagnosticEvidence("required. Detected=" + kShell) ==
          rs::app::DiagnosticEvidence{{"detected", kShell}, {"observed_sha256", kShell}}, "detected hash");
    std::string many;
    for (int i = 0; i < 30; ++i) many += "key" + std::to_string(i) + "=v ";
    Check(ParseDiagnosticEvidence(many).size() == 16, "field limit");
    Check(ParseDiagnosticEvidence("long=" + std::string(500, 'x'))[0].second.size() == 120, "value limit");
    Check(ParseDiagnosticEvidence("=v 9bad=1 {not json} {\"open\": ").empty(), "malformed input");
    Check(rs::app::DiagnosticErrorCode("a [RS-I02] b [RS-S07]") == "RS-S07" &&
          rs::app::DiagnosticErrorCode("[RS-1]").empty(), "error code");

    // The report body: optional fields only when present; evidence is dropped
    // first when the body would exceed the 12 KiB the Worker accepts.
    rs::app::DiagnosticReportFields fields;
    fields.source = "Launch"; fields.message = kMessage; fields.reason = "Observed: x";
    fields.occurredAt = "2026-11-09T12:00:00Z"; fields.reasonCaptured = true;
    fields.evidence = {{"package", "GFxShell_SF.upk"}, {"where", "C:\\Users\\someone"}};
    auto body = nlohmann::json::parse(rs::app::BuildDiagnosticReportJson(fields));
    Check(body["errorCode"] == "RS-P04" && body["evidence"]["package"] == "GFxShell_SF.upk", "body fields");
    Check(body["evidence"]["where"] == "[local path withheld]", "evidence values are redacted");
    Check(!body.contains("reportId") && !body.contains("attemptId") && !body.contains("deliveryAttempt"), "absent ids");
    // Report 20: "session=underglow" once withheld the whole rest of the cause.
    // RocketSwap's own session names stay; token/session values are withheld
    // alone, and free-form secrets still lose the rest of the line.
    {
        auto copy = fields;
        copy.reason = "Observed: stage=restore session=underglow reason=FileNotFoundError errno=2 file=Startup.upk "
                      "token=0123456789abcdef0123456789abcdef installed_native_helper_sha256_prefix=b2fcd7af5fcc";
        const auto reason = nlohmann::json::parse(rs::app::BuildDiagnosticReportJson(copy))["technicalReason"].get<std::string>();
        Check(reason.find("session=underglow reason=FileNotFoundError errno=2 file=Startup.upk") != std::string::npos &&
              reason.find("installed_native_helper_sha256_prefix=b2fcd7af5fcc") != std::string::npos,
              "structured fields after session= are kept");
        Check(reason.find("0123456789abcdef") == std::string::npos && reason.find("token=") == std::string::npos,
              "a token value is withheld with its key");
        // Report 27: RocketSwap's recovery folder names are kept; other
        // mixed-case values are not.
        copy.reason = "stage=recovery_check package=GFxShell_SF.upk session=NativeAvatar recorded_original=5a636b321619 session=AbCdEfGh";
        const auto named = nlohmann::json::parse(rs::app::BuildDiagnosticReportJson(copy))["technicalReason"].get<std::string>();
        Check(named.find("session=NativeAvatar recorded_original=5a636b321619") != std::string::npos &&
              named.find("AbCdEfGh") == std::string::npos, "recovery session names kept, other mixed-case values withheld");
        copy.reason = "session=AbC.123/xyz reason=kept password: hunter2 still secret";
        const auto other = nlohmann::json::parse(rs::app::BuildDiagnosticReportJson(copy))["technicalReason"].get<std::string>();
        Check(other.find("AbC.123") == std::string::npos && other.find("reason=kept") != std::string::npos &&
              other.find("hunter2") == std::string::npos && other.find("still secret") == std::string::npos,
              "an opaque session value and free-form secrets are withheld");
    }
    fields.system = {{"storageDetails", std::string(12200, 's')}};
    body = nlohmann::json::parse(rs::app::BuildDiagnosticReportJson(fields));
    Check(!body.contains("evidence") && body.contains("technicalReason"), "oversized body drops evidence");
}

void IssueLinkContracts() {
    rs::app::SavedDiagnosticReport report;
    report.source = "Launch";
    report.message = kMessage;
    report.errorCode = "RS-P04";
    report.json = R"({"schema":2,"message":"short & sweet"})";
    bool included = false;
    const auto url = rs::app::DiagnosticIssueUrl(report, included);
    Check(included && url.rfind(std::string(ROCKETSWAP_ISSUES_URL) + "?title=", 0) == 0, "short report is in the link");
    Check(url.find("%5BRS-P04%5D%20Launch") != std::string::npos, "title carries the error code");
    Check(url.find("short%20%26%20sweet") != std::string::npos && url.find(' ') == std::string::npos, "body is encoded");
    report.json = std::string(9000, 'x');
    const auto longUrl = rs::app::DiagnosticIssueUrl(report, included);
    Check(!included && longUrl.size() < 7500 && longUrl.find("xxxx") == std::string::npos &&
          longUrl.find("clipboard") != std::string::npos, "long report goes through the clipboard");
}
}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--phase") return Child(argv[2]);
        Check(argc == 2, "usage: diagnostic-reporting-test <new scratch folder>");
        ParserContracts();
        IssueLinkContracts();

        const fs::path root = fs::absolute(argv[1]);
        Check(!fs::exists(root), "scratch folder must be new");
        const auto data = root / L"RocketSwapRS";
        fs::create_directories(data);
        InstallCheckContracts(root / L"install");
        // Files left by the Discord-delivery versions.
        for (const wchar_t* name : {L"diagnostic-consent.json", L"diagnostic-queue.json", L"diagnostic-history.json"})
            std::ofstream(data / name) << "{}";
        wchar_t self[MAX_PATH]{}; GetModuleFileNameW(nullptr, self, MAX_PATH);

        // 1. Two errors are prepared and saved, newest first, filtered.
        Check(Run(self, root, "record") == 0, "record run");
        for (const wchar_t* name : {L"diagnostic-consent.json", L"diagnostic-queue.json", L"diagnostic-history.json"})
            Check(!fs::exists(data / name), "retired delivery file removed");
        auto store = ReadStore(root);
        Check(store.is_object() && store["reports"].size() == 2, "two reports saved");
        Check(store.dump().find("someone") == std::string::npos, "no local path on disk");
        const auto launch = nlohmann::json::parse(store["reports"][0]["json"].get<std::string>());
        const auto menu = nlohmann::json::parse(store["reports"][1]["json"].get<std::string>());
        Check(store["reports"][0]["errorCode"] == "RS-P04" && store["reports"][1]["errorCode"] == "RS-H05", "newest first");
        Check(launch["schema"] == 2 && !launch.contains("consentVersion"), "schema without consent");
        Check(launch["technicalReason"].get<std::string>().rfind("Observed: stage=package_compatibility", 0) == 0, "reason");
        Check(launch["evidence"]["package"] == "GFxShell_SF.upk" && launch["evidence"]["observed_sha256"] == kShell &&
              launch["evidence"]["where"] == "[local path withheld]", "evidence");
        Check(launch["attemptId"].get<std::string>().size() == 16 && !menu.contains("attemptId"), "attempt ids");
        Check(launch["sessionId"] == menu["sessionId"] && launch["reportId"].get<std::string>().size() == 32, "run ids");
        const auto context = launch["context"];
        Check(context["launcher"] == "steam" && context["features"] == "profile_pictures,instant_suite" &&
              context["recoveryPending"] == "NativeInventory", "context at error");
        Check(context["recentErrors"] == "RS-H05/Menu appearance" && !menu["context"].contains("recentErrors"),
              "earlier errors");
        Check(context["installCheck"] == "mismatch" &&
              context["installMismatches"] == "save-data/RocketSwap.SaveDataBridge.exe(size)", "background context");
        Check(!context.contains("notAllowed") && context["gameVersion"] == "[local path withheld]", "context filtered");

        // 2. A later run repeats the menu error: one entry, counted twice, on top.
        Check(Run(self, root, "repeat") == 0, "repeat run");
        store = ReadStore(root);
        Check(store["reports"].size() == 2 && store["reports"][0]["errorCode"] == "RS-H05" &&
              store["reports"][0]["occurrences"] == 2, "repeat merged");

        // 3. Only the ten newest distinct issues are kept.
        Check(Run(self, root, "many") == 0, "many run");
        Check(ReadStore(root)["reports"].size() == 10, "ten kept");

        // 4. Clear deletes the store.
        Check(Run(self, root, "clear") == 0, "clear run");
        Check(ReadStore(root).is_null(), "store deleted");

        fs::remove_all(root);
        std::cout << "PASS: error reports keep evidence, context and IDs, stay on this PC, merge repeats and build GitHub issue links\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
