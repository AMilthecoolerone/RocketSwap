#include "app/DiagnosticReporting.h"
#include "app/DiagnosticEvidence.h"
#include "app/GameLog.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdint>
#include <deque>
#include <iomanip>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <regex>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <windows.h>
#include <bcrypt.h>
#include <dxgi1_2.h>
#include <oleauto.h>
#include <wbemidl.h>
#include <nlohmann/json.hpp>

#include "app/ProjectLinks.h"

#ifndef ROCKETSWAP_DISPLAY_VERSION
#define ROCKETSWAP_DISPLAY_VERSION "0.0.0"
#endif

namespace rs::app {
namespace {
constexpr size_t kMaximumQueued = 16;
constexpr size_t kMaximumSaved = 10;
// GitHub rejects much longer new-issue links; longer reports go via the clipboard.
constexpr size_t kMaximumIssueUrl = 7500;

std::string Redact(std::string value, size_t limit);

std::filesystem::path DataFolder() {
    wchar_t local[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    return length > 0 && length < MAX_PATH
        ? std::filesystem::path(local) / L"RocketSwapRS" : std::filesystem::path();
}

std::filesystem::path SavedReportsPath() {
    const auto folder = DataFolder();
    return folder.empty() ? std::filesystem::path() : folder / L"error-reports.json";
}

std::int64_t UnixTimeNow() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string NormalizeIssuePart(const std::string& value) {
    std::string normalized;
    normalized.reserve(value.size());
    bool spacing = false;
    for (unsigned char ch : value) {
        if (std::isspace(ch)) {
            spacing = !normalized.empty();
            continue;
        }
        if (spacing) normalized.push_back(' ');
        spacing = false;
        normalized.push_back(static_cast<char>(std::tolower(ch)));
    }
    while (!normalized.empty() && normalized.back() == ' ') normalized.pop_back();
    return normalized;
}

std::string Sha256Hex(const std::string& value) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    DWORD objectSize = 0, resultSize = 0, hashSize = 0;
    std::vector<unsigned char> object;
    std::array<unsigned char, 32> digest{};
    auto close = [&] {
        if (hash) BCryptDestroyHash(hash);
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
    };
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0 ||
        BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<PUCHAR>(&objectSize), sizeof(objectSize), &resultSize, 0) < 0 ||
        BCryptGetProperty(algorithm, BCRYPT_HASH_LENGTH,
            reinterpret_cast<PUCHAR>(&hashSize), sizeof(hashSize), &resultSize, 0) < 0 ||
        hashSize != digest.size()) {
        close();
        return {};
    }
    object.resize(objectSize);
    if (BCryptCreateHash(algorithm, &hash, object.data(), objectSize, nullptr, 0, 0) < 0 ||
        (!value.empty() && BCryptHashData(hash,
            reinterpret_cast<PUCHAR>(const_cast<char*>(value.data())),
            static_cast<ULONG>(value.size()), 0) < 0) ||
        BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0) {
        close();
        return {};
    }
    close();
    static constexpr char hex[] = "0123456789abcdef";
    std::string output;
    output.reserve(digest.size() * 2);
    for (const unsigned char byte : digest) {
        output.push_back(hex[byte >> 4]);
        output.push_back(hex[byte & 0x0f]);
    }
    return output;
}

std::string IssueFingerprint(const std::string& source, const std::string& message,
                             const std::string& reason) {
    const std::string material = NormalizeIssuePart(Redact(source, 80)) + "\n" +
        NormalizeIssuePart(Redact(message, 700)) + "\n" +
        NormalizeIssuePart(Redact(reason, 700));
    return Sha256Hex(material);
}

std::string Utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.c_str(),
        static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0) return {};
    std::string result(static_cast<size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                        result.data(), length, nullptr, nullptr);
    return result;
}

std::string RegistryString(HKEY root, const wchar_t* key, const wchar_t* value) {
    wchar_t buffer[256]{};
    DWORD bytes = sizeof(buffer);
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, buffer, &bytes) != ERROR_SUCCESS)
        return {};
    return Utf8(buffer);
}

DWORD RegistryDword(HKEY root, const wchar_t* key, const wchar_t* value) {
    DWORD result = 0;
    DWORD bytes = sizeof(result);
    return RegGetValueW(root, key, value, RRF_RT_REG_DWORD, nullptr, &result, &bytes) == ERROR_SUCCESS
        ? result : 0;
}

