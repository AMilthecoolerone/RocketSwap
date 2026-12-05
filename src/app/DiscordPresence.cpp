#include "app/DiscordPresence.h"
#include "app/DiscordPresenceProtocol.h"
#include "app/MatchPresenceData.h"
#include "backend/LivePresenceSnapshot.h"
#include "ui/ConsoleLog.h"

#include <algorithm>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <tlhelp32.h>

#include <nlohmann/json.hpp>

namespace rs::app {
namespace {
bool RocketLeagueRunning() {
    const HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if(snapshot==INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{sizeof(entry)};
    DWORD ownSession=0; ProcessIdToSessionId(GetCurrentProcessId(),&ownSession);
    bool found=false;
    if(Process32FirstW(snapshot,&entry)) do {
        DWORD session=0;
        if(_wcsicmp(entry.szExeFile,L"RocketLeague.exe")==0 &&
            ProcessIdToSessionId(entry.th32ProcessID,&session) && session==ownSession) { found=true; break; }
    } while(Process32NextW(snapshot,&entry));
    CloseHandle(snapshot);return found;
}
bool ReadExact(HANDLE pipe, void* data, DWORD size, ULONGLONG deadline,const std::atomic_bool& enabled) {
    auto* cursor = static_cast<unsigned char*>(data);
    while (size) {
        if(!enabled || GetTickCount64()>=deadline) return false;
        DWORD available=0;
        if(!PeekNamedPipe(pipe,nullptr,0,nullptr,&available,nullptr)) return false;
        if(!available) { Sleep(10); continue; }
        DWORD read = 0; if (!ReadFile(pipe, cursor, std::min(size,available), &read, nullptr) || !read) return false;
        cursor += read; size -= read; }
    return true;
}

MatchPresence ReadMatchPresence() {
    const auto live=backend::presenceSnapshot.Read();
    if(!live.empty()) {
        std::istringstream input(live);
        return ParseMatchPresence(input,static_cast<std::int64_t>(time(nullptr)));
    }
    MatchPresence match;
    wchar_t local[32768]{};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, static_cast<DWORD>(std::size(local)))) return match;
    std::ifstream input(std::filesystem::path(local) / L"RocketSwapRS" / L"tracker.tsv", std::ios::binary);
    return ParseMatchPresence(input,static_cast<std::int64_t>(time(nullptr)));
}
}

DiscordPresence::~DiscordPresence() { SetEnabled(false); }

bool DiscordPresence::Send(int opcode, const std::string& json) {
    if (pipe_ == INVALID_HANDLE_VALUE) return false;
    const std::string& payload = json;
    const std::uint32_t header[2] = {static_cast<std::uint32_t>(opcode),
                                     static_cast<std::uint32_t>(payload.size())};
    DWORD written = 0;
    return WriteFile(pipe_, header, sizeof(header), &written, nullptr) && written == sizeof(header) &&
           WriteFile(pipe_, payload.data(), static_cast<DWORD>(payload.size()), &written, nullptr) &&
           written == static_cast<DWORD>(payload.size());
}

bool DiscordPresence::ReadFrame(int& opcode, std::string& json, DWORD timeoutMs) {
    const auto deadline = GetTickCount64() + timeoutMs; DWORD available = 0;
    while (enabled_ && GetTickCount64() < deadline) {
        if (!PeekNamedPipe(pipe_, nullptr, 0, nullptr, &available, nullptr)) return false;
        if (available >= 8) break; Sleep(20);
    }
    if (available < 8) return false;
    std::uint32_t header[2]{};
    if (!ReadExact(pipe_, header, sizeof(header),deadline,enabled_) || header[1] > 1024 * 1024) return false;
    opcode = static_cast<int>(header[0]); json.resize(header[1]);
    return json.empty() || ReadExact(pipe_, json.data(), header[1],deadline,enabled_);
}

bool DiscordPresence::Connect() {
    Disconnect();
    if (clientId_.empty()) {
        if (!loggedConnectError_) {
            loggedConnectError_ = true;
            rs::ui::LogWarning("Discord Rich Presence", "No Discord application ID is configured.");
        }
        return false;
    }
    for (int index = 0; index < 10 && enabled_; ++index) {
        const std::wstring name = L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(index);
        pipe_ = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (pipe_ == INVALID_HANDLE_VALUE) continue;
        nlohmann::json handshake{{"v", 1}, {"client_id", clientId_}};
        if (!Send(0, handshake.dump())) { Disconnect(); continue; }
        int opcode = 0; std::string payload;
        if (!ReadFrame(opcode, payload, 2500) || opcode != 1) { Disconnect(); continue; }
        if(!PresenceReadyHasUser(payload)) {
            if (!loggedConnectError_) {
                loggedConnectError_ = true;
                std::string reason = "Discord rejected the Rich Presence handshake.";
                try {
                    const auto reply = nlohmann::json::parse(payload);
                    if (PresenceReplyIsError(reply)) {
                        const auto data = reply.value("data", nlohmann::json::object());
                        if (data.is_object() && data.contains("message") && data["message"].is_string()) {
                            reason = data["message"].get<std::string>();
                        }
                    }
                } catch (...) {}
                rs::ui::LogWarning("Discord Rich Presence", reason);
            }
            Disconnect();
            continue;
        }
        loggedConnectError_ = false;
        return true;
    }
    return false;
}

