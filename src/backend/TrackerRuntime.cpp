#include "backend/ControllerInput.h"
#include "backend/CustomSounds.h"
#include "backend/TrackerRuntime.h"
#include "backend/PlayerPlatform.h"
#include "backend/OverlayRatingPolicy.h"
#include "backend/StatsApiConfig.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <windows.h>
#include <tlhelp32.h>
#include <xinput.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <shlobj.h>
#include <wincodec.h>
#include <gdiplus.h>

#include <nlohmann/json.hpp>

#include "backend/RankProvider.h"
#include "backend/RankedSession.h"
#include "backend/MatchLogContext.h"
#include "backend/LivePresenceSnapshot.h"
#include "ui/ConsoleLog.h"

namespace rs::backend::tracker {
namespace {

using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;

struct Player {
    std::string name;
    std::string primaryId;
    int team = 0;
    int score = 0;
    int goals = 0;
    int assists = 0;
    int saves = 0;
    int shots = 0;
    int touches = 0;
    int demos = 0;
    int mmr = 0;
    bool bot = false;
};

struct Live {
    bool active = false;
    bool overtime = false;
    bool inGoalReplay = false;
    std::string name;
    std::string primaryId;
    std::string goalScorer;
    std::string playlist = "Match";
    int playlistId = 0;
    bool localIdentified = false;
    bool replay = false;
    bool freeplay = false;
    bool hasState = false;
    int team = 0;
    int blue = 0;
    int orange = 0;
    int time = 0;
    int mmr = 0;
    int goals = 0;
    int assists = 0;
    int saves = 0;
    int shots = 0;
    int scoreTotal = -1;
    Clock::time_point lastGoal{};
    bool lastGoalWasLocal = false;
    Clock::time_point startedAt{};
    Clock::time_point endedAt{};
    double ballSpeed = 0.0;
    std::vector<Player> players;
};

struct Match {
    std::string playlist;
    std::string result;
    std::string score;
    int goals = 0;
    int assists = 0;
    int saves = 0;
    int shots = 0;
    std::string at;
};

std::filesystem::path LocalData() {
    wchar_t path[32768]{};
    const DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", path,
                                                 static_cast<DWORD>(std::size(path)));
    return count ? std::filesystem::path(path) / L"RocketSwapRS" : std::filesystem::path();
}

std::filesystem::path StatePath() { return LocalData() / L"tracker.tsv"; }

bool ClearLegacyNameplates() {
    wchar_t programData[32768]{};
    if (!GetEnvironmentVariableW(L"PROGRAMDATA", programData,
                                 static_cast<DWORD>(std::size(programData)))) return false;
    const auto outputFolder = std::filesystem::path(programData) / L"RocketSwapRS";
    std::error_code error;
    std::filesystem::create_directories(outputFolder, error);
    if (error) return false;
    const auto oldNameplates = outputFolder / L"RocketSwapNameplates.tsv";
    std::ofstream clear(oldNameplates, std::ios::binary | std::ios::trunc);
    if (!clear) return false;
    clear << "0\n";
    clear.close();
    if (!clear) return false;
    std::filesystem::remove(LocalData() / L"nameplate-output-path.txt", error);
    return true;
}

std::filesystem::path ExecutableFolder() {
    wchar_t path[32768]{};
    const DWORD count = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    return count ? std::filesystem::path(path).parent_path() : std::filesystem::path();
}

std::string Clean(std::string value) {
    std::replace(value.begin(), value.end(), '\t', ' ');
    std::replace(value.begin(), value.end(), '\r', ' ');
    std::replace(value.begin(), value.end(), '\n', ' ');
    return value;
}

int Number(const Json& object, const char* key) {
    const auto it = object.find(key);
    if (it == object.end() || it->is_null()) return 0;
    try {
        if (it->is_number_integer()) return it->get<int>();
        if (it->is_number_float()) return static_cast<int>(it->get<double>());
        if (it->is_string()) return std::stoi(it->get<std::string>());
    } catch (...) {}
    return 0;
}

double Decimal(const Json& object, const char* key) {
    const auto it = object.find(key);
    if (it == object.end() || it->is_null()) return 0.0;
    try {
        if (it->is_number()) return it->get<double>();
        if (it->is_string()) return std::stod(it->get<std::string>());
    } catch (...) {}
    return 0.0;
}

bool Flag(const Json& object, const char* key) {
    const auto it = object.find(key);
    if (it == object.end() || it->is_null()) return false;
    if (it->is_boolean()) return it->get<bool>();
    if (it->is_number_integer()) return it->get<int>() != 0;
    if (it->is_string()) {
        const std::string value = it->get<std::string>();
        return value == "true" || value == "True" || value == "1";
    }
    return false;
}

std::string Text(const Json& object, const char* key) {
    const auto it = object.find(key);
    if (it == object.end() || it->is_null()) return {};
    if (it->is_string()) return it->get<std::string>();
    return it->dump();
}

std::string Timestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm local{};
    localtime_s(&local, &time);
    std::ostringstream out;
    out << std::put_time(&local, "%Y-%m-%dT%H:%M:%S");
    return out.str();
}

bool TakeJsonObject(std::string& pending, std::string& value) {
    const std::size_t start = pending.find_first_of("{[");
    if (start == std::string::npos) {
        if (pending.size() > 1024 * 1024) pending.clear();
        return false;
    }
    bool quoted = false;
    bool escaped = false;
    int depth = 0;
    for (std::size_t index = start; index < pending.size(); ++index) {
        const char c = pending[index];
        if (quoted) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '"') quoted = false;
            continue;
        }
        if (c == '"') quoted = true;
        else if (c == '{' || c == '[') ++depth;
        else if ((c == '}' || c == ']') && --depth == 0) {
            value = pending.substr(start, index + 1 - start);
            pending.erase(0, index + 1);
            return true;
        }
    }
    if (start) pending.erase(0, start);
    return false;
}

bool ConfigureStatsApiFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input && std::filesystem::exists(path)) return false;
    const std::string original((std::istreambuf_iterator<char>(input)), {});
    if (input.bad()) return false;
    input.close();
    if (original.find('\0') != std::string::npos) return false;
    const auto updated = EditStatsApiConfig(original,
        !std::filesystem::exists(LocalData() / L"overlay-config-reverted"));
    // Avoid replacing Rocket League's protected config when it is already
    // correct. This also prevents a harmless setup check from blocking launch.
    if (updated == original) return true;

    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) return false;
    if (std::filesystem::exists(path)) {
        const auto backup = path.wstring() + L".rocketswap-backup";
        if (!std::filesystem::exists(backup) &&
            !std::filesystem::copy_file(path, backup, std::filesystem::copy_options::none, ec)) return false;
    }
    const auto temporary = path.wstring() + L".rocketswap_tmp";
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    output << updated;
    output.close();
    return output && MoveFileExW(temporary.c_str(), path.c_str(),
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

std::filesystem::path UserStatsApiPath() {
    PWSTR documents = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents))) return {};
    const auto path = std::filesystem::path(documents) / L"My Games" / L"Rocket League" /
        L"TAGame" / L"Config" / L"TAStatsAPI.ini";
    CoTaskMemFree(documents);
    return path;
}

std::wstring WideUtf8(const std::string& value) {
    if (value.empty()) return {};
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                          static_cast<int>(value.size()), nullptr, 0);
    if (count <= 0) return {};
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                        static_cast<int>(value.size()), result.data(), count);
    return result;
}