std::string Redact(std::string value, size_t limit = 700) {
    // Do not transmit paths, URLs, account identifiers, or arbitrary credential
    // material from helper exception text. Structured stage/error data remains.
    // Free-form secrets can contain spaces, so withhold the rest of the line.
    static const std::regex credential(R"((bearer\s+|(?:authorization|password|secret|cookie)\s*[:=])[^\r\n]*)",
                                       std::regex::icase);
    // A token or session value is one word. Withhold only that key and value,
    // so RocketSwap's own fields after it (reason=, helper fingerprints) remain.
    static const std::regex tokenField(R"(\b(token|session)\s*[:=]\s*(\S+))", std::regex::icase);
    // RocketSwap's structured session names (session=underglow, session=avatar),
    // plus its recovery folders, which helpers report by name (report 27:
    // session=NativeAvatar was withheld). Any other mixed-case value stays withheld.
    static const std::regex sessionName(
        R"([a-z][a-z_-]{0,23}|Native(Avatar|Underglow|Ping|Inventory))");
    static const std::regex url(R"(https?://\S+)", std::regex::icase);
    static const std::regex path(R"(([A-Za-z]:\\|\\\\)[^\r\n]*)");
    static const std::regex email(R"([^\s@]+@[^\s@]+\.[^\s@]+)");
    static const std::regex longNumber(R"(\b[0-9]{15,25}\b)");
    value = std::regex_replace(value, credential, "[credential details withheld]");
    {
        std::string kept;
        auto last = value.cbegin();
        for (std::sregex_iterator it(value.begin(), value.end(), tokenField), end; it != end; ++it) {
            const auto& match = *it;
            kept.append(last, match[0].first);
            const bool structured = _stricmp(match.str(1).c_str(), "session") == 0 &&
                                    std::regex_match(match.str(2), sessionName);
            kept += structured ? match.str(0) : std::string("[credential details withheld]");
            last = match[0].second;
        }
        kept.append(last, value.cend());
        value = std::move(kept);
    }
    value = std::regex_replace(value, url, "[URL withheld]");
    value = std::regex_replace(value, path, "[local path withheld]");
    value = std::regex_replace(value, email, "[email withheld]");
    value = std::regex_replace(value, longNumber, "[account ID withheld]");
    for (char& ch : value) if (ch == '\r' || ch == '\n' || ch == '\t') ch = ' ';
    if (value.size() > limit) value.resize(limit);
    return value;
}

std::string VariantText(const VARIANT& source) {
    if (source.vt == VT_EMPTY || source.vt == VT_NULL) return {};
    if (source.vt == VT_BSTR) return Utf8(source.bstrVal ? source.bstrVal : L"");
    VARIANT converted{};
    VariantInit(&converted);
    if (FAILED(VariantChangeType(&converted, const_cast<VARIANT*>(&source), 0, VT_BSTR))) return {};
    const std::string result = Utf8(converted.bstrVal ? converted.bstrVal : L"");
    VariantClear(&converted);
    return result;
}

using WmiRow = std::map<std::wstring, std::string>;

class WmiReader {
public:
    WmiReader() {
        initialized_ = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(initialized_) && initialized_ != RPC_E_CHANGED_MODE) return;
        IWbemLocator* locator = nullptr;
        if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_IWbemLocator, reinterpret_cast<void**>(&locator)))) return;
        BSTR name = SysAllocString(L"ROOT\\CIMV2");
        const HRESULT connected = locator->ConnectServer(name, nullptr, nullptr, nullptr, 0,
                                                          nullptr, nullptr, &services_);
        SysFreeString(name);
        locator->Release();
        if (FAILED(connected) || !services_) return;
        if (FAILED(CoSetProxyBlanket(services_, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                                     RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE,
                                     nullptr, EOAC_NONE))) {
            services_->Release();
            services_ = nullptr;
        }
    }

    ~WmiReader() {
        if (services_) services_->Release();
        if (initialized_ == S_OK || initialized_ == S_FALSE) CoUninitialize();
    }

    std::vector<WmiRow> Query(const wchar_t* query,
                              std::initializer_list<const wchar_t*> properties) const {
        std::vector<WmiRow> rows;
        if (!services_) return rows;
        BSTR language = SysAllocString(L"WQL");
        BSTR statement = SysAllocString(query);
        IEnumWbemClassObject* enumerator = nullptr;
        const HRESULT started = services_->ExecQuery(language, statement,
            WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &enumerator);
        SysFreeString(statement);
        SysFreeString(language);
        if (FAILED(started) || !enumerator) return rows;
        for (size_t index = 0; index < 32; ++index) {
            IWbemClassObject* object = nullptr;
            ULONG returned = 0;
            const HRESULT next = enumerator->Next(1200, 1, &object, &returned);
            if (FAILED(next) || returned == 0 || !object) break;
            WmiRow row;
            for (const wchar_t* property : properties) {
                VARIANT value{};
                VariantInit(&value);
                if (SUCCEEDED(object->Get(property, 0, &value, nullptr, nullptr)))
                    row[property] = VariantText(value);
                VariantClear(&value);
            }
            object->Release();
            rows.push_back(std::move(row));
        }
        enumerator->Release();
        return rows;
    }

private:
    HRESULT initialized_ = E_FAIL;
    IWbemServices* services_ = nullptr;
};

std::string Field(const WmiRow& row, const wchar_t* name) {
    const auto found = row.find(name);
    return found == row.end() || found->second.empty() ? "Unknown" : found->second;
}