void DiscordPresence::Run() {
    const auto started = static_cast<std::int64_t>(time(nullptr));
    while (enabled_) {
        if (!Connect()) { for (int i = 0; i < 80 && enabled_; ++i) Sleep(100); continue; }
        bool cleared=false;
        while (enabled_ && pipe_ != INVALID_HANDLE_VALUE) {
            const auto action=PresenceActionForGame(RocketLeagueRunning(),cleared);
            if(action==PresenceAction::Clear) { ClearActivity(); cleared=true; }
            if(action==PresenceAction::Publish) {
            const MatchPresence match = ReadMatchPresence();
            const std::string details = PresenceDetails(match);
            const std::string state = PresenceScore(match);
            nlohmann::json activityData{{"name", "RocketSwap"}, {"details", details},
                {"timestamps", {{"start", started}}}};
            if (!joinUrl_.empty()) {
                activityData["buttons"] = nlohmann::json::array({{{"label", "Join The Discord"}, {"url", joinUrl_}}});
            }
            if (!state.empty()) activityData["state"] = state;
            if (PresenceMatch(match) && !match.overtime && match.seconds > 0)
                activityData["timestamps"] = {{"end", static_cast<std::int64_t>(time(nullptr)) + match.seconds}};
            nlohmann::json activity{{"cmd", "SET_ACTIVITY"}, {"nonce", std::to_string(GetTickCount64())},
                {"args", {{"pid", GetCurrentProcessId()}, {"activity", std::move(activityData)}}}};
            if (!Send(1, activity.dump())) break;
            cleared=false;
            }
            bool alive = true;
            for (int tick = 0; tick < 60 && enabled_ && alive; ++tick) {
                DWORD available = 0; if (!PeekNamedPipe(pipe_, nullptr, 0, nullptr, &available, nullptr)) { alive=false; break; }
                if (available >= 8) { int opcode = 0; std::string payload;
                    if (!ReadFrame(opcode, payload, 200) || opcode == 2) alive = false;
                    else if (opcode == 3 && !Send(4, payload)) alive = false;
                    else if (opcode == 1) {
                        try {
                            const auto reply=nlohmann::json::parse(payload);
                            if(PresenceReplyIsError(reply)) {
                                const auto data=reply.value("data",nlohmann::json::object());
                                rs::ui::LogWarning("Discord Rich Presence",data.is_object() ? data.value("message",std::string{"Discord rejected the activity update."}) : "Discord rejected the activity update.");
                                alive=false;
                            }
                        } catch(...) { alive=false; }
                    }
                }
                Sleep(100);
            }
            if (!alive) break;
        }
        // When RocketSwap is closing (enabled_ was cleared) tell Discord to drop
        // the activity before we close the pipe. Just closing the pipe can leave
        // the "Join the Discord" presence lingering on the user's profile for a
        // while; an explicit empty SET_ACTIVITY removes it immediately.
        if (!enabled_ && pipe_ != INVALID_HANDLE_VALUE) ClearActivity();
        Disconnect();
        // Avoid a tight reconnect loop after an actual transport/server error.
        for(int i=0;i<20 && enabled_;++i) Sleep(100);
    }
}

void DiscordPresence::ClearActivity() {
    if (pipe_ == INVALID_HANDLE_VALUE) return;
    nlohmann::json clear{{"cmd", "SET_ACTIVITY"}, {"nonce", std::to_string(GetTickCount64())},
        {"args", {{"pid", GetCurrentProcessId()}, {"activity", nullptr}}}};
    Send(1, clear.dump());
}

void DiscordPresence::Disconnect() {
    if (pipe_ != INVALID_HANDLE_VALUE) { CloseHandle(pipe_); pipe_ = INVALID_HANDLE_VALUE; }
}

void DiscordPresence::SetEnabled(bool enabled) {
    if (enabled) {
        if (enabled_.exchange(true)) return;
        worker_ = std::thread(&DiscordPresence::Run, this);
    } else {
        if (!enabled_.exchange(false)) return;
        // Let the worker observe the cleared flag and send the empty activity on
        // its own thread before it closes the pipe, so the presence is retracted
        // rather than merely abandoned. Disconnect() afterwards is a safety net
        // for the case where the worker never established a connection.
        if (worker_.joinable()) worker_.join();
        Disconnect();
    }
}

}  // namespace rs::app