bool IsRocketLeagueForeground(HWND& foreground) {
    foreground = GetForegroundWindow();
    if (!foreground) return false;
    DWORD processId = 0;
    GetWindowThreadProcessId(foreground, &processId);
    if (!processId) return false;
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (process) {
        wchar_t path[32768]{};
        DWORD length = static_cast<DWORD>(std::size(path));
        const bool queried = QueryFullProcessImageNameW(process, 0, path, &length) != FALSE;
        CloseHandle(process);
        if (queried)
            return _wcsicmp(std::filesystem::path(path).filename().c_str(),
                            L"RocketLeague.exe") == 0;
    }
    // Some game security configurations deny path queries. The process
    // snapshot still exposes the executable name for the foreground PID.
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool isGame = false;
    if (Process32FirstW(snapshot, &entry)) {
        do {
            if (entry.th32ProcessID == processId) {
                isGame = _wcsicmp(entry.szExeFile, L"RocketLeague.exe") == 0;
                break;
            }
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return isGame;
}

bool RocketLeagueForeground(RECT& bounds) {
    HWND foreground = nullptr;
    if (!IsRocketLeagueForeground(foreground)) return false;
    // Use the drawable client area. GetWindowRect includes the resize border
    // in windowed/borderless modes and shifts every overlay by several pixels.
    RECT client{};
    POINT origin{};
    if (!GetClientRect(foreground, &client) || !ClientToScreen(foreground, &origin)) return false;
    bounds = {origin.x, origin.y, origin.x + client.right, origin.y + client.bottom};
    return bounds.right > bounds.left && bounds.bottom > bounds.top;
}

bool RocketLeagueWindowForeground(RECT& bounds) {
    HWND foreground = nullptr;
    if (!IsRocketLeagueForeground(foreground)) return false;
    // The profile-picture calibration was measured against the full-screen
    // ChallengeCompleted host. Keep that overlay on the outer game window so
    // its calibrated conversion (32 px right / 40 px down at 1920x1080 with
    // 85% interface scale) is not changed by client-area borders.
    return GetWindowRect(foreground, &bounds) != FALSE &&
           bounds.right > bounds.left && bounds.bottom > bounds.top;
}

// ChallengeCompleted's scoreboard layout, expressed in game-window pixels.
// Magic Rank and custom avatars must share this one calculation or they drift
// into different rows as the lobby changes between 1v1/2v2/3v3/4v4.
struct NativeScoreboardLayout {
    double iconX = 0.0;
    double topY = 0.0;
    double rowH = 0.0;
    double headerH = 0.0;
    double gapH = 0.0;
    double modeOffset = 0.0;
    double modeNudgeY = 0.0;
    double combinedScale = 1.0;
    int iconPx = 4;
};

NativeScoreboardLayout ScoreboardLayout(int width, int height, double interfaceScale,
                                        double displayScale, int teamSize,
                                        bool firstOpenOffset = false) {
    NativeScoreboardLayout result;
    result.combinedScale = interfaceScale * displayScale;
    const double displayBorder = (1.0 - displayScale) * 0.5;
    constexpr double top = 0.1791 + 0.08483 - 0.002;
    constexpr double iconX = 0.17278;
    result.topY = height * (displayBorder +
        (0.5 + (top - 0.5) * interfaceScale) * displayScale);
    result.iconX = width * (displayBorder +
        (0.5 + (iconX - 0.5) * interfaceScale) * displayScale -
        (1.0 - interfaceScale) * 0.0012 * displayScale);
    if (firstOpenOffset)
        result.iconX += width * 0.02 * result.combinedScale;

    result.rowH = height * 0.053 * result.combinedScale;
    result.headerH = height * 0.056 * result.combinedScale;
    const int modeRows = 3 - teamSize;
    result.modeOffset = modeRows * result.rowH * 1.10;
    const double modeSlots = std::abs(modeRows);
    const double modeNudgePct = teamSize > 3 ? -0.0010 :
                                teamSize == 2 ? 0.0008 :
                                teamSize == 1 ? 0.0002 : 0.0;
    result.modeNudgeY = modeSlots * height * modeNudgePct * (1.0 - interfaceScale);
    double gapDelta = (teamSize - 3) * 0.005;
    if (teamSize > 3) gapDelta -= (1.0 - interfaceScale) * 0.0038;
    if (teamSize == 2) gapDelta += (1.0 - interfaceScale) * 0.0036;
    if (teamSize == 1) gapDelta += (1.0 - interfaceScale) * 0.0090;
    result.gapH = height * (0.03 * result.combinedScale + gapDelta);
    result.iconPx = std::max(4, static_cast<int>(std::lround(
        height * 0.057 * result.combinedScale)));
    return result;
}

double ScoreboardRowCenter(const NativeScoreboardLayout& layout, int team, int row,
                           std::size_t blueCount) {
    double center = layout.topY + layout.modeOffset + layout.modeNudgeY + layout.headerH +
                    (static_cast<double>(row) + 0.5) * layout.rowH;
    if (team == 1)
        center += blueCount * layout.rowH + layout.gapH + layout.headerH;
    return center;
}

int RankBarMargin(int iconPx) {
    return std::max(1, static_cast<int>(std::lround(iconPx * 3.0 / 90.0)));
}
int RankBarWidth(int iconPx) {
    return std::max(static_cast<int>(std::lround(iconPx * 8.0 / 90.0)),
                    static_cast<int>(std::lround(iconPx / 3.0)));
}
int RankBarHeight(int iconPx) {
    return std::max(static_cast<int>(std::lround(iconPx * 3.0 / 90.0)),
                    static_cast<int>(std::lround(iconPx / 9.0)));
}
int RankBarGap(int iconPx) {
    return std::max(static_cast<int>(std::lround(iconPx * 2.0 / 90.0)),
                    static_cast<int>(std::lround(iconPx / 16.0)));
}

double ScoreboardAvatarLeft(const NativeScoreboardLayout& layout, int height) {
    const double gap = layout.iconPx * 0.16 + height * 0.0005;
    return layout.iconX + layout.iconPx * 0.5 + RankBarMargin(layout.iconPx) +
           RankBarWidth(layout.iconPx) + gap;
}

// Shared placement settings for the remaining scoreboard overlays.
struct ScoreboardSettings {
    double scale = 1.0;
    double displayScale = 1.0;
    int keyboardScoreboardVk = VK_TAB;
    WORD controllerScoreboardButton = XINPUT_GAMEPAD_BACK;
};

ScoreboardSettings LoadScoreboardSettings() {
    ScoreboardSettings config;
    std::ifstream input(LocalData() / L"Profiles" / L"interface.tsv", std::ios::binary);
    if (!input) input.open(LocalData() / L"Profiles" / L"avatar.tsv", std::ios::binary);
    std::string line;
    if (!std::getline(input, line)) return config;
    std::vector<std::string> fields;
    std::size_t offset = 0;
    while (true) {
        const std::size_t tab = line.find('\t', offset);
        fields.push_back(line.substr(offset, tab == std::string::npos ? tab : tab - offset));
        if (tab == std::string::npos) break;
        offset = tab + 1;
    }
    if (fields.size() < 3) return config;
    if (fields.size() >= 4) {
        try { config.scale = std::clamp(std::stod(fields[3]), 0.5, 1.0); } catch (...) {}
    }
    if (fields.size() >= 7) {
        try { config.displayScale = std::clamp(std::stod(fields[6]), 0.9, 1.0); } catch (...) {}
    }
    if (fields.size() >= 8) {
        try { config.keyboardScoreboardVk = std::clamp(std::stoi(fields[7]), 1, 255); } catch (...) {}
    }
    if (fields.size() >= 9) {
        try {
            const int button = std::stoi(fields[8]);
            if (button > 0 && button <= 0xffff)
                config.controllerScoreboardButton = static_cast<WORD>(button);
        } catch (...) {}
    }
    // Older builds wrote the implicit 0.75 default without a scale selector.
    // Reference-app calibration starts at Rocket League's 100% interface scale.
    if (fields.size() < 7 && std::abs(config.scale - 0.75) < 0.001) config.scale = 1.0;
    return config;
}

bool ScoreboardHeld(const ScoreboardSettings& config) {
    if (config.keyboardScoreboardVk > 0 &&
        (GetAsyncKeyState(config.keyboardScoreboardVk) & 0x8000) != 0) return true;
    if (config.controllerScoreboardButton == 0) return false;
    const auto buttons = rs::backend::ControllerButtonsForBindings({config.controllerScoreboardButton});
    return std::find(buttons.begin(), buttons.end(), config.controllerScoreboardButton) != buttons.end();
}

bool ScoreboardVisible(const Live& live, const ScoreboardSettings& config) {
    return live.active && ScoreboardHeld(config);
}

// ---------------------------------------------------------------------------
// In-game Scoreboard overlay, painted with GDI+ into a layered window and
// styled to match RocketSwap: per-team blue/orange sections, a right-aligned
// Peak | Scr | G | A | Sv | Sh grid, real ranks from the rank provider.
// ---------------------------------------------------------------------------

struct OverlayEntry {
    bool enabled = false;
    float opacity = 0.92f;
    float scale = 1.0f;
    float posX = 0.02f;
    float posY = 0.03f;
    int ratingMode = 2;  // current, peak, both
    int peakScope = 0;   // match playlist or highest ranked playlist
};

// Reads one overlay's saved settings from overlays.tsv (written by OverlayService).
OverlayEntry LoadOverlayEntry(const std::string& wantName) {
    OverlayEntry entry;
    std::ifstream input(LocalData() / L"overlays.tsv", std::ios::binary);
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> f;
        std::size_t p = 0;
        while (true) {
            const std::size_t t = line.find('\t', p);
            f.push_back(line.substr(p, t == std::string::npos ? t : t - p));
            if (t == std::string::npos) break;
            p = t + 1;
        }
        if (f.size() >= 6 && CanonicalOverlayName(f[0]) == CanonicalOverlayName(wantName)) {
            try {
                entry.enabled = f[1] == "1";
                entry.opacity = std::stof(f[2]);
                entry.scale = std::stof(f[3]);
                entry.posX = std::clamp(std::stof(f[4]), 0.0f, 1.0f);
                entry.posY = std::clamp(std::stof(f[5]), 0.0f, 1.0f);
                if (f.size() >= 7) entry.ratingMode = std::clamp(std::stoi(f[6]), 0, 2);
                if (f.size() >= 8) entry.peakScope = std::clamp(std::stoi(f[7]), 0, 1);
            } catch (...) {}
            break;
        }
    }
    return entry;
}

std::string ScoreboardMode(const Live& live) {
    const auto mode = RankedMode(live.playlistId);
    if (!mode.empty()) return mode;
    int blue = 0, orange = 0;
    for (const auto& p : live.players) (p.team == 0 ? blue : orange)++;
    const int team = std::max(blue, orange);
    if (team >= 3) return "3v3";
    if (team == 2) return "2v2";
    return "1v1";
}

void FillRound(Gdiplus::Graphics& g, const Gdiplus::Color& color, float x, float y, float w,
               float h, float r) {
    const float d = 2 * r;
    Gdiplus::GraphicsPath path;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
    Gdiplus::SolidBrush brush(color);
    g.FillPath(&brush, &path);
}

void DrawTextGdi(Gdiplus::Graphics& g, const std::wstring& text, const Gdiplus::Font& font,
                 const Gdiplus::Color& color, float x, float y, float w, float h,
                 Gdiplus::StringAlignment align) {
    Gdiplus::SolidBrush brush(color);
    Gdiplus::StringFormat sf;
    sf.SetAlignment(align);
    sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    Gdiplus::RectF rect(x, y, w, h);
    g.DrawString(text.c_str(), -1, &font, rect, &sf, &brush);
}

int RankDivision(const std::string& label) {
    const std::size_t marker = label.rfind(" D");
    if (marker == std::string::npos || marker + 2 >= label.size()) return 0;
    const char digit = label[marker + 2];
    return digit >= '1' && digit <= '4' ? digit - '0' : 0;
}

int RankIconIndex(const std::string& label) {
    if (label.rfind("SSL", 0) == 0) return 22;
    auto numbered = [&](const char* prefix, int base) {
        const std::size_t length = std::char_traits<char>::length(prefix);
        if (label.rfind(prefix, 0) != 0 || label.size() <= length) return -1;
        const char digit = label[length];
        return digit >= '1' && digit <= '3' ? base + (digit - '0') : -1;
    };
    if (const int value = numbered("GC", 18); value >= 0) return value;
    if (const int value = numbered("Dia", 12); value >= 0) return value;
    if (const int value = numbered("C", 15); value >= 0) return value;
    if (const int value = numbered("P", 9); value >= 0) return value;
    if (const int value = numbered("G", 6); value >= 0) return value;
    if (const int value = numbered("S", 3); value >= 0) return value;
    if (const int value = numbered("B", 0); value >= 0) return value;
    return 0;
}

std::string RankTierLabel(const std::string& label) {
    const std::size_t marker = label.rfind(" D");
    return marker == std::string::npos ? label : label.substr(0, marker);
}

unsigned RocketSwapRankColor(unsigned rgb) {
    // Keep each tier recognizable while shifting the palette toward
    // RocketSwap's cooler blue-violet overlay language.
    const unsigned r = std::min(255u, (((rgb >> 16) & 0xffu) * 3u + 92u) / 4u);
    const unsigned g = std::min(255u, (((rgb >> 8) & 0xffu) * 3u + 176u) / 4u);
    const unsigned b = std::min(255u, ((rgb & 0xffu) * 3u + 238u) / 4u);
    return (r << 16) | (g << 8) | b;
}

class MagicRankOverlay {
public:
    explicit MagicRankOverlay(bool platformsOnly = false) : platformsOnly_(platformsOnly) {}
    ~MagicRankOverlay() { Reset(); }

    void Hide() { if (window_) ShowWindow(window_, SW_HIDE); }

    void Sync(const Live& live) {
        const OverlayEntry cfg = LoadOverlayEntry(platformsOnly_ ? "Player Platforms" : "Magic Rank");
        const ScoreboardSettings placement = LoadScoreboardSettings();
        RECT game{};
        const bool scoreboard = cfg.enabled && !live.players.empty() &&
            RocketLeagueWindowForeground(game) && ScoreboardVisible(live, placement);
        if (!scoreboard) {
            scoreboardWasHeld_ = false;
            if (!live.active) {
                firstScoreboardOpen_ = true;
                firstOpenOffset_ = false;
            }
            Hide();
            return;
        }
        if (!scoreboardWasHeld_) {
            firstOpenOffset_ = firstScoreboardOpen_;
            firstScoreboardOpen_ = false;
        }
        scoreboardWasHeld_ = true;
        if (Clock::now() - lastPaint_ < std::chrono::milliseconds(100)) return;
        lastPaint_ = Clock::now();
        Paint(live, cfg, placement, game);
    }

private:
    struct RankedPlayer {
        const Player* player = nullptr;
        RankInfo rank;
    };

    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        return DefWindowProcW(window, message, wParam, lParam);
    }

    bool EnsureWindow() {
        if (window_) return true;
        WNDCLASSEXW cls{sizeof(cls)};
        cls.lpfnWndProc = WindowProc;
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpszClassName = platformsOnly_ ? L"RocketSwapPlatformOverlay" : L"RocketSwapMagicRankOverlay";
        RegisterClassExW(&cls);
        window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
                                      WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                  cls.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr,
                                  nullptr, cls.hInstance, nullptr);
        return window_ != nullptr;
    }

    void Reset() {
        if (window_) DestroyWindow(window_);
        window_ = nullptr;
    }

    void Paint(const Live& live, const OverlayEntry& cfg, const ScoreboardSettings& scales,
               const RECT& game) {
        if (!EnsureWindow()) return;
        std::vector<const Player*> blue;
        std::vector<const Player*> orange;
        for (const auto& player : live.players)
            (player.team == 0 ? blue : orange).push_back(&player);
        auto byScore = [](const Player* a, const Player* b) { return a->score > b->score; };
        std::stable_sort(blue.begin(), blue.end(), byScore);
        std::stable_sort(orange.begin(), orange.end(), byScore);

        const std::string mode = ScoreboardMode(live);
        std::vector<RankedPlayer> ranked;
        ranked.reserve(live.players.size());
        auto collectRanks = [&](const std::vector<const Player*>& team) {
            for (const Player* player : team) {
                // ChallengeCompleted intentionally omits bots because they do
                // not have a platform profile or a real competitive rank.
                if (player->bot) continue;
                RankInfo rank = Ranks().Lookup(player->name, player->primaryId, mode);
                // Do not draw the temporary '?' emblem while ratings load.
                if (rank.loaded && !rank.ranked) {
                    rank.label = "Unranked";
                    rank.rgb = 0x8A93A0;
                }
                ranked.push_back({player, std::move(rank)});
            }
        };
        if (!platformsOnly_) {
            collectRanks(blue);
            collectRanks(orange);
            if (ranked.empty()) { Hide(); return; }
        } else if (std::none_of(live.players.begin(), live.players.end(), [](const Player& player) {
            return !player.bot && PlatformFromPrimaryId(player.primaryId) != PlayerPlatform::Unknown;
        })) { Hide(); return; }

        const int width = game.right - game.left;
        const int height = game.bottom - game.top;
        if (width <= 0 || height <= 0) { Hide(); return; }
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HDC screen = GetDC(nullptr);
        HBITMAP dib = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dib || !bits) {
            if (dib) DeleteObject(dib);
            ReleaseDC(nullptr, screen);
            Hide();
            return;
        }
        ZeroMemory(bits, static_cast<std::size_t>(width) * height * 4);
        HDC memory = CreateCompatibleDC(screen);
        HGDIOBJ previous = SelectObject(memory, dib);

        const double interfaceScale = scales.scale;
        const double displayScale = scales.displayScale;
        const int teamSize = std::clamp(static_cast<int>(std::max(blue.size(), orange.size())), 1, 4);
        const NativeScoreboardLayout layout = ScoreboardLayout(
            width, height, interfaceScale, displayScale, teamSize);
        Gdiplus::Bitmap surface(width, height, width * 4, PixelFormat32bppARGB,
                                static_cast<BYTE*>(bits));
        Gdiplus::Graphics graphics(&surface);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        const float rankScale = platformsOnly_ ? LoadOverlayEntry("Magic Rank").scale : cfg.scale;
        const float emblem = static_cast<float>(layout.iconPx * rankScale * 0.62);
        const float platformSide = static_cast<float>(layout.iconPx * cfg.scale * 0.46);
        const float rankCenterX = static_cast<float>(ScoreboardAvatarLeft(layout, height) -
            (emblem * 0.5 + RankBarMargin(layout.iconPx) +
             RankBarWidth(layout.iconPx) + height * 0.012 * layout.combinedScale));

        bool drewIcon = false;
        auto drawTeam = [&](const std::vector<const Player*>& team, int teamNumber) {
            for (std::size_t row = 0; row < team.size(); ++row) {
                const Player* player = team[row];
                const auto found = std::find_if(ranked.begin(), ranked.end(),
                    [&](const RankedPlayer& entry) { return entry.player == player; });
                const double cy = ScoreboardRowCenter(
                    layout, teamNumber, static_cast<int>(row), blue.size());
                if (platformsOnly_) {
                    if (player->bot) continue;
                    const float cx = rankCenterX - emblem * 0.5f - platformSide * 0.5f -
                                     static_cast<float>(layout.iconPx * 0.15);
                    if (Gdiplus::Image* icon = PlatformIcon(PlatformFromPrimaryId(player->primaryId))) {
                        graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                        graphics.DrawImage(icon, Gdiplus::RectF(cx - platformSide * 0.5f,
                            static_cast<float>(cy) - platformSide * 0.5f, platformSide, platformSide));
                        drewIcon = true;
                    }
                } else if (found != ranked.end()) {
                    drewIcon |= DrawRankIcon(graphics, rankCenterX, static_cast<float>(cy), emblem, found->rank);
                }
            }
        };
        drawTeam(blue, 0);
        drawTeam(orange, 1);

        if (!drewIcon) {
            SelectObject(memory, previous); DeleteDC(memory); DeleteObject(dib);
            ReleaseDC(nullptr, screen); Hide(); return;
        }

        BYTE* pixels = static_cast<BYTE*>(bits);
        for (std::size_t i = 0, count = static_cast<std::size_t>(width) * height; i < count; ++i) {
            const unsigned alpha = pixels[i * 4 + 3];
            pixels[i * 4] = static_cast<BYTE>(pixels[i * 4] * alpha / 255);
            pixels[i * 4 + 1] = static_cast<BYTE>(pixels[i * 4 + 1] * alpha / 255);
            pixels[i * 4 + 2] = static_cast<BYTE>(pixels[i * 4 + 2] * alpha / 255);
        }
        POINT destination{game.left, game.top};
        POINT source{};
        SIZE size{width, height};
        BLENDFUNCTION blend{AC_SRC_OVER, 0,
            static_cast<BYTE>(std::clamp(cfg.opacity, 0.2f, 1.0f) * 255), AC_SRC_ALPHA};
        UpdateLayeredWindow(window_, screen, &destination, &size, memory, &source, 0, &blend,
                            ULW_ALPHA);
        SetWindowPos(window_, HWND_TOPMOST, game.left, game.top, width, height,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        SelectObject(memory, previous);
        DeleteDC(memory);
        DeleteObject(dib);
        ReleaseDC(nullptr, screen);
    }

    Gdiplus::Image* PlatformIcon(PlayerPlatform platform) {
        if (platform == PlayerPlatform::Unknown) return nullptr;
        const auto index = static_cast<std::size_t>(platform) - 1;
        if (!platformIcons_[index]) {
            static constexpr const wchar_t* files[] = {
                L"pc.png", L"playstation.png", L"xbox.png", L"nintendoswitch.png"};
            const auto path = ExecutableFolder() / L"assets" / L"images" / L"platforms" / files[index];
            auto image = std::make_unique<Gdiplus::Image>(path.c_str(), FALSE);
            if (image->GetLastStatus() == Gdiplus::Ok) platformIcons_[index] = std::move(image);
        }
        return platformIcons_[index].get();
    }

    Gdiplus::Image* RankIcon(const RankInfo& rank) {
        if (!rank.loaded || rank.label.empty()) return nullptr;
        const int index = RankIconIndex(rank.label);
        if (index < 0 || index > 22 || (rank.ranked && index == 0)) return nullptr;
        if (!rankIcons_[static_cast<std::size_t>(index)]) {
            const std::wstring filename = (index < 10 ? L"0" : L"") +
                                          std::to_wstring(index) + L".png";
            const std::filesystem::path path =
                ExecutableFolder() / L"assets" / L"images" / L"magic-rank" / L"tiers" / filename;
            auto image = std::make_unique<Gdiplus::Image>(path.c_str(), FALSE);
            if (image->GetLastStatus() == Gdiplus::Ok && image->GetWidth() > 0 && image->GetHeight() > 0)
                rankIcons_[static_cast<std::size_t>(index)] = std::move(image);
        }
        return rankIcons_[static_cast<std::size_t>(index)].get();
    }

    bool DrawRankIcon(Gdiplus::Graphics& graphics, float cx, float cy, float side,
                      const RankInfo& rank) {
        Gdiplus::Image* image = RankIcon(rank);
        if (!image) return false;
        graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        const float imageWidth = side * static_cast<float>(image->GetWidth()) / image->GetHeight();
        if (graphics.DrawImage(image, Gdiplus::RectF(cx - imageWidth * 0.5f, cy - side * 0.5f,
                                                  imageWidth, side)) != Gdiplus::Ok) return false;

        const int division = RankDivision(rank.label);
        if (division <= 0) return true;
        const int iconPx = std::max(4, static_cast<int>(std::lround(side)));
        const float margin = static_cast<float>(RankBarMargin(iconPx));
        const float barW = static_cast<float>(RankBarWidth(iconPx));
        const float barH = static_cast<float>(RankBarHeight(iconPx));
        const float barGap = static_cast<float>(RankBarGap(iconPx));
        const float barX = cx + side * 0.5f + margin;
        const float totalH = 4.0f * barH + 3.0f * barGap;
        const unsigned tone = RocketSwapRankColor(rank.rgb);
        const int tier = RankIconIndex(rank.label);
        const int divisionStyle = std::clamp((tier - 1) / 3 + 1, 1, 7);
        const BYTE r = static_cast<BYTE>((tone >> 16) & 0xff);
        const BYTE g = static_cast<BYTE>((tone >> 8) & 0xff);
        const BYTE b = static_cast<BYTE>(tone & 0xff);
        for (int level = 4; level >= 1; --level) {
            const int index = 4 - level;
            const float y = cy - totalH * 0.5f + index * (barH + barGap);
            const bool active = level <= division;
            const int textureIndex = active ? divisionStyle : 0;
            if (!divisionIcons_[textureIndex]) {
                const auto path = ExecutableFolder() / L"assets" / L"images" / L"magic-rank" /
                    L"divisions" / (std::to_wstring(textureIndex) + L".png");
                auto texture = std::make_unique<Gdiplus::Image>(path.c_str(), FALSE);
                if (texture->GetLastStatus() == Gdiplus::Ok) divisionIcons_[textureIndex] = std::move(texture);
            }
            if (divisionIcons_[textureIndex] && graphics.DrawImage(divisionIcons_[textureIndex].get(),
                    Gdiplus::RectF(barX, y, barW, barH)) == Gdiplus::Ok) continue;
            FillRound(graphics, Gdiplus::Color(176, 16, 22, 34),
                      barX - 1.0f, y - 1.0f, barW + 2.0f, barH + 2.0f,
                      std::max(1.0f, barH * 0.45f));
            FillRound(graphics, active ? Gdiplus::Color(245, r, g, b)
                                       : Gdiplus::Color(92, 137, 148, 167),
                      barX, y, barW, barH, std::max(1.0f, barH * 0.45f));
        }
        return true;
    }

    HWND window_ = nullptr;
    bool platformsOnly_ = false;
    std::array<std::unique_ptr<Gdiplus::Image>, 4> platformIcons_{};
    std::array<std::unique_ptr<Gdiplus::Image>, 23> rankIcons_{};
    std::array<std::unique_ptr<Gdiplus::Image>, 8> divisionIcons_{};
    bool scoreboardWasHeld_ = false;
    bool firstScoreboardOpen_ = true;
    bool firstOpenOffset_ = false;
    Clock::time_point lastPaint_{};
};