std::string JoinRows(const std::vector<std::string>& rows, size_t limit = 980) {
    std::string output;
    for (const auto& row : rows) {
        if (row.empty()) continue;
        if (!output.empty()) output += '\n';
        output += row;
        if (output.size() >= limit) break;
    }
    return Redact(output.empty() ? "Not available" : output, limit);
}

std::string FormatBytesGiB(const std::string& bytes) {
    try {
        const long double value = std::stold(bytes);
        std::ostringstream text;
        text << std::fixed << std::setprecision(1) << static_cast<double>(value / 1073741824.0L);
        return text.str() + " GiB";
    } catch (...) { return "Unknown"; }
}

std::string DxgiAdapters() {
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || !factory) return "Not available";
    std::vector<std::string> rows;
    for (UINT index = 0; index < 16; ++index) {
        IDXGIAdapter1* adapter = nullptr;
        if (factory->EnumAdapters1(index, &adapter) == DXGI_ERROR_NOT_FOUND) break;
        if (!adapter) continue;
        DXGI_ADAPTER_DESC1 description{};
        if (SUCCEEDED(adapter->GetDesc1(&description)) &&
            !(description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            std::ostringstream row;
            row << Utf8(description.Description) << "; dedicated " << std::fixed << std::setprecision(1)
                << static_cast<double>(description.DedicatedVideoMemory) / 1073741824.0
                << " GiB; shared " << static_cast<double>(description.SharedSystemMemory) / 1073741824.0
                << " GiB";
            rows.push_back(row.str());
        }
        adapter->Release();
    }
    factory->Release();
    return JoinRows(rows);
}

void ProcessorTopology(nlohmann::json& summary) {
    DWORD bytes = 0;
    GetLogicalProcessorInformationEx(RelationAll, nullptr, &bytes);
    std::vector<unsigned char> buffer(bytes);
    if (bytes == 0 || !GetLogicalProcessorInformationEx(RelationAll,
            reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data()), &bytes)) return;
    DWORD offset = 0;
    size_t cores = 0, sockets = 0, numaNodes = 0;
    while (offset < bytes) {
        const auto* entry = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data() + offset);
        if (entry->Relationship == RelationProcessorCore) ++cores;
        else if (entry->Relationship == RelationProcessorPackage) ++sockets;
        else if (entry->Relationship == RelationNumaNode) ++numaNodes;
        if (entry->Size == 0) break;
        offset += entry->Size;
    }
    summary["physicalCores"] = cores;
    summary["cpuSockets"] = sockets;
    summary["numaNodes"] = numaNodes;
}

std::string DisplayLayout() {
    std::ostringstream value;
    value << "Primary " << GetSystemMetrics(SM_CXSCREEN) << 'x' << GetSystemMetrics(SM_CYSCREEN)
          << "; virtual desktop " << GetSystemMetrics(SM_CXVIRTUALSCREEN) << 'x'
          << GetSystemMetrics(SM_CYVIRTUALSCREEN) << "; monitors " << GetSystemMetrics(SM_CMONITORS);
    return value.str();
}

