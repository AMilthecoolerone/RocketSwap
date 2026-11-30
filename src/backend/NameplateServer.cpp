#include "backend/NameplateServer.h"
#include "ui/ConsoleLog.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "backend/RankProvider.h"

namespace rs::backend::tracker {
namespace {

constexpr unsigned short kPort = 49125;

std::filesystem::path LocalData() {
    wchar_t path[32768]{};
    const DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", path,
                                                 static_cast<DWORD>(std::size(path)));
    return count ? std::filesystem::path(path) / L"RocketSwapRS" : std::filesystem::path();
}

void Trace(const char* message) {
    if(std::string(message).find("failed")!=std::string::npos)
        rs::ui::LogWarning("Scoreboard", "Scoreboard ratings could not refresh. The app will retry. [RS-H04]");
}

std::vector<std::string> SplitTabs(const std::string& line) {
    std::vector<std::string> fields;
    std::size_t offset = 0;
    while (true) {
        const std::size_t tab = line.find('\t', offset);
        fields.push_back(line.substr(offset, tab == std::string::npos ? tab : tab - offset));
        if (tab == std::string::npos) break;
        offset = tab + 1;
    }
    return fields;
}

struct DisplaySettings { int mode = -1; int peakScope = 0; };
DisplaySettings DisplayMode() {
    std::ifstream input(LocalData() / L"overlays.tsv", std::ios::binary);
    std::string line;
    while (std::getline(input, line)) {
        const auto fields = SplitTabs(line);
        if (fields.size() >= 2 &&
            (fields[0] == "Scoreboard MMR" || fields[0] == "Peak MMR"))
        {
            if (fields[1] != "1") return {};
            if (fields.size() >= 7) {
                try {
                    return {std::clamp(std::stoi(fields[6]), 0, 2),
                            fields.size() >= 8 ? std::clamp(std::stoi(fields[7]), 0, 1) : 0};
                } catch (...) {}
            }
            return {2, 0};
        }
    }
    return {};
}

int ParseInt(const std::string& text) {
    try { return std::stoi(text); } catch (...) { return 0; }
}

struct PlayerSnapshot {
    std::string mode;
    std::string primaryId;
    int liveMmr = 0;
    bool found = false;
};

PlayerSnapshot FindPlayer(const std::string& wantedName) {
    PlayerSnapshot result;
    std::ifstream input(LocalData() / L"tracker.tsv", std::ios::binary);
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto fields = SplitTabs(line);
        if (fields.size() >= 3 && fields[0] == "L") {
            result.mode = fields[2];
        } else if (fields.size() >= 12 && fields[0] == "P" && fields[1] == wantedName) {
            result.primaryId = fields[11];
            if (fields.size() >= 13) result.liveMmr = ParseInt(fields[12]);
            result.found = true;
        }
    }
    if (result.mode != "1v1" && result.mode != "2v2" && result.mode != "3v3")
        result.mode = "2v2";
    return result;
}

int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string UrlDecode(std::string value) {
    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '%' && i + 2 < value.size()) {
            const int high = HexDigit(value[i + 1]);
            const int low = HexDigit(value[i + 2]);
            if (high >= 0 && low >= 0) {
                out.push_back(static_cast<char>((high << 4) | low));
                i += 2;
                continue;
            }
        }
        out.push_back(value[i] == '+' ? ' ' : value[i]);
    }
    return out;
}

std::string QueryValue(const std::string& target, const std::string& key) {
    const std::size_t query = target.find('?');
    if (query == std::string::npos) return {};
    const std::string marker = key + "=";
    std::size_t at = query + 1;
    while (at < target.size()) {
        const std::size_t end = target.find('&', at);
        const std::size_t length = (end == std::string::npos ? target.size() : end) - at;
        if (target.compare(at, marker.size(), marker) == 0)
            return UrlDecode(target.substr(at + marker.size(), length - marker.size()));
        if (end == std::string::npos) break;
        at = end + 1;
    }
    return {};
}