// Current and peak MMR beside each native scoreboard name. This window shares
// Magic Rank's row calculation while keeping Rocket League's names unchanged.
class PeakMmrOverlay {
public:
    ~PeakMmrOverlay() { Reset(); }
    void Hide() { if (window_) ShowWindow(window_, SW_HIDE); }

    void Sync(const Live& live) {
        const OverlayEntry cfg = LoadOverlayEntry("Scoreboard MMR");
        const ScoreboardSettings placement = LoadScoreboardSettings();
        RECT game{};
        const bool scoreboard = cfg.enabled && !live.players.empty() &&
            RocketLeagueWindowForeground(game) && ScoreboardVisible(live, placement);
        if (!scoreboard) {
            scoreboardWasHeld_ = false;
            if (!live.active) { firstScoreboardOpen_ = true; firstOpenOffset_ = false; }
            Hide();
            return;
        }
        if (!scoreboardWasHeld_) {
            firstOpenOffset_ = firstScoreboardOpen_;
            firstScoreboardOpen_ = false;
        }
        scoreboardWasHeld_ = true;
        if (Clock::now() - lastPaint_ < std::chrono::milliseconds(100)) return;
        lastPaint_ = Clock::now();
        Paint(live, cfg, placement, game);
    }

private:
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        return DefWindowProcW(window, message, wParam, lParam);
    }
    bool EnsureWindow() {
        if (window_) return true;
        WNDCLASSEXW cls{sizeof(cls)};
        cls.lpfnWndProc = WindowProc;
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpszClassName = L"RocketSwapPeakMmrOverlay";
        RegisterClassExW(&cls);
        window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
                                      WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                  cls.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr,
                                  nullptr, cls.hInstance, nullptr);
        return window_ != nullptr;
    }
    void Reset() { if (window_) DestroyWindow(window_); window_ = nullptr; }

    void Paint(const Live& live, const OverlayEntry& cfg, const ScoreboardSettings& scales,
               const RECT& game) {
        if (!EnsureWindow()) return;
        std::vector<const Player*> blue, orange;
        for (const auto& player : live.players)
            (player.team == 0 ? blue : orange).push_back(&player);
        auto byScore = [](const Player* a, const Player* b) { return a->score > b->score; };
        std::stable_sort(blue.begin(), blue.end(), byScore);
        std::stable_sort(orange.begin(), orange.end(), byScore);

        const int width = game.right - game.left, height = game.bottom - game.top;
        if (width <= 0 || height <= 0) { Hide(); return; }
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width; info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HDC screen = GetDC(nullptr);
        HBITMAP dib = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dib || !bits) { if (dib) DeleteObject(dib); ReleaseDC(nullptr, screen); Hide(); return; }
        ZeroMemory(bits, static_cast<std::size_t>(width) * height * 4);
        HDC memory = CreateCompatibleDC(screen);
        HGDIOBJ previous = SelectObject(memory, dib);

        const int teamSize = std::clamp(static_cast<int>(std::max(blue.size(), orange.size())), 1, 4);
        const NativeScoreboardLayout layout = ScoreboardLayout(
            width, height, scales.scale, scales.displayScale, teamSize);
        Gdiplus::Bitmap surface(width, height, width * 4, PixelFormat32bppARGB,
                                static_cast<BYTE*>(bits));
        Gdiplus::Graphics graphics(&surface);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        Gdiplus::FontFamily family(L"Bahnschrift");
        const float textSize = std::max(12.0f, static_cast<float>(layout.iconPx * 0.24 * cfg.scale));
        Gdiplus::Font textFont(&family, textSize, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        const float textRight = static_cast<float>(width *
            ((1.0 - scales.displayScale) * 0.5 +
             (0.5 + (0.429 - 0.5) * scales.scale) * scales.displayScale) -
            layout.iconPx * 0.35);
        const float textWidth = static_cast<float>(width * 0.078 * layout.combinedScale);
        const float textH = std::max(20.0f, static_cast<float>(layout.rowH * 0.70));
        const std::string mode = ScoreboardMode(live);
        bool drewRating = false;

        auto drawTeam = [&](const std::vector<const Player*>& team, int teamNumber) {
            for (std::size_t row = 0; row < team.size(); ++row) {
                const Player* player = team[row];
                if (player->bot) continue;
                const RankInfo rank = Ranks().Lookup(player->name, player->primaryId, mode,
                                                     cfg.peakScope == 1);
                const int current = player->mmr > 0 ? player->mmr : rank.mmr;
                const float cy = static_cast<float>(ScoreboardRowCenter(
                    layout, teamNumber, static_cast<int>(row), blue.size()));
                const std::wstring label = ScoreboardRatingLabel(cfg.ratingMode, current, rank.peak,
                    rank.unavailable, rank.cached && player->mmr <= 0 && rank.mmr > 0);
                if (label.empty()) continue;
                drewRating = true;
                const float x = textRight - textWidth;
                const float y = cy - textH * 0.5f;
                DrawTextGdi(graphics, label, textFont, Gdiplus::Color(205, 2, 5, 14),
                            x + 1.0f, y + 1.0f, textWidth, textH,
                            Gdiplus::StringAlignmentFar);
                DrawTextGdi(graphics, label, textFont,
                            cfg.ratingMode == 1 ? Gdiplus::Color(250, 208, 190, 255)
                                                : Gdiplus::Color(250, 230, 238, 255),
                            x, y, textWidth, textH, Gdiplus::StringAlignmentFar);
            }
        };
        drawTeam(blue, 0); drawTeam(orange, 1);
        if (!drewRating) {
            SelectObject(memory, previous); DeleteDC(memory); DeleteObject(dib);
            ReleaseDC(nullptr, screen); Hide(); return;
        }

        BYTE* pixels = static_cast<BYTE*>(bits);
        for (std::size_t i = 0, count = static_cast<std::size_t>(width) * height; i < count; ++i) {
            const unsigned alpha = pixels[i * 4 + 3];
            pixels[i * 4] = static_cast<BYTE>(pixels[i * 4] * alpha / 255);
            pixels[i * 4 + 1] = static_cast<BYTE>(pixels[i * 4 + 1] * alpha / 255);
            pixels[i * 4 + 2] = static_cast<BYTE>(pixels[i * 4 + 2] * alpha / 255);
        }
        POINT destination{game.left, game.top}, source{}; SIZE size{width, height};
        BLENDFUNCTION blend{AC_SRC_OVER, 0,
            static_cast<BYTE>(std::clamp(cfg.opacity, 0.2f, 1.0f) * 255), AC_SRC_ALPHA};
        UpdateLayeredWindow(window_, screen, &destination, &size, memory, &source, 0, &blend, ULW_ALPHA);
        SetWindowPos(window_, HWND_TOPMOST, game.left, game.top, width, height,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        SelectObject(memory, previous); DeleteDC(memory); DeleteObject(dib); ReleaseDC(nullptr, screen);
    }

    HWND window_ = nullptr;
    bool scoreboardWasHeld_ = false;
    bool firstScoreboardOpen_ = true;
    bool firstOpenOffset_ = false;
    Clock::time_point lastPaint_{};
};