nlohmann::json SystemSummary() {
    nlohmann::json summary = nlohmann::json::object();
    summary["windowsProduct"] = RegistryString(HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"ProductName");
    summary["windowsRelease"] = RegistryString(HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"DisplayVersion");
    summary["windowsBuild"] = RegistryString(HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"CurrentBuild");
    summary["cpu"] = RegistryString(HKEY_LOCAL_MACHINE,
        L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString");
    summary["cpuRegistryMHz"] = RegistryDword(HKEY_LOCAL_MACHINE,
        L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"~MHz");
    SYSTEM_INFO system{};
    GetNativeSystemInfo(&system);
    summary["logicalProcessors"] = system.dwNumberOfProcessors;
    summary["architecture"] = system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64
        ? "x64" : system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? "arm64" : "other";
    ProcessorTopology(summary);
    MEMORYSTATUSEX memory{sizeof(memory)};
    if (GlobalMemoryStatusEx(&memory)) {
        summary["memoryGiB"] = (memory.ullTotalPhys + (1ull << 29)) >> 30;
        summary["availableMemoryGiB"] = memory.ullAvailPhys >> 30;
    }
    ULONGLONG installedMemoryKiB = 0;
    if (GetPhysicallyInstalledSystemMemory(&installedMemoryKiB))
        summary["installedMemoryGiB"] = (installedMemoryKiB + (1ull << 19)) >> 20;
    summary["displayDetails"] = DisplayLayout();
    summary["gpuDetails"] = DxgiAdapters();

    WmiReader wmi;
    std::vector<std::string> rows;
    for (const auto& row : wmi.Query(L"SELECT Manufacturer,Model,SystemType FROM Win32_ComputerSystem",
                                      {L"Manufacturer", L"Model", L"SystemType"}))
        rows.push_back(Field(row, L"Manufacturer") + " " + Field(row, L"Model") +
                       "; " + Field(row, L"SystemType"));
    summary["computerDetails"] = JoinRows(rows); rows.clear();
    for (const auto& row : wmi.Query(L"SELECT Manufacturer,SMBIOSBIOSVersion,ReleaseDate FROM Win32_BIOS",
                                      {L"Manufacturer", L"SMBIOSBIOSVersion", L"ReleaseDate"}))
        rows.push_back(Field(row, L"Manufacturer") + "; version " + Field(row, L"SMBIOSBIOSVersion") +
                       "; date " + Field(row, L"ReleaseDate"));
    summary["biosDetails"] = JoinRows(rows); rows.clear();
    for (const auto& row : wmi.Query(L"SELECT Manufacturer,Product,Version FROM Win32_BaseBoard",
                                      {L"Manufacturer", L"Product", L"Version"}))
        rows.push_back(Field(row, L"Manufacturer") + " " + Field(row, L"Product") +
                       "; version " + Field(row, L"Version"));
    summary["baseboardDetails"] = JoinRows(rows); rows.clear();
    for (const auto& row : wmi.Query(L"SELECT Name,DriverVersion,DriverDate,CurrentHorizontalResolution,CurrentVerticalResolution,CurrentRefreshRate,Status FROM Win32_VideoController",
                                      {L"Name", L"DriverVersion", L"DriverDate", L"CurrentHorizontalResolution", L"CurrentVerticalResolution", L"CurrentRefreshRate", L"Status"}))
        rows.push_back(Field(row, L"Name") + "; driver " + Field(row, L"DriverVersion") +
                       " (" + Field(row, L"DriverDate") + "); " +
                       Field(row, L"CurrentHorizontalResolution") + "x" +
                       Field(row, L"CurrentVerticalResolution") + " @ " + Field(row, L"CurrentRefreshRate") +
                       " Hz; " + Field(row, L"Status"));
    summary["gpuDriverDetails"] = JoinRows(rows); rows.clear();
    for (const auto& row : wmi.Query(L"SELECT Manufacturer,Capacity,Speed FROM Win32_PhysicalMemory",
                                      {L"Manufacturer", L"Capacity", L"Speed"}))
        rows.push_back(FormatBytesGiB(Field(row, L"Capacity")) + "; " + Field(row, L"Manufacturer") +
                       "; rated " + Field(row, L"Speed") + " MHz");
    summary["memoryDetails"] = JoinRows(rows); rows.clear();
    for (const auto& row : wmi.Query(L"SELECT Model,InterfaceType,MediaType,Size,Status FROM Win32_DiskDrive",
                                      {L"Model", L"InterfaceType", L"MediaType", L"Size", L"Status"}))
        rows.push_back(Field(row, L"Model") + "; " + Field(row, L"InterfaceType") + "; " +
                       Field(row, L"MediaType") + "; " + FormatBytesGiB(Field(row, L"Size")) +
                       "; " + Field(row, L"Status"));
    summary["storageDetails"] = JoinRows(rows); rows.clear();
    for (const auto& row : wmi.Query(L"SELECT DeviceID,Size,FreeSpace,FileSystem FROM Win32_LogicalDisk WHERE DriveType=3",
                                      {L"DeviceID", L"Size", L"FreeSpace", L"FileSystem"}))
        rows.push_back(Field(row, L"DeviceID") + " " + Field(row, L"FileSystem") + "; " +
                       FormatBytesGiB(Field(row, L"FreeSpace")) + " free of " +
                       FormatBytesGiB(Field(row, L"Size")));
    summary["volumeDetails"] = JoinRows(rows);
    wchar_t module[32768]{};
    if (GetModuleFileNameW(nullptr, module, static_cast<DWORD>(std::size(module)))) {
        ULARGE_INTEGER freeBytes{};
        if (GetDiskFreeSpaceExW(std::filesystem::path(module).root_path().c_str(),
                                &freeBytes, nullptr, nullptr))
            summary["appDiskFreeGiB"] = freeBytes.QuadPart >> 30;
        const auto folder = std::filesystem::path(module).parent_path() / L"assets" / L"tools" / L"title-proxy";
        std::error_code ignored;
        summary["titleProxyDllPresent"] = std::filesystem::is_regular_file(folder / L"RocketSwap.TitleProxyHost.dll", ignored);
        ignored.clear();
        summary["titleProxyRuntimePresent"] = std::filesystem::is_regular_file(folder / L"hostfxr.dll", ignored);
        ignored.clear();
        summary["titleProxyWatcherPresent"] = std::filesystem::is_regular_file(folder / L"RocketSwap.TitleProxyHost.exe", ignored);
    }
    return summary;
}

std::string AutomaticInvestigation(const std::string& source, const std::string& message) {
    std::ostringstream result;
    result << "Unknown: Automatic investigation could not prove a single root cause. ";
    if (message.empty() || message == "Not available")
        result << "The failing code path supplied no lower-level error text. ";
    else
        result << "The failing code path supplied only the public error message. ";

    if (source == "Rocket League" || source == "Previous game session") {
        const auto latest = LatestRocketLeagueLog();
        if (latest.empty())
            return result.str() + "No Rocket League log was found in Windows Documents or the available OneDrive locations.";
        std::ifstream input(latest, std::ios::binary);
        if (!input) return result.str() + "The newest Rocket League log exists but could not be opened.";
        input.seekg(0, std::ios::end);
        const auto length = input.tellg();
        const std::streamoff keep = 256 * 1024;
        if (length > keep) input.seekg(length - keep); else input.seekg(0);
        std::string text{std::istreambuf_iterator<char>(input),
                               std::istreambuf_iterator<char>()};
        if (const auto opened = text.rfind("Log file open,"); opened != std::string::npos)
            text.erase(0, opened);
        if (!HasConfirmedGameFailure(text))
            return result.str() + "No fatal marker was found after the latest normal shutdown or session-start marker; the available log does not establish a crash cause.";
        if (text.find("out of video memory") != std::string::npos)
            return "Inferred: An out-of-video-memory marker in the newest Rocket League log may explain the failure.";
        if (text.find("DXGI_ERROR_DEVICE_HUNG") != std::string::npos)
            return "Inferred: The newest Rocket League log contains DXGI_ERROR_DEVICE_HUNG.";
        if (text.find("DXGI_ERROR_DEVICE_REMOVED") != std::string::npos)
            return "Inferred: The newest Rocket League log contains DXGI_ERROR_DEVICE_REMOVED.";
        if (text.find("DXGI_ERROR_DEVICE_RESET") != std::string::npos)
            return "Inferred: The newest Rocket League log contains DXGI_ERROR_DEVICE_RESET.";
        if (text.find("unrecognizable data") != std::string::npos)
            return "Inferred: The newest Rocket League log contains an unrecognizable game-package data error.";
        if (text.find("=== Critical error: ===") != std::string::npos ||
            text.find("Fatal error!") != std::string::npos)
            return "Unknown: The newest Rocket League log contains a fatal-error marker without a recognized cause.";
        if (text.find("appRequestExit(0)") != std::string::npos ||
            text.find("Exit: Exiting.") != std::string::npos)
            return result.str() + "The newest Rocket League log contains a normal shutdown marker even though the process transition was reported as an error.";
        return result.str() + "The newest Rocket League log contains neither a normal shutdown marker nor a recognized crash signature.";
    }

    wchar_t module[32768]{};
    const bool hasModule = GetModuleFileNameW(nullptr, module, static_cast<DWORD>(std::size(module))) != 0;
    const auto appRoot = hasModule ? std::filesystem::path(module).parent_path() : std::filesystem::path();
    if (source == "Items and titles" || message.find("[RS-H01]") != std::string::npos) {
        const auto helper = appRoot / L"assets" / L"tools" / L"title-proxy";
        std::error_code ec;
        const bool host = std::filesystem::is_regular_file(helper / L"RocketSwap.TitleProxyHost.exe", ec);
        ec.clear();
        const bool runtime = std::filesystem::is_regular_file(helper / L"hostfxr.dll", ec);
        ec.clear();
        const bool library = std::filesystem::is_regular_file(helper / L"RocketSwap.TitleProxyHost.dll", ec);
        result << "Title helper check: host " << (host ? "present" : "missing")
               << ", runtime " << (runtime ? "present" : "missing")
               << ", library " << (library ? "present" : "missing") << '.';
        return result.str();
    }
    if (source.find("tracking") != std::string::npos ||
        message.find("[RS-P03]") != std::string::npos) {
        wchar_t user[MAX_PATH]{};
        if (GetEnvironmentVariableW(L"USERPROFILE", user, MAX_PATH)) {
            const auto config = std::filesystem::path(user) / L"Documents" / L"My Games" /
                                L"Rocket League" / L"TAGame" / L"Config" / L"TAStatsAPI.ini";
            std::ifstream input(config, std::ios::binary);
            const bool readable = static_cast<bool>(input);
            const std::string text{std::istreambuf_iterator<char>(input),
                                   std::istreambuf_iterator<char>()};
            result << "Tracking config check: file " << (readable ? "readable" : "missing or unreadable")
                   << ", packet rate " << (text.find("PacketSendRate=15") != std::string::npos ? "configured" : "not configured")
                   << ", local port " << (text.find("Port=49123") != std::string::npos ? "configured" : "not configured") << '.';
            return result.str();
        }
    }
    result << "No source-specific probe is available for this error yet; the source and public message are the only confirmed evidence.";
    return result.str();
}

std::string RandomHex(size_t bytes) {
    std::vector<unsigned char> buffer(bytes);
    if (BCryptGenRandom(nullptr, buffer.data(), static_cast<ULONG>(buffer.size()),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return {};
    static constexpr char hex[] = "0123456789abcdef";
    std::string output;
    for (const unsigned char byte : buffer) { output.push_back(hex[byte >> 4]); output.push_back(hex[byte & 0x0f]); }
    return output;
}

// One random ID per app run; reports from the same run share it.
const std::string& ProcessSessionId() { static const std::string value = RandomHex(8); return value; }

// The launch (or other multi-step operation) currently in progress, if any.
std::mutex g_attemptMutex;
std::string g_attemptId;
std::string CurrentAttemptId() { std::lock_guard lock(g_attemptMutex); return g_attemptId; }

std::mutex g_contextMutex;
std::function<DiagnosticContext()> g_contextAtError;
std::function<DiagnosticContext()> g_contextBeforeSend;
std::deque<std::string> g_recentErrors;  // "RS-X00/Source", this app run only.
constexpr size_t kRecentErrors = 6;

DiagnosticContext FilterContext(const DiagnosticContext& context) {
    DiagnosticContext out;
    for (const auto& [key, value] : context) {
        const auto& keys = DiagnosticContextKeys();
        const auto found = std::find_if(keys.begin(), keys.end(), [&](const auto& k) { return key == k.name; });
        if (found == keys.end() || value.empty()) continue;
        if (std::any_of(out.begin(), out.end(), [&](const auto& field) { return field.first == key; })) continue;
        auto safe = Redact(value, found->maximum);
        if (!safe.empty()) out.emplace_back(key, std::move(safe));
    }
    return out;
}

DiagnosticContext CallProvider(bool atError) {
    std::function<DiagnosticContext()> provider;
    { std::lock_guard lock(g_contextMutex); provider = atError ? g_contextAtError : g_contextBeforeSend; }
    if (!provider) return {};
    try { return FilterContext(provider()); } catch (...) { return {}; }
}

// Records this error and returns the earlier ones from the same app run.
std::string RecordRecentError(const std::string& source, const std::string& message) {
    std::string code = DiagnosticErrorCode(message);
    std::string entry = (code.empty() ? std::string("no-code") : code) + "/" + Redact(source, 40);
    std::lock_guard lock(g_contextMutex);
    std::string earlier;
    for (const auto& item : g_recentErrors) earlier += (earlier.empty() ? "" : "; ") + item;
    g_recentErrors.push_back(std::move(entry));
    while (g_recentErrors.size() > kRecentErrors) g_recentErrors.pop_front();
    return earlier;
}

constexpr size_t kMaximumReportBytes = 12 * 1024;

struct Event {
    std::string source;
    std::string message;
    std::string reason;          // Redacted captured cause, or the finished investigation.
    std::string occurredAt;
    std::string pendingKey;
    std::string reportId;
    std::string attemptId;
    std::string sessionId;
    DiagnosticEvidence evidence;
    DiagnosticContext context;
    bool reasonCaptured = false;
};

}  // namespace

std::string BuildDiagnosticReportJson(const DiagnosticReportFields& fields) {
    nlohmann::json report{{"schema", 2},
        {"appVersion", ROCKETSWAP_DISPLAY_VERSION}, {"occurredAt", fields.occurredAt},
        {"source", Redact(fields.source, 80)}, {"message", Redact(fields.message)},
        {"technicalReason", Redact(fields.reason)}, {"reasonCaptured", fields.reasonCaptured},
        {"system", fields.system}};
    if (fields.reportId.size() == 32) report["reportId"] = fields.reportId;
    if (!fields.attemptId.empty()) report["attemptId"] = fields.attemptId;
    if (!fields.sessionId.empty()) report["sessionId"] = fields.sessionId;
    if (const auto code = DiagnosticErrorCode(fields.message); !code.empty()) report["errorCode"] = code;
    if (fields.deliveryAttempt > 1) report["deliveryAttempt"] = fields.deliveryAttempt;
    nlohmann::json evidence = nlohmann::json::object();
    for (const auto& [key, value] : fields.evidence) {
        const auto safe = Redact(value, 120);
        if (!safe.empty()) evidence[key] = safe;
    }
    if (!evidence.empty()) report["evidence"] = evidence;
    nlohmann::json context = nlohmann::json::object();
    for (const auto& [key, value] : FilterContext(fields.context)) context[key] = value;
    if (!context.empty()) report["context"] = context;
    // Truncated helper output can end mid-codepoint; preserve the report
    // using replacement characters instead of dropping it on invalid UTF-8.
    const auto dump = [&] { return report.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace); };
    auto text = dump();
    // The cause text and the specs are worth more than the parsed copy.
    if (text.size() > kMaximumReportBytes && report.contains("evidence")) { report.erase("evidence"); text = dump(); }
    if (text.size() > kMaximumReportBytes && report.contains("context")) { report.erase("context"); text = dump(); }
    return text;
}

namespace {

// Reports stay on this PC. Each error's report is prepared in the background
// (cause investigation, install check, PC summary) and the newest ones are
// kept so the user can copy one or open it as a GitHub issue. Nothing is sent.
class Reporter {
public:
    Reporter() { Load(); RemoveRetiredFiles(); }
    ~Reporter() {
        { std::lock_guard lock(mutex_); stopping_ = true; queue_.clear(); }
        wake_.notify_all();
        if (worker_.joinable()) worker_.join();
    }
    void Submit(Event event) {
        event.pendingKey = IssueFingerprint(event.source, event.message, event.reason);
        if (event.pendingKey.empty() || event.reportId.empty()) return;
        std::lock_guard lock(mutex_);
        if (stopping_) return;
        // The same issue already waiting to be prepared adds nothing new.
        if (std::any_of(queue_.begin(), queue_.end(), [&](const Event& queued) { return queued.pendingKey == event.pendingKey; }))
            return;
        if (queue_.size() == kMaximumQueued) queue_.pop_front();
        queue_.push_back(std::move(event));
        if (!worker_.joinable()) worker_ = std::thread([this] { Run(); });
        wake_.notify_one();
    }
    std::vector<SavedDiagnosticReport> Recent() const { std::lock_guard lock(mutex_); return saved_; }
    bool Clear() {
        std::lock_guard lock(mutex_);
        saved_.clear();
        return Save();
    }
private:
    void Load() {
        try {
            std::ifstream input(SavedReportsPath(), std::ios::binary);
            if (!input) return;
            nlohmann::json saved; input >> saved;
            if (saved.value("version", 0) != 1) return;
            for (const auto& value : saved.value("reports", nlohmann::json::array())) {
                SavedDiagnosticReport report;
                report.reportId = value.value("reportId", std::string{});
                report.fingerprint = value.value("fingerprint", std::string{});
                report.occurredAt = value.value("occurredAt", std::string{});
                report.source = value.value("source", std::string{});
                report.message = value.value("message", std::string{});
                report.errorCode = value.value("errorCode", std::string{});
                report.occurrences = std::max(1, value.value("occurrences", 1));
                report.json = value.value("json", std::string{});
                if (report.reportId.size() == 32 && !report.json.empty() && saved_.size() < kMaximumSaved)
                    saved_.push_back(std::move(report));
            }
        } catch (...) { saved_.clear(); }
    }
    bool Save() const {  // Caller holds mutex_ (or is the constructor).
        const auto path = SavedReportsPath();
        if (path.empty()) return false;
        try {
            std::error_code ignored;
            if (saved_.empty()) { std::filesystem::remove(path, ignored); return true; }
            std::filesystem::create_directories(path.parent_path());
            nlohmann::json reports = nlohmann::json::array();
            for (const auto& report : saved_)
                reports.push_back({{"reportId", report.reportId}, {"fingerprint", report.fingerprint},
                    {"occurredAt", report.occurredAt}, {"source", report.source}, {"message", report.message},
                    {"errorCode", report.errorCode}, {"occurrences", report.occurrences}, {"json", report.json}});
            auto staged = path; staged += L".tmp";
            std::ofstream output(staged, std::ios::binary | std::ios::trunc);
            output << nlohmann::json{{"version", 1}, {"reports", reports}}
                          .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
            output.close();
            if (!output || !MoveFileExW(staged.c_str(), path.c_str(),
                                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                std::filesystem::remove(staged, ignored);
                return false;
            }
            return true;
        } catch (...) { return false; }
    }
    // Files from the Discord-delivery era: consent, retry queue and history.
    static void RemoveRetiredFiles() {
        const auto folder = DataFolder();
        if (folder.empty()) return;
        std::error_code ignored;
        for (const wchar_t* name : {L"diagnostic-consent.json", L"diagnostic-queue.json", L"diagnostic-history.json"})
            std::filesystem::remove(folder / name, ignored);
    }
    void Run() {
        nlohmann::json system;
        try { system = SystemSummary(); }
        catch (...) { system = nlohmann::json::object(); }
        for (;;) {
            Event event;
            {
                std::unique_lock lock(mutex_);
                wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
                if (stopping_) return;
                event = std::move(queue_.front());
                queue_.pop_front();
            }
            try {
                event.reason = event.reasonCaptured
                    ? "Observed: " + event.reason : AutomaticInvestigation(event.source, event.message);
                for (auto& field : CallProvider(false))
                    if (std::none_of(event.context.begin(), event.context.end(),
                            [&](const auto& existing) { return existing.first == field.first; }))
                        event.context.push_back(std::move(field));
                SavedDiagnosticReport report;
                report.reportId = event.reportId;
                report.fingerprint = IssueFingerprint(event.source, event.message, event.reason);
                report.occurredAt = event.occurredAt;
                report.source = Redact(event.source, 80);
                report.message = Redact(event.message);
                report.errorCode = DiagnosticErrorCode(event.message);
                report.json = BuildDiagnosticReportJson({event.source, event.message, event.reason,
                    event.occurredAt, event.reportId, event.attemptId, event.sessionId, event.evidence,
                    event.context, event.reasonCaptured, 1, system});
                std::lock_guard lock(mutex_);
                if (stopping_) return;
                // A repeat replaces the older copy and is counted.
                const auto older = std::find_if(saved_.begin(), saved_.end(),
                    [&](const SavedDiagnosticReport& saved) { return saved.fingerprint == report.fingerprint; });
                if (older != saved_.end()) {
                    report.occurrences = older->occurrences + 1;
                    saved_.erase(older);
                }
                saved_.insert(saved_.begin(), std::move(report));
                if (saved_.size() > kMaximumSaved) saved_.resize(kMaximumSaved);
                Save();
            } catch (...) { /* Diagnostics must never crash the app. */ }
        }
    }
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Event> queue_;
    std::vector<SavedDiagnosticReport> saved_;
    std::thread worker_;
    bool stopping_ = false;
};

Reporter& Instance() { static Reporter value; return value; }

std::string UrlEncode(const std::string& value) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size() * 3);
    for (const unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out.push_back(static_cast<char>(c));
        else { out.push_back('%'); out.push_back(hex[c >> 4]); out.push_back(hex[c & 0x0f]); }
    }
    return out;
}
}  // namespace