std::string PrefixForSnapshot(const std::string& name, const PlayerSnapshot& player,
                              const DisplaySettings& display) {
    if (display.mode < 0) return {};
    if (!player.found) return "!";
    const RankInfo rank = Ranks().Lookup(name, player.primaryId, player.mode,
                                         display.peakScope == 1);
    if (!rank.loaded && player.liveMmr <= 0) return "!";
    const int current = display.mode == 1 ? -1 : (player.liveMmr > 0 ? player.liveMmr : rank.mmr);
    const int peak = display.mode == 0 ? -1 : rank.peak;
    if (current > 0 && peak > 0)
        return "[" + std::to_string(current) + " | P" + std::to_string(peak) + "] ";
    if (current > 0) return "[" + std::to_string(current) + "] ";
    if (peak > 0) return "[P" + std::to_string(peak) + "] ";
    return {};
}

std::string PrefixFor(const std::string& name) {
    return PrefixForSnapshot(name, FindPlayer(name), DisplayMode());
}

void SendAll(SOCKET socket, const std::string& value) {
    std::size_t sent = 0;
    while (sent < value.size()) {
        const int count = send(socket, value.data() + sent,
                               static_cast<int>(value.size() - sent), 0);
        if (count <= 0) break;
        sent += static_cast<std::size_t>(count);
    }
}

void Reply(SOCKET client, const std::string& contentType, const std::string& body) {
    std::ostringstream response;
    response << "HTTP/1.1 200 OK\r\n"
             << "Content-Type: " << contentType << "\r\n"
             << "Content-Length: " << body.size() << "\r\n"
             << "Access-Control-Allow-Origin: *\r\n"
             << "Cache-Control: no-store\r\n"
             << "Connection: close\r\n\r\n"
             << body;
    SendAll(client, response.str());
}

void HandleClient(SOCKET client) {
    DWORD timeout = 1000;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout),
               sizeof(timeout));
    setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout),
               sizeof(timeout));
    std::string request;
    char buffer[2048];
    while (request.size() < 8192) {
        const int count = recv(client, buffer, sizeof(buffer), 0);
        if (count <= 0) break;
        request.append(buffer, static_cast<std::size_t>(count));
        if (request.find("\r\n\r\n") != std::string::npos) break;
    }
    const std::size_t firstSpace = request.find(' ');
    const std::size_t secondSpace = firstSpace == std::string::npos
                                        ? std::string::npos
                                        : request.find(' ', firstSpace + 1);
    const std::string target = secondSpace == std::string::npos
                                   ? std::string()
                                   : request.substr(firstSpace + 1, secondSpace - firstSpace - 1);
    if (target.starts_with("/crossdomain.xml")) {
        Reply(client, "text/x-cross-domain-policy",
              "<?xml version=\"1.0\"?><cross-domain-policy>"
              "<allow-access-from domain=\"*\" to-ports=\"49125\"/>"
              "</cross-domain-policy>");
    } else if (target.starts_with("/nameplate?")) {
        Trace("Native scoreboard requested a nameplate prefix.");
        Reply(client, "text/plain; charset=utf-8", PrefixFor(QueryValue(target, "name")));
    } else {
        Reply(client, "text/plain", "");
    }
}

}  // namespace

struct NameplateServer::Impl {
    std::jthread worker;

    Impl() : worker([this](std::stop_token stop) { Run(stop); }) {}
    ~Impl() {
        worker.request_stop();
        if (worker.joinable()) worker.join();
    }