// Per-playlist ranked session overlay, using confirmed results and rating snapshots.
class SessionStatsOverlay {
public:
    ~SessionStatsOverlay() { Reset(); }
    void Hide() { if (window_) ShowWindow(window_, SW_HIDE); }

    void Finished(const Live& live, const std::string& key, int winner) {
        session_.Account(live.primaryId);
        const auto mode = RankedMode(live.playlistId);
        if (!live.localIdentified || live.primaryId.empty() || live.replay ||
            !session_.Complete(key, mode, live.team, winner)) return;
        auto& refresh = refreshes_[mode];
        refresh.until = Clock::now() + std::chrono::seconds(120);
        refresh.settle = Clock::now() + std::chrono::seconds(30);
        refresh.next = Clock::time_point{};
        refresh.before = session_.Get(mode).rating;
        refresh.revision = ranks_[mode].revision;
    }

    void Sync(const Live& live) {
        if (live.localIdentified && !live.primaryId.empty() && !live.replay) {
            if (account_ != live.primaryId) {
                account_ = live.primaryId; ranks_.clear(); refreshes_.clear(); mode_.clear();
            }
            session_.Account(account_); name_ = live.name;
            const auto mode = RankedMode(live.playlistId);
            // A casual/private match must not acquire a ranked identity from player count.
            if (live.active && mode.empty()) { Hide(); return; }
            if (!mode.empty()) mode_ = mode;
        }
        if (mode_.empty() || account_.empty()) { Hide(); return; }
        const auto now = Clock::now();
        // Refresh every pending playlist, including one just left for another queue.
        bool invalidated = false;
        for (auto& [mode, refresh] : refreshes_) {
            if (now >= refresh.until) continue;
            if (now >= refresh.next) {
                if (!invalidated) Ranks().Invalidate(name_, account_);
                invalidated = true;
                refresh.next = now + std::chrono::seconds(12);
            }
            const auto updated = Ranks().Lookup(name_, account_, mode, false);
            if (updated.loaded && updated.mmr >= 0 && updated.revision > refresh.revision) {
                session_.Observe(mode, updated.mmr); ranks_[mode] = updated;
                if (updated.mmr != refresh.before && now >= refresh.settle) refresh.until = {};
            }
        }
        const auto rank = Ranks().Lookup(name_, account_, mode_, false);
        if (rank.loaded && rank.mmr >= 0) {
            session_.Observe(mode_, rank.mmr); ranks_[mode_] = rank;
        }
        const OverlayEntry cfg = LoadOverlayEntry("MMR Tracker");
        RECT game{};
        if (!cfg.enabled || live.replay || !RocketLeagueForeground(game)) { Hide(); return; }
        const auto& current = session_.Get(mode_);
        if (current.rating < 0 || !ranks_.contains(mode_)) { Hide(); return; }
        Paint(cfg, game, current.wins, current.losses, current.streak,
              current.rating, current.Delta(), mode_,
              now < refreshes_[mode_].until ? 1 : 0);
    }

private:
    static LRESULT CALLBACK WindowProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
        return DefWindowProcW(w, m, wp, lp);
    }
    bool EnsureWindow() {
        if (window_) return true;
        WNDCLASSEXW cls{sizeof(cls)}; cls.lpfnWndProc = WindowProc;
        cls.hInstance = GetModuleHandleW(nullptr); cls.lpszClassName = L"RocketSwapSessionStatsOverlay";
        RegisterClassExW(&cls);
        window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
            WS_EX_TOOLWINDOW | WS_EX_TOPMOST, cls.lpszClassName, L"", WS_POPUP,
            0, 0, 1, 1, nullptr, nullptr, cls.hInstance, nullptr);
        return window_ != nullptr;
    }
    void Reset() { if (window_) DestroyWindow(window_); window_ = nullptr; }

    void Paint(const OverlayEntry& cfg, const RECT& game, int wins, int losses, int streak,
               int rating, int delta, const std::string& mode, int lastResult) {
        if (!EnsureWindow()) return;
        const float S = cfg.scale * std::max(0.65f, (game.bottom - game.top) / 1080.0f);
        const int W = std::max(1, static_cast<int>(292.0f * S));
        const int H = std::max(1, static_cast<int>(138.0f * S));
        BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H; bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr; HDC screen = GetDC(nullptr);
        HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dib || !bits) { if (dib) DeleteObject(dib); ReleaseDC(nullptr, screen); return; }
        ZeroMemory(bits, static_cast<std::size_t>(W) * H * 4);
        HDC memory = CreateCompatibleDC(screen); HGDIOBJ previous = SelectObject(memory, dib);
        {
            Gdiplus::Bitmap surface(W, H, W * 4, PixelFormat32bppARGB, static_cast<BYTE*>(bits));
            Gdiplus::Graphics g(&surface); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
            Gdiplus::FontFamily family(L"Segoe UI");
            Gdiplus::Font heading(&family, 10.0f * S, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font label(&family, 11.0f * S, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
            Gdiplus::Font value(&family, 25.0f * S, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font change(&family, 21.0f * S, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            FillRound(g, Gdiplus::Color(244, 19, 21, 29), 0, 0, (float)W, (float)H, 12*S);
            const Gdiplus::Color white(255, 240, 243, 248), muted(255, 161, 168, 187);
            const Gdiplus::Color green(255, 86, 221, 160), red(255, 255, 116, 133);
            FillRound(g, Gdiplus::Color(255, 101, 104, 219), 14*S, 14*S, 3*S, 12*S, 1*S);
            DrawTextGdi(g, L"RANKED " + WideUtf8(mode), heading, muted, 23*S, 11*S, 120*S, 19*S, Gdiplus::StringAlignmentNear);
            DrawTextGdi(g, lastResult ? L"UPDATING" : L"SESSION", heading, muted, 176*S, 11*S, 101*S, 19*S, Gdiplus::StringAlignmentFar);
            const auto& rank = ranks_[mode];
            const int index = std::clamp(RankIconIndex(rank.label), 0, 22);
            if (!icons_[index]) {
                const auto filename = (index < 10 ? L"0" : L"") + std::to_wstring(index) + L".png";
                auto image = std::make_unique<Gdiplus::Image>((ExecutableFolder()/L"assets"/L"ranks"/filename).c_str());
                if (image->GetLastStatus() == Gdiplus::Ok) icons_[index] = std::move(image);
            }
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            if (icons_[index]) g.DrawImage(icons_[index].get(), Gdiplus::RectF(13*S, 39*S, 52*S, 52*S));
            DrawTextGdi(g, std::to_wstring(rating), value, white, 77*S, 36*S, 111*S, 36*S, Gdiplus::StringAlignmentNear);
            DrawTextGdi(g, WideUtf8(rank.label) + L" · MMR", label, muted, 78*S, 73*S, 116*S, 19*S, Gdiplus::StringAlignmentNear);
            const auto deltaText = (delta > 0 ? L"+" : L"") + std::to_wstring(delta);
            DrawTextGdi(g, deltaText, change, delta > 0 ? green : delta < 0 ? red : white, 192*S, 42*S, 85*S, 30*S, Gdiplus::StringAlignmentFar);
            DrawTextGdi(g, L"SESSION MMR", heading, muted, 188*S, 75*S, 89*S, 16*S, Gdiplus::StringAlignmentFar);
            FillRound(g, Gdiplus::Color(30, 255, 255, 255), 15*S, 103*S, 262*S, 1*S, .5f*S);
            DrawTextGdi(g, std::to_wstring(wins) + L" WINS", heading, green, 16*S, 113*S, 83*S, 17*S, Gdiplus::StringAlignmentNear);
            DrawTextGdi(g, std::to_wstring(losses) + L" LOSSES", heading, red, 99*S, 113*S, 86*S, 17*S, Gdiplus::StringAlignmentNear);
            const auto streakText = streak == 0 ? L"NO STREAK" : std::to_wstring(std::abs(streak)) + (streak > 0 ? L"W STREAK" : L"L STREAK");
            DrawTextGdi(g, streakText, heading, muted, 182*S, 113*S, 95*S, 17*S, Gdiplus::StringAlignmentFar);

        }
        BYTE* pixels = static_cast<BYTE*>(bits);
        for (std::size_t i = 0, count = static_cast<std::size_t>(W) * H; i < count; ++i) {
            const unsigned a = pixels[i * 4 + 3];
            pixels[i * 4] = static_cast<BYTE>(pixels[i * 4] * a / 255);
            pixels[i * 4 + 1] = static_cast<BYTE>(pixels[i * 4 + 1] * a / 255);
            pixels[i * 4 + 2] = static_cast<BYTE>(pixels[i * 4 + 2] * a / 255);
        }
        const int x = game.left + static_cast<int>(std::max<LONG>(0, game.right - game.left - W) * cfg.posX);
        const int y = game.top + static_cast<int>(std::max<LONG>(0, game.bottom - game.top - H) * cfg.posY);
        POINT destination{x, y}, source{}; SIZE size{W, H};
        BLENDFUNCTION blend{AC_SRC_OVER, 0,
            static_cast<BYTE>(std::clamp(cfg.opacity, 0.2f, 1.0f) * 255), AC_SRC_ALPHA};
        UpdateLayeredWindow(window_, screen, &destination, &size, memory, &source, 0, &blend, ULW_ALPHA);
        SetWindowPos(window_, HWND_TOPMOST, x, y, W, H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        SelectObject(memory, previous); DeleteDC(memory); DeleteObject(dib); ReleaseDC(nullptr, screen);
    }

    HWND window_ = nullptr;
    struct Refresh { Clock::time_point next{}, until{}, settle{}; int before = -1; std::uint64_t revision = 0; };
    RankedSession session_;
    std::string account_, name_, mode_;
    std::unordered_map<std::string, RankInfo> ranks_;
    std::unordered_map<std::string, Refresh> refreshes_;
    std::array<std::unique_ptr<Gdiplus::Image>, 23> icons_;
};

class MetricOverlay {
public:
    explicit MetricOverlay(bool mmr) : mmr_(mmr) {}
    ~MetricOverlay() { Reset(); }
    void Hide() { if (window_) ShowWindow(window_, SW_HIDE); }

    void Sync(const Live& live) {
        const OverlayEntry cfg = LoadOverlayEntry(mmr_ ? "MMR Tracker" : "Ball Speed");
        RECT game{};
        if (!cfg.enabled || !live.active || !RocketLeagueForeground(game)) { Hide(); return; }

        std::wstring value, detail;
        unsigned accent = mmr_ ? 0xAAB3BC : 0xE6A15A;
        if (mmr_) {
            int rating = live.mmr;
            std::string rankLabel;
            if (rating <= 0) {
                const auto local = std::find_if(live.players.begin(), live.players.end(),
                    [&](const Player& player) { return player.name == live.name; });
                const RankInfo rank = Ranks().Lookup(live.name,
                    local == live.players.end() ? std::string{} : local->primaryId,
                    live.playlist);
                rating = rank.mmr;
                rankLabel = rank.label;
                if (rank.ranked) accent = rank.rgb;
            }
            value = rating > 0 ? std::to_wstring(rating) + L" MMR" : L"Fetching MMR";
            detail = WideUtf8(rankLabel.empty() ? live.playlist : rankLabel + "  Â·  " + live.playlist);
        } else {
            value = std::to_wstring(static_cast<int>(std::round(std::max(0.0, live.ballSpeed)))) + L" km/h";
            detail.clear();
        }
        Paint(value, detail, accent, cfg, game);
    }

private:
    static LRESULT CALLBACK WindowProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
        return DefWindowProcW(w, m, wp, lp);
    }
    bool EnsureWindow() {
        if (window_) return true;
        const wchar_t* className = mmr_ ? L"RocketSwapMmrOverlay" : L"RocketSwapBallSpeedOverlay";
        WNDCLASSEXW cls{sizeof(cls)}; cls.lpfnWndProc = WindowProc;
        cls.hInstance = GetModuleHandleW(nullptr); cls.lpszClassName = className;
        RegisterClassExW(&cls);
        window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
            WS_EX_TOOLWINDOW | WS_EX_TOPMOST, className, L"", WS_POPUP, 0, 0, 1, 1,
            nullptr, nullptr, cls.hInstance, nullptr);
        return window_ != nullptr;
    }
    void Reset() { if (window_) DestroyWindow(window_); window_ = nullptr; }
    void Paint(const std::wstring& value, const std::wstring& detail, unsigned accent,
               const OverlayEntry& cfg, const RECT& game) {
        if (!EnsureWindow()) return;
        const float S = cfg.scale * std::max(0.65f, (game.bottom - game.top) / 1080.0f);
        const int W = std::max(1, static_cast<int>((mmr_ ? 250.0f : 150.0f) * S));
        const int H = std::max(1, static_cast<int>((mmr_ ? 84.0f : 44.0f) * S));
        BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H; bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* bits{}; HDC screen = GetDC(nullptr);
        HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dib) { ReleaseDC(nullptr, screen); return; }
        ZeroMemory(bits, static_cast<std::size_t>(W) * H * 4);
        HDC memory = CreateCompatibleDC(screen); HGDIOBJ previous = SelectObject(memory, dib);
        {
            Gdiplus::Bitmap surface(W, H, W * 4, PixelFormat32bppARGB, static_cast<BYTE*>(bits));
            Gdiplus::Graphics g(&surface); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
            Gdiplus::FontFamily family(L"Segoe UI");
            Gdiplus::Font strong(&family, 22.0f * S, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font detailFont(&family, 9.5f * S, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            if (mmr_) {
                FillRound(g, Gdiplus::Color(238, 12, 13, 16), 0, 0, static_cast<float>(W),
                          static_cast<float>(H), 12.0f * S);
                FillRound(g, Gdiplus::Color(255, (accent >> 16) & 0xff, (accent >> 8) & 0xff, accent & 0xff),
                          10.0f * S, 12.0f * S, 4.0f * S, H - 24.0f * S, 2.0f * S);
                DrawTextGdi(g, value, strong, Gdiplus::Color(255, 242, 243, 245),
                            26.0f * S, 9.0f * S, W - 36.0f * S, 42.0f * S,
                            Gdiplus::StringAlignmentNear);
                DrawTextGdi(g, detail, detailFont, Gdiplus::Color(170, 181, 184, 190),
                            27.0f * S, H - 31.0f * S, W - 38.0f * S, 18.0f * S,
                            Gdiplus::StringAlignmentNear);
            } else {
                // Ball speed is deliberately a clean, floating readout: no card,
                // accent strip, or secondary label behind the white value.
                DrawTextGdi(g, value, strong, Gdiplus::Color(255, 255, 255, 255),
                            4.0f * S, 1.0f * S, W - 8.0f * S, H - 2.0f * S,
                            Gdiplus::StringAlignmentNear);
            }
        }
        BYTE* pixels = static_cast<BYTE*>(bits);
        for (std::size_t i = 0, count = static_cast<std::size_t>(W) * H; i < count; ++i) {
            const unsigned a = pixels[i * 4 + 3];
            pixels[i * 4] = static_cast<BYTE>(pixels[i * 4] * a / 255);
            pixels[i * 4 + 1] = static_cast<BYTE>(pixels[i * 4 + 1] * a / 255);
            pixels[i * 4 + 2] = static_cast<BYTE>(pixels[i * 4 + 2] * a / 255);
        }
        const int freeW = std::max(0, static_cast<int>(game.right - game.left) - W);
        const int freeH = std::max(0, static_cast<int>(game.bottom - game.top) - H);
        const int x = game.left + static_cast<int>(freeW * cfg.posX);
        const int y = game.top + static_cast<int>(freeH * cfg.posY);
        POINT destination{x, y}, source{}; SIZE size{W, H};
        BLENDFUNCTION blend{AC_SRC_OVER, 0,
            static_cast<BYTE>(std::clamp(cfg.opacity, 0.2f, 1.0f) * 255), AC_SRC_ALPHA};
        UpdateLayeredWindow(window_, screen, &destination, &size, memory, &source, 0, &blend, ULW_ALPHA);
        SetWindowPos(window_, HWND_TOPMOST, x, y, W, H, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        SelectObject(memory, previous); DeleteDC(memory); DeleteObject(dib); ReleaseDC(nullptr, screen);
    }
    bool mmr_ = false;
    HWND window_ = nullptr;
};

class ScoreboardOverlay {
public:
    ~ScoreboardOverlay() { Reset(); }

    void Hide() { if (window_) ShowWindow(window_, SW_HIDE); }

    void Sync(const Live& live) {
        const OverlayEntry cfg = LoadOverlayEntry("Match Scoreboard");
        RECT game{};
        if (!cfg.enabled || !live.active || live.players.empty() ||
            !RocketLeagueForeground(game)) {
            Hide();
            return;
        }
        Paint(live, cfg, game);
    }

private:
    static LRESULT CALLBACK WindowProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
        return DefWindowProcW(w, m, wp, lp);
    }

    bool EnsureWindow() {
        if (window_) return true;
        WNDCLASSEXW cls{sizeof(cls)};
        cls.lpfnWndProc = WindowProc;
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpszClassName = L"RocketSwapScoreboardOverlay";
        RegisterClassExW(&cls);
        window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE |
                                      WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                  cls.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                                  cls.hInstance, nullptr);
        return window_ != nullptr;
    }

    void Reset() {
        if (window_) DestroyWindow(window_);
        window_ = nullptr;
    }

    void Paint(const Live& live, const OverlayEntry& cfg, const RECT& game) {
        if (!EnsureWindow()) return;

        std::vector<const Player*> blue, orange;
        for (const auto& p : live.players) (p.team == 0 ? blue : orange).push_back(&p);
        auto byScore = [](const Player* a, const Player* b) { return a->score > b->score; };
        std::stable_sort(blue.begin(), blue.end(), byScore);
        std::stable_sort(orange.begin(), orange.end(), byScore);
        const std::string mode = ScoreboardMode(live);

        const double gameH = std::max(1L, game.bottom - game.top);
        const float S = static_cast<float>(cfg.scale * (gameH / 1440.0));
        auto px = [&](float v) { return v * S; };

        const float W = px(430);
        const float padX = px(9), rowH = px(25), headerH = px(22), teamGap = px(8);
        const float topPad = px(6), botPad = px(8);
        const float wPeak = px(94), wScr = px(42), wStat = px(28);
        const float gridW = wPeak + wScr + wStat * 4;
        const float colPad = px(5);

        auto teamHeight = [&](std::size_t n) { return headerH + rowH * static_cast<float>(n); };
        const float H =
            topPad + teamHeight(blue.size()) + teamGap + teamHeight(orange.size()) + botPad;
        const int Wi = std::max(1, static_cast<int>(std::ceil(W)));
        const int Hi = std::max(1, static_cast<int>(std::ceil(H)));

        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = Wi;
        bi.bmiHeader.biHeight = -Hi;  // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HDC screen = GetDC(nullptr);
        HBITMAP dib = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dib) { ReleaseDC(nullptr, screen); return; }
        ZeroMemory(bits, static_cast<std::size_t>(Wi) * Hi * 4);
        HDC memory = CreateCompatibleDC(screen);
        HGDIOBJ prev = SelectObject(memory, dib);

        {
            Gdiplus::Bitmap surface(Wi, Hi, Wi * 4, PixelFormat32bppARGB, static_cast<BYTE*>(bits));
            Gdiplus::Graphics g(&surface);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);

            Gdiplus::FontFamily family(L"Segoe UI");
            Gdiplus::Font fName(&family, px(12), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fTeam(&family, px(10), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fCol(&family, px(8.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fScr(&family, px(12), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
            Gdiplus::Font fStat(&family, px(11), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

            FillRound(g, Gdiplus::Color(238, 7, 9, 14), 0, 0, W, H, px(10));

            auto teamColor = [&](int team) {
                return team == 0 ? Gdiplus::Color(255, 53, 146, 255)
                                 : Gdiplus::Color(255, 249, 115, 22);
            };
            const Gdiplus::Color gray(120, 255, 255, 255);
            auto drawGridHeader = [&](float rowY, float rowHt) {
                float x = W - gridW;
                DrawTextGdi(g, L"Peak", fCol, gray, x, rowY, wPeak - colPad, rowHt,
                            Gdiplus::StringAlignmentFar);
                x += wPeak;
                const wchar_t* labels[5] = {L"Scr", L"G", L"A", L"Sv", L"Sh"};
                const float ws[5] = {wScr, wStat, wStat, wStat, wStat};
                for (int i = 0; i < 5; ++i) {
                    DrawTextGdi(g, labels[i], fCol, gray, x, rowY, ws[i] - colPad, rowHt,
                                Gdiplus::StringAlignmentFar);
                    x += ws[i];
                }
            };

            float y = topPad;
            auto drawTeam = [&](const std::vector<const Player*>& roster, int team) {
                const Gdiplus::Color tc = teamColor(team);
                FillRound(g, Gdiplus::Color(38, tc.GetR(), tc.GetG(), tc.GetB()), padX, y,
                          W - padX * 2, headerH, px(4));
                DrawTextGdi(g, team == 0 ? L"BLUE TEAM" : L"ORANGE TEAM", fTeam, tc, padX + px(8), y,
                            px(140), headerH, Gdiplus::StringAlignmentNear);
                drawGridHeader(y, headerH);
                y += headerH;
                for (const Player* p : roster) {
                    FillRound(g, Gdiplus::Color(150, 16, 19, 26), padX, y + px(1), W - padX * 2,
                              rowH - px(2), px(6));
                    FillRound(g, Gdiplus::Color(120, 40, 46, 58), padX + px(6), y + rowH / 2 - px(9),
                              px(18), px(18), px(4));
                    const Gdiplus::Color nameCol = p->name == live.name
                                                       ? Gdiplus::Color(255, 120, 190, 255)
                                                       : Gdiplus::Color(255, 201, 209, 217);
                    const float nameX = padX + px(30);
                    DrawTextGdi(g, WideUtf8(p->name), fName, nameCol, nameX, y,
                                (W - gridW) - nameX, rowH, Gdiplus::StringAlignmentNear);

                    const rs::backend::RankInfo rank =
                        rs::backend::Ranks().Lookup(p->name, p->primaryId, mode);
                    const std::wstring peak = rank.ranked ? WideUtf8(rank.label) : std::wstring();
                    const Gdiplus::Color peakCol =
                        rank.ranked ? Gdiplus::Color(255, (rank.rgb >> 16) & 0xFF,
                                                     (rank.rgb >> 8) & 0xFF, rank.rgb & 0xFF)
                                    : Gdiplus::Color(110, 255, 255, 255);
                    float x = W - gridW;
                    DrawTextGdi(g, peak, fCol, peakCol, x, y, wPeak - colPad, rowH,
                                Gdiplus::StringAlignmentFar);
                    x += wPeak;
                    const int stats[5] = {p->score, p->goals, p->assists, p->saves, p->shots};
                    const float ws[5] = {wScr, wStat, wStat, wStat, wStat};
                    for (int i = 0; i < 5; ++i) {
                        const bool strong = i == 0 || stats[i] > 0;
                        const Gdiplus::Font& f = i == 0 ? fScr : fStat;
                        const Gdiplus::Color col =
                            i == 0 ? Gdiplus::Color(210, 255, 255, 255)
                                   : Gdiplus::Color(static_cast<BYTE>(strong ? 200 : 90), 255, 255, 255);
                        DrawTextGdi(g, std::to_wstring(stats[i]), f, col, x, y, ws[i] - colPad, rowH,
                                    Gdiplus::StringAlignmentFar);
                        x += ws[i];
                    }
                    y += rowH;
                }
            };

            if (!blue.empty()) drawTeam(blue, 0);
            if (!orange.empty()) { y += teamGap; drawTeam(orange, 1); }
        }

        // Premultiply alpha for UpdateLayeredWindow (DIB is BGRA).
        BYTE* p8 = static_cast<BYTE*>(bits);
        const std::size_t count = static_cast<std::size_t>(Wi) * Hi;
        for (std::size_t i = 0; i < count; ++i) {
            const unsigned a = p8[i * 4 + 3];
            p8[i * 4 + 0] = static_cast<BYTE>(p8[i * 4 + 0] * a / 255);
            p8[i * 4 + 1] = static_cast<BYTE>(p8[i * 4 + 1] * a / 255);
            p8[i * 4 + 2] = static_cast<BYTE>(p8[i * 4 + 2] * a / 255);
        }

        const int gw = static_cast<int>(game.right - game.left);
        const int gh = static_cast<int>(game.bottom - game.top);
        const int x = game.left + static_cast<int>(std::max(0, gw - Wi) * cfg.posX);
        const int yTop = game.top + static_cast<int>(std::max(0, gh - Hi) * cfg.posY);

        POINT dst{x, yTop};
        SIZE size{Wi, Hi};
        POINT srcPt{};
        BLENDFUNCTION blend{AC_SRC_OVER, 0,
                            static_cast<BYTE>(std::clamp(cfg.opacity, 0.0f, 1.0f) * 255),
                            AC_SRC_ALPHA};
        UpdateLayeredWindow(window_, screen, &dst, &size, memory, &srcPt, 0, &blend, ULW_ALPHA);
        SetWindowPos(window_, HWND_TOPMOST, x, yTop, Wi, Hi, SWP_NOACTIVATE | SWP_SHOWWINDOW);

        SelectObject(memory, prev);
        DeleteDC(memory);
        DeleteObject(dib);
        ReleaseDC(nullptr, screen);
    }

    HWND window_ = nullptr;
};

}  // namespace

struct Runtime::Impl {
    // Declared first so GDI+ outlives every overlay window and cached PNG.
    struct GraphicsLifetime {
        ULONG_PTR token = 0;
        GraphicsLifetime() {
            Gdiplus::GdiplusStartupInput input;
            Gdiplus::GdiplusStartup(&token, &input, nullptr);
        }
        ~GraphicsLifetime() { if (token) Gdiplus::GdiplusShutdown(token); }
    } graphicsLifetime;
    std::atomic<bool> trackingEnabled{false};
    Clock::time_point started = Clock::now();
    int wins = 0;
    int losses = 0;
    int goals = 0;
    int assists = 0;
    int saves = 0;
    int shots = 0;
    std::string matchKey;
    unsigned matchSequence = 0;
    std::string localAccount;
    std::unordered_set<std::string> seenMatches;
    MatchLogContext logContext;
    Clock::time_point nextLogRead{};
    std::filesystem::file_time_type logModified{};
    std::streamoff logBytes=0;
    bool matchFinalized = false;
    bool matchClosed = false;
    bool connected = false;
    bool crossbarLogged = false;
    Live live;
    std::vector<Match> recent;
    SessionStatsOverlay sessionStatsOverlay;
    MetricOverlay ballSpeedOverlay{false};
    MagicRankOverlay magicRank;
    MagicRankOverlay playerPlatforms{true};
    PeakMmrOverlay peakMmr;
    ScoreboardOverlay scoreboard;
    std::jthread worker;

    explicit Impl(bool enabled) : trackingEnabled(enabled) {
        if (!ClearLegacyNameplates())
            rs::ui::LogWarning("Scoreboard", "Old scoreboard name prefixes could not be cleared.");
        try {
            const auto userConfig = UserStatsApiPath();
            if (!userConfig.empty() && !ConfigureStatsApiFile(userConfig))
                rs::ui::LogWarning("Scoreboard", "The local scoreboard feed settings could not be prepared. Restart Rocket League after checking that its configuration is writable. [RS-P03]");
        } catch (...) {}
        Load();
        worker = std::jthread([this](std::stop_token stop) { Run(stop); });
    }

    ~Impl() {
        worker.request_stop();
        if (worker.joinable()) worker.join();
    }

    void Load() {
        std::ifstream input(StatePath(), std::ios::binary);
        std::string line;
        while (std::getline(input, line)) {
            std::vector<std::string> fields;
            std::size_t offset = 0;
            while (true) {
                const std::size_t tab = line.find('\t', offset);
                fields.push_back(line.substr(offset, tab == std::string::npos ? tab : tab - offset));
                if (tab == std::string::npos) break;
                offset = tab + 1;
            }
            try {
                if (fields.size() >= 7 && fields[0] == "S") {
                    wins = std::stoi(fields[1]); losses = std::stoi(fields[2]);
                    goals = std::stoi(fields[3]); assists = std::stoi(fields[4]);
                    saves = std::stoi(fields[5]); shots = std::stoi(fields[6]);
                } else if (fields.size() >= 9 && fields[0] == "M") {
                    recent.push_back({fields[1], fields[2], fields[3], std::stoi(fields[4]),
                                      std::stoi(fields[5]), std::stoi(fields[6]),
                                      std::stoi(fields[7]), fields[8]});
                }
            } catch (...) {}
        }
        if (recent.size() > 50) recent.resize(50);
    }

    void Save() {
        std::ostringstream out;
        const int seconds = static_cast<int>(
            std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - started).count());
        out << "S\t" << wins << '\t' << losses << '\t' << goals << '\t' << assists << '\t'
            << saves << '\t' << shots << '\t' << seconds << '\t' << (connected ? 1 : 0) << '\n';
        out << "L\t" << (live.active ? 1 : 0) << '\t' << Clean(live.playlist) << '\t'
            << live.blue << '\t' << live.orange << '\t' << live.time << '\t'
            << (live.overtime ? 1 : 0) << '\t' << std::fixed << std::setprecision(1)
            << live.ballSpeed << '\t' << Clean(live.name) << '\t' << live.team << '\t'
            << live.mmr << '\t' << live.playlistId << '\t' << (live.freeplay ? 1 : 0)
            << '\t' << (live.replay ? 1 : 0) << '\t' << std::time(nullptr)
            << '\t' << (live.hasState ? 1 : 0) << '\n';
        presenceSnapshot.Publish(out.str());
        if (!trackingEnabled.load()) return;
        for (const auto& player : live.players) {
            out << "P\t" << Clean(player.name) << '\t' << player.team << '\t' << player.score
                << '\t' << player.goals << '\t' << player.assists << '\t' << player.saves
                << '\t' << player.shots << '\t' << player.touches << '\t' << player.demos
                << '\t' << (player.name == live.name ? 1 : 0) << '\t'
                << Clean(player.primaryId) << '\t' << player.mmr << '\n';
        }
        for (const auto& match : recent) {
            out << "M\t" << Clean(match.playlist) << '\t' << match.result << '\t'
                << Clean(match.score) << '\t' << match.goals << '\t' << match.assists << '\t'
                << match.saves << '\t' << match.shots << '\t' << match.at << '\n';
        }
        const auto path = StatePath();
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) return;
        const auto temporary = path.wstring() + L".tmp";
        std::ofstream file(temporary,std::ios::binary|std::ios::trunc);
        file<<out.str(); file.close();
        if (file) MoveFileExW(temporary.c_str(), path.c_str(),
                             MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }

    void ReadGameLog() {
        if (Clock::now() < nextLogRead) return;
        nextLogRead = Clock::now() + std::chrono::seconds(1);
        PWSTR documents = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents))) return;
        const auto path = std::filesystem::path(documents) / L"My Games" / L"Rocket League" /
                          L"TAGame" / L"Logs" / L"Launch.log";
        CoTaskMemFree(documents);
        std::error_code ec;
        const auto modified = std::filesystem::last_write_time(path, ec);
        if (ec || modified == logModified) return;
        std::ifstream input(path, std::ios::binary);
        if (!input) return;
        logModified = modified;
        input.seekg(0, std::ios::end);
        const auto size = input.tellg();
        if (size > std::streamoff(1024*1024)) {
            input.seekg(size-std::streamoff(1024*1024));
            std::string partial; std::getline(input, partial);
        } else input.seekg(0);
        MatchLogContext parsed;
        std::string line;
        while (std::getline(input, line)) parsed.Line(line);
        if(parsed.session!=GameSession::Unknown || size<logBytes) logContext=std::move(parsed);
        else {
            // The last browse may have fallen outside the bounded log tail.
            // Keep its session until an actual new browse or log restart.
            if(!parsed.username.empty()) logContext.username=std::move(parsed.username);
            if(!parsed.primaryId.empty()) logContext.primaryId=std::move(parsed.primaryId);
            if(parsed.pendingPlaylist) logContext.pendingPlaylist=parsed.pendingPlaylist;
        }
        logBytes=size;
    }

    void Update(const Json& data) {
        // MatchDestroyed can arrive after MatchEnded, sometimes with one last
        // UpdateState between them. Do not let that packet reactivate and count
        // the same match a second time.
        if (matchFinalized || matchClosed) return;
        const int previousGoals = live.goals;
        const Json game = data.value("Game", Json::object());
        const Json players = data.value("Players", Json::array());
        const Json teams = game.value("Teams", Json::array());
        if (!game.is_object() || !teams.is_array() || !players.is_array() ||
            !game.contains("TimeSeconds")) return;
        live.hasState = true;
        if (live.startedAt == Clock::time_point{}) live.startedAt = Clock::now();
        live.active = true;
        live.time = Number(game, "TimeSeconds");
        live.overtime = Flag(game, "bOvertime");
        live.ballSpeed = Decimal(game.value("Ball", Json::object()), "Speed");
        for (const auto& team : teams) {
            if (!team.is_object()) continue;
            if (Number(team, "TeamNum") == 0) live.blue = Number(team, "Score");
            else if (Number(team, "TeamNum") == 1) live.orange = Number(team, "Score");
        }
        ReadGameLog();
        live.localIdentified = false;
        live.players.clear();
        const std::string target = Text(game.value("Target", Json::object()), "Name");
        live.replay = Flag(game, "bReplay");
        const bool explicitLocal = std::any_of(players.begin(), players.end(), [](const Json& p) {
            return p.is_object() && (Flag(p, "bLocalPlayer") || Flag(p, "IsLocalPlayer"));
        });
        for (const auto& item : players) {
            if (!item.is_object()) continue;
            Player player;
            player.name = Text(item, "Name"); player.primaryId = Text(item, "PrimaryId");
            player.team = Number(item, "TeamNum"); player.score = Number(item, "Score");
            player.goals = Number(item, "Goals"); player.assists = Number(item, "Assists");
            player.saves = Number(item, "Saves"); player.shots = Number(item, "Shots");
            player.touches = Number(item, "Touches");
            player.demos = Number(item, "Demolitions") + Number(item, "Demos");
            player.mmr = Number(item, "MMR");
            if (player.mmr <= 0) player.mmr = Number(item, "SkillRating");
            player.bot = Flag(item, "bBot") || Flag(item, "IsBot") || Flag(item, "Bot");
            const bool isLocal = Flag(item, "bLocalPlayer") || Flag(item, "IsLocalPlayer") ||
                                 (!explicitLocal && !logContext.primaryId.empty() &&
                                  player.primaryId == logContext.primaryId) ||
                                 (!explicitLocal && !localAccount.empty() && player.primaryId == localAccount) ||
                                 (!explicitLocal && localAccount.empty() && !live.replay &&
                                  !target.empty() && player.name == target &&
                                  (logContext.username.empty() || player.name == logContext.username));
            if (isLocal) {
                live.name = player.name; live.team = player.team; live.goals = player.goals;
                live.assists = player.assists; live.saves = player.saves; live.shots = player.shots;
                live.primaryId = player.primaryId;
                live.mmr = player.mmr;
                live.localIdentified = true;
                localAccount = player.primaryId;
            }
            live.players.push_back(std::move(player));
        }
        const int reportedPlaylist = Number(game, "PlaylistId");
        const auto session=logContext.Presence(reportedPlaylist,
            Flag(game,"bFreeplay") || Flag(game,"bFreePlay") || Flag(game,"bTraining"),
            live.replay && !live.inGoalReplay,live.players.size()==1);
        live.active=session.active;
        live.freeplay=session.freeplay;
        live.replay=session.replay;
        live.playlistId=session.playlist;
        const int playlistId=live.playlistId;
        if(live.freeplay || live.replay || !live.active) live.mmr=0;
        if (live.freeplay) live.playlist = "Freeplay";
        else if (playlistId == 10) live.playlist = "1v1";
        else if (playlistId == 11) live.playlist = "2v2";
        else if (playlistId == 13) live.playlist = "3v3";
        else if (playlistId == 27) live.playlist = "Hoops";
        else if (playlistId == 28) live.playlist = "Rumble";
        else if (playlistId == 29) live.playlist = "Dropshot";
        else if (playlistId == 30) live.playlist = "Snow Day";
        else if (live.players.size() > 1) {
            const int blueSize = static_cast<int>(std::count_if(
                live.players.begin(), live.players.end(), [](const Player& p) { return p.team == 0; }));
            const int orangeSize = static_cast<int>(std::count_if(
                live.players.begin(), live.players.end(), [](const Player& p) { return p.team == 1; }));
            const int teamSize = std::clamp(std::max(blueSize, orangeSize), 1, 3);
            live.playlist = std::to_string(teamSize) + "v" + std::to_string(teamSize);
        }
        else live.playlist = "Match";
        // Presence needs the local queue's rating even when rank overlays are
        // disabled. Lookup uses the shared cache/background fetch, never blocks.
        const auto presenceMode = RankedMode(live.playlistId);
        if (live.localIdentified && !live.freeplay && !live.replay && !presenceMode.empty()) {
            if (live.mmr > 0) Ranks().Observe(live.name,live.primaryId,presenceMode,live.mmr);
            else {
                const auto rank = Ranks().Lookup(live.name,live.primaryId,presenceMode,false);
                if (rank.mmr > 0) live.mmr = rank.mmr;
            }
        }
        if (live.mmr <= 0 && live.active && !live.freeplay && !live.replay) {
            live.mmr = logContext.OnlineMmr(live.playlistId);
        }
        // Fetch ratings as soon as players appear. Waiting until the user
        // opens the scoreboard leaves only loading placeholders at kickoff.
        if (LoadOverlayEntry("Magic Rank").enabled ||
            LoadOverlayEntry("Scoreboard MMR").enabled) {
            const std::string ratingMode = ScoreboardMode(live);
            const auto confirmedRankedMode = RankedMode(live.playlistId);
            for (const Player& player : live.players)
                if (!player.bot && (!player.primaryId.empty() || !player.name.empty())) {
                    if (!confirmedRankedMode.empty()) Ranks().Observe(player.name, player.primaryId, confirmedRankedMode, player.mmr);
                    Ranks().Lookup(player.name, player.primaryId, ratingMode);
                }
        }
        const int total = live.blue + live.orange;
        if (live.scoreTotal >= 0 && total > live.scoreTotal) {
            live.lastGoal = Clock::now();
            live.lastGoalWasLocal = live.goals > previousGoals;
        }
        live.scoreTotal = total;
    }

    void Finalize(const Json& data) {
        if (live.startedAt == Clock::time_point{} || matchFinalized) return;
        matchFinalized = true;
        int winner = data.contains("WinnerTeamNum") ? Number(data, "WinnerTeamNum") : -1;
        const std::string result = winner < 0 || winner > 1 || !live.localIdentified ? "draw" :
                                   winner == live.team ? "win" : "loss";
        sessionStatsOverlay.Finished(live, matchKey, winner);
        live.active = false; live.endedAt = Clock::now();
        if (!trackingEnabled.load()) return;
        if (result == "win") ++wins;
        else if (result == "loss") ++losses;
        goals += live.goals; assists += live.assists; saves += live.saves; shots += live.shots;
        recent.insert(recent.begin(), {live.playlist, result,
            std::to_string(live.blue) + " - " + std::to_string(live.orange), live.goals,
            live.assists, live.saves, live.shots, Timestamp()});
        if (recent.size() > 50) recent.resize(50);
        Ranks().Invalidate(live.name, live.primaryId);
        live.active = false;
        live.endedAt = Clock::now();
    }

    void Process(const std::string& packet) {
        try {
            const Json root = Json::parse(packet);
            const std::string event = Text(root, "Event");
            Json data = root.value("Data", Json::object());
            if (data.is_string()) data = Json::parse(data.get<std::string>());
            if (!data.is_object()) data = Json::object();
            std::string guid = Text(data, "MatchGuid");
            if (guid.empty()) guid = Text(data, "MatchGUID");
            if (guid.empty()) guid = Text(root, "MatchGuid");
            if (guid.empty()) guid = Text(root, "MatchGUID");
            const bool newMatch = event == "MatchCreated" ||
                                  (event == "UpdateState" && !guid.empty() && guid != matchKey);
            if (newMatch) {
                if (!guid.empty() && (guid == matchKey || seenMatches.contains(guid))) return;
                if (!guid.empty()) seenMatches.insert(guid);
                live = Live{};
                live.active = true; live.startedAt = Clock::now();
                matchKey = guid.empty() ? "local-" + std::to_string(++matchSequence) : guid;
                matchFinalized = false;
                matchClosed = false;
                crossbarLogged = false;
            } else if (!guid.empty() && !matchKey.empty() && guid != matchKey) return;
            if (event == "MatchCreated") {}
            else if (event == "UpdateState") Update(data);
            else if (event == "CrossbarHit") {
                if (!live.replay && !live.inGoalReplay && !matchClosed && !matchFinalized)
                    if (sounds::CrossbarHit(data.dump()) && !crossbarLogged) {
                        rs::ui::LogInfo("Custom Sounds", "Crossbar hit detected. Playing your custom sound.");
                        crossbarLogged = true;
                    }
                return;
            }
            else if (event == "GoalScored") {
                const Json scorer = data.value("Scorer", Json::object());
                live.goalScorer = Text(scorer, "Name");
                const std::string scorerId = Text(scorer, "PrimaryId");
                live.lastGoal = Clock::now();
                live.lastGoalWasLocal =
                    (!scorerId.empty() && !live.primaryId.empty() && scorerId == live.primaryId) ||
                    (!live.goalScorer.empty() && !live.name.empty() && live.goalScorer == live.name);
            }
            else if (event == "GoalReplayStart") live.inGoalReplay = true;
            else if (event == "GoalReplayEnd") {
                live.inGoalReplay = false;
                live.goalScorer.clear();
                live.lastGoalWasLocal = false;
            }
            else if (event == "MatchEnded") Finalize(data);
            else if (event == "MatchDestroyed") {
                live.active = false; live.endedAt = Clock::now(); matchClosed = true;
            }
            Save();
        } catch (...) {}
    }

    void Run(std::stop_token stop) {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) { CoUninitialize(); return; }
        SOCKET socketHandle = INVALID_SOCKET;
        auto retryAt = Clock::now();
        auto connectStarted = Clock::now();
        std::string pending;
        bool hasExporterPackets = false;
        auto disconnect = [&] {
            if (socketHandle != INVALID_SOCKET) closesocket(socketHandle);
            socketHandle = INVALID_SOCKET;
            pending.clear();
            hasExporterPackets = false;
            if (connected) {
                connected = false;
                Save();
            }
            retryAt = Clock::now() + std::chrono::milliseconds(1500);
        };
        // Menu rendering has its own cadence. A missing exporter, connection
        // retry or quiet socket must never suspend the local shell portrait.
        while (!stop.stop_requested()) {
            const auto tick = Clock::now();
            if (socketHandle == INVALID_SOCKET && tick >= retryAt) {
                socketHandle = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
                u_long nonblocking = 1;
                if (socketHandle == INVALID_SOCKET ||
                    ioctlsocket(socketHandle, FIONBIO, &nonblocking) != 0) disconnect();
                else {
                    sockaddr_in address{};
                    address.sin_family = AF_INET;
                    address.sin_port = htons(49123);
                    InetPtonW(AF_INET, L"127.0.0.1", &address.sin_addr);
                    connectStarted = tick;
                    const int result = connect(socketHandle, reinterpret_cast<sockaddr*>(&address), sizeof(address));
                    if (result == 0) { connected = true; Save(); }
                    else if (WSAGetLastError() != WSAEWOULDBLOCK) disconnect();
                }
            }
            if (socketHandle != INVALID_SOCKET && !connected) {
                fd_set ready, failed;
                FD_ZERO(&ready); FD_ZERO(&failed);
                FD_SET(socketHandle, &ready); FD_SET(socketHandle, &failed);
                timeval wait{};
                const int result = select(0, nullptr, &ready, &failed, &wait);
                if (result < 0 || FD_ISSET(socketHandle, &failed) ||
                    tick - connectStarted > std::chrono::seconds(2)) disconnect();
                else if (FD_ISSET(socketHandle, &ready)) {
                    int error = 0, length = sizeof(error);
                    if (getsockopt(socketHandle, SOL_SOCKET, SO_ERROR,
                                   reinterpret_cast<char*>(&error), &length) != 0 || error) disconnect();
                    else { connected = true; Save(); }
                }
            }
            if (connected) {
                char buffer[16384];
                for (int batch = 0; batch < 32; ++batch) {
                    const int received = recv(socketHandle, buffer, sizeof(buffer), 0);
                    if (received > 0) {
                        pending.append(buffer, received);
                        std::string packet;
                        while (TakeJsonObject(pending, packet)) { Process(packet); hasExporterPackets = true; }
                    } else {
                        if (received == 0 || WSAGetLastError() != WSAEWOULDBLOCK) disconnect();
                        break;
                    }
                }
            }
            if (connected && hasExporterPackets) {
                ballSpeedOverlay.Sync(live);

                magicRank.Sync(live);
                playerPlatforms.Sync(live);
                peakMmr.Sync(live);
                scoreboard.Sync(live);
            } else {
                scoreboard.Hide(); ballSpeedOverlay.Hide();
                magicRank.Hide(); playerPlatforms.Hide();
                peakMmr.Hide();
            }
            sessionStatsOverlay.Sync(live);
            std::this_thread::sleep_until(tick + std::chrono::milliseconds(25));
        }
        connected = false;
        live = Live{};
        Save();
        if (socketHandle != INVALID_SOCKET) closesocket(socketHandle);
        WSACleanup();
        scoreboard.Hide();
        ballSpeedOverlay.Hide();
        sessionStatsOverlay.Hide();
        magicRank.Hide();
        playerPlatforms.Hide();
        peakMmr.Hide();
        CoUninitialize();
    }
};

Runtime::Runtime(bool enabled) : impl_(std::make_unique<Impl>(enabled)) {}
void Runtime::SetTrackingEnabled(bool enabled) { impl_->trackingEnabled.store(enabled); }
Runtime::~Runtime() = default;

bool ConfigureStatsApi(const std::filesystem::path& installRoot) try {
    const auto userConfig = UserStatsApiPath();
    const bool userConfigured = !userConfig.empty() && ConfigureStatsApiFile(userConfig);
    const auto config = installRoot / L"TAGame" / L"Config";
    if (installRoot.empty() || !std::filesystem::is_directory(config)) return userConfigured;
    const auto overrideFile = config / L"TAStatsAPI.ini";
    // Older builds wrote rating prefixes into a file consumed as player names.
    // Clear that transport so the game keeps original names; ratings now draw
    // in a separate window beside the native scoreboard rows.
    if (!ClearLegacyNameplates()) return false;
    const bool installConfigured = ConfigureStatsApiFile(std::filesystem::exists(overrideFile) ? overrideFile :
                                 config / L"DefaultStatsAPI.ini");
    return userConfigured || installConfigured;
} catch (...) {
    return false; // Optional overlay setup must never prevent game launch.
}

}  // namespace rs::backend::tracker