const std::vector<DiagnosticContextKey>& DiagnosticContextKeys() {
    static const std::vector<DiagnosticContextKey> keys{
        {"launcher", 16}, {"gameVersion", 40}, {"gameExeSha256", 12}, {"features", 300},
        {"recoveryPending", 200}, {"recentErrors", 300}, {"installCheck", 24}, {"installChecked", 16},
        {"installMismatches", 400}, {"saveHelperMatchesRelease", 8}, {"saveHelperSha256", 12},
        {"nativeHelperSha256", 12}};
    return keys;
}
void SetDiagnosticContextProviders(std::function<DiagnosticContext()> atError,
                                   std::function<DiagnosticContext()> beforeSend) {
    std::lock_guard lock(g_contextMutex);
    g_contextAtError = std::move(atError);
    g_contextBeforeSend = std::move(beforeSend);
}
std::vector<SavedDiagnosticReport> RecentDiagnosticReports() {
    try { return Instance().Recent(); } catch (...) { return {}; }
}
bool ClearDiagnosticReports() {
    try { return Instance().Clear(); } catch (...) { return false; }
}
std::string DiagnosticIssueUrl(const SavedDiagnosticReport& report, bool& includesReport) {
    const std::string title = "[" + (report.errorCode.empty() ? std::string("Error") : report.errorCode) + "] " +
        report.source + ": " + Redact(report.message, 120);
    const std::string intro =
        "**What were you doing when this happened?**\n\n\n\n"
        "**RocketSwap version:** " ROCKETSWAP_DISPLAY_VERSION "\n\n"
        "**Error report** (made by RocketSwap; it lists your PC's specs and RocketSwap settings, "
        "never file paths or account names. Issues are public, so check it before posting.)\n";
    const std::string base = std::string(ROCKETSWAP_ISSUES_URL) + "?title=" + UrlEncode(title) + "&body=";
    const std::string full = base + UrlEncode(intro + "```json\n" + report.json + "\n```\n");
    includesReport = full.size() <= kMaximumIssueUrl;
    if (includesReport) return full;
    return base + UrlEncode(intro + "The report was copied to your clipboard. Paste it here:\n\n```json\n\n```\n");
}
std::string BeginDiagnosticAttempt() {
    auto id = RandomHex(8);
    std::lock_guard lock(g_attemptMutex);
    g_attemptId = id;
    return id;
}
void EndDiagnosticAttempt(const std::string& attemptId) {
    std::lock_guard lock(g_attemptMutex);
    if (g_attemptId == attemptId) g_attemptId.clear();
}
void QueueDiagnosticReport(const std::string& source, const std::string& publicMessage,
                           const std::string& technicalReason) {
    SYSTEMTIME now{}; GetSystemTime(&now);
    char time[40]{};
    std::snprintf(time, sizeof(time), "%04u-%02u-%02uT%02u:%02u:%02uZ",
        now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    try {
        const auto detail = CapturedDiagnosticDetail(publicMessage, technicalReason);
        Event event;
        event.source = source;
        event.message = publicMessage;
        // Only redacted text is kept; the report's cause is cut to 700 characters.
        event.reason = detail.empty() ? std::string{} : Redact(detail, 4000);
        event.reasonCaptured = !detail.empty();
        // Parsed from the full cause, so fields past the 700-character cut survive.
        event.evidence = ParseDiagnosticEvidence(detail);
        for (auto& field : event.evidence) field.second = Redact(field.second, 120);
        // State at the time of the error; install checks are added in the background.
        event.context = CallProvider(true);
        if (const auto earlier = RecordRecentError(source, publicMessage); !earlier.empty())
            event.context.emplace_back("recentErrors", Redact(earlier, 300));
        event.occurredAt = time;
        event.reportId = RandomHex(16);
        event.attemptId = CurrentAttemptId();
        event.sessionId = ProcessSessionId();
        Instance().Submit(std::move(event));
    } catch (...) { /* Diagnostics must never crash the app. */ }
}
}  // namespace rs::app