    void Run(std::stop_token stop) {
        while (!stop.stop_requested()) {
            try { Publish(); }
            catch (...) { Trace("Nameplate refresh failed; will retry without interrupting the game."); }
            for (int i = 0; i < 10 && !stop.stop_requested(); ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }

    void Publish() {
        std::ifstream location(LocalData() / L"nameplate-output-path.txt");
        std::string destination;
        if (!std::getline(location, destination) || destination.empty()) return;
        if (destination.back() == '\r') destination.pop_back();
        const auto path = std::filesystem::u8path(destination);
        // Only the dedicated data file can be written by this publisher.
        if (!path.is_absolute() || path.filename() != L"RocketSwapNameplates.tsv") return;
        std::ifstream state(LocalData() / L"tracker.tsv");
        if (!state) return; // A temporary read failure must not clear the board.
        std::string line;
        std::vector<std::pair<std::string,PlayerSnapshot>> players;
        std::string mode;
        bool haveHeader = false;
        bool active = false;
        while (std::getline(state, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            const auto fields = SplitTabs(line);
            if (fields.size() > 2 && fields[0] == "L") {
                haveHeader = true; active = fields[1] == "1"; mode = fields[2];
            }
            // Display names still resolve on Epic when the live feed omits PrimaryId.
            // Do not discard a usable live MMR just because that ID is absent.
            if (fields.size() > 11 && fields[0] == "P" && !fields[1].empty() && fields[10] != "1")
                players.push_back({fields[1], {"",fields[11],fields.size()>12 ? ParseInt(fields[12]) : 0,true}});
        }
        if (state.bad() || !haveHeader) return;
        if (mode != "1v1" && mode != "2v2" && mode != "3v3") mode = "2v2";
        const DisplaySettings display = DisplayMode();
        std::ostringstream body;
        body << std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count() << '\n';
        int published = 0;
        if (active) for (auto& [name,player] : players) {
            // The transport identifies rows by name: ambiguous names must never
            // borrow another player's rating. Use one immutable feed snapshot.
            if (std::count_if(players.begin(),players.end(),[&](const auto& p){return p.first==name;}) != 1) continue;
            player.mode = mode;
            const std::string prefix = PrefixForSnapshot(name,player,display);
            if (prefix.empty() || prefix == "!") continue;
            body << name << '\t' << prefix << '\n';
            ++published;
        }
        const auto temporary = path.wstring() + L".tmp";
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output << body.str();
        output.close();
        const bool written = output && MoveFileExW(temporary.c_str(), path.c_str(),
                               MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
        const std::string status = "mode=" + std::to_string(display.mode) +
            " peakScope=" + std::to_string(display.peakScope) +
            " active=" + std::to_string(active) + " otherPlayers=" + std::to_string(players.size()) +
            " prefixes=" + std::to_string(published) + " fileWritten=" + std::to_string(written);
        static std::string previous;
        if (status != previous) { Trace(status.c_str()); previous = status; }
    }

    void RunLegacyHttp(std::stop_token stop) {
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return;
        SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listener == INVALID_SOCKET) { WSACleanup(); return; }
        BOOL reuse = TRUE;
        setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse),
                   sizeof(reuse));
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(kPort);
        InetPtonW(AF_INET, L"127.0.0.1", &address.sin_addr);
        if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR ||
            listen(listener, 8) == SOCKET_ERROR) {
            closesocket(listener);
            WSACleanup();
            return;
        }
        Trace("Listening on loopback port 49125.");
        u_long nonBlocking = 1;
        ioctlsocket(listener, FIONBIO, &nonBlocking);
        while (!stop.stop_requested()) {
            fd_set readable;
            FD_ZERO(&readable);
            FD_SET(listener, &readable);
            timeval wait{0, 100000};
            if (select(0, &readable, nullptr, nullptr, &wait) <= 0) continue;
            SOCKET client = accept(listener, nullptr, nullptr);
            if (client == INVALID_SOCKET) continue;
            u_long blocking = 0;
            ioctlsocket(client, FIONBIO, &blocking);
            HandleClient(client);
            shutdown(client, SD_BOTH);
            closesocket(client);
        }
        closesocket(listener);
        WSACleanup();
    }
};

NameplateServer::NameplateServer() : impl_(std::make_unique<Impl>()) {}
NameplateServer::~NameplateServer() = default;

}  // namespace rs::backend::tracker
