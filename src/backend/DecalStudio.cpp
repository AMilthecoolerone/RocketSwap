#include "backend/DecalStudio.h"

#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

#include "backend/ZipArchive.h"
#include "update/UpdateSignature.h"

namespace rs::backend {
namespace {

using Json = nlohmann::json;

std::atomic<uint64_t> g_libraryRevision{1};

std::string Lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

std::wstring Widen(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(),
                                         static_cast<int>(utf8.size()), nullptr, 0);
    if (size <= 0) return {};
    std::wstring out(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), size);
    return out;
}

std::string Utf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(),
                                         static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string out(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                        out.data(), size, nullptr, nullptr);
    return out;
}

std::string SanitizeName(std::string value, const char* fallback = "Custom Decal") {
    for (char& c : value) {
        if (std::string("\\/:*?\"<>|\r\n\t").find(c) != std::string::npos) c = '_';
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '.')) value.pop_back();
    while (!value.empty() && value.front() == ' ') value.erase(value.begin());
    if (value.empty()) return fallback;
    if (value.size() > 72) value.resize(72);
    return value;
}

std::filesystem::path LocalDataRoot() {
    wchar_t local[32768]{};
    const DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", local,
                                              static_cast<DWORD>(std::size(local)));
    if (len == 0 || len >= std::size(local)) return {};
    return std::filesystem::path(local) / L"RocketSwapRS";
}

bool IsPopularBodyId(int id) {
    switch (id) {
        case 23:    // Octane
        case 4284:  // Fennec
        case 403:   // Dominus
        case 22:    // Breakout
        case 30:    // Merc
        case 803:   // Endo
        case 1416:  // Jager 619
            return true;
        default:
            return false;
    }
}

int ParseJsonInt(const Json& obj, const char* key, int fallback = 0) {
    if (!obj.contains(key)) return fallback;
    try {
        if (obj[key].is_number_integer()) return obj[key].get<int>();
        if (obj[key].is_string()) return std::stoi(obj[key].get<std::string>());
    } catch (...) {
    }
    return fallback;
}

bool RunHiddenProcess(const std::filesystem::path& exe, const std::wstring& args,
                      DWORD timeoutMs, std::string& outStdout) {
    outStdout.clear();
    if (!std::filesystem::is_regular_file(exe)) return false;

    const auto stamp = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto outPath = std::filesystem::temp_directory_path() /
                         (L"rs-decal-proc-" + std::to_wstring(stamp) + L".log");

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE capture = CreateFileW(outPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa,
                                 CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (capture == INVALID_HANDLE_VALUE) return false;

    std::wstring cmd = L"\"" + exe.wstring() + L"\" " + args;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.hStdOutput = capture;
    si.hStdError = capture;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW, nullptr, exe.parent_path().c_str(),
                                   &si, &pi);
    CloseHandle(capture);
    if (!ok) {
        std::error_code ec;
        std::filesystem::remove(outPath, ec);
        return false;
    }

    const DWORD wait = WaitForSingleObject(pi.hProcess, timeoutMs);
    if (wait != WAIT_OBJECT_0) {
        TerminateProcess(pi.hProcess, 124);
        WaitForSingleObject(pi.hProcess, 2000);
    }
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    {
        std::ifstream in(outPath, std::ios::binary);
        outStdout.assign(std::istreambuf_iterator<char>(in), {});
    }
    std::error_code ec;
    std::filesystem::remove(outPath, ec);
    return wait == WAIT_OBJECT_0 && exitCode == 0;
}

bool RunTextureBridgeJob(const std::filesystem::path& bridgeExe, const Json& job,
                         Json& outResult, std::string& outError) {
    outResult = Json{};
    outError.clear();
    const auto stamp = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto jobPath = std::filesystem::temp_directory_path() /
                         (L"rs-garage-job-" + std::to_wstring(stamp) + L".json");
    {
        std::ofstream out(jobPath, std::ios::binary | std::ios::trunc);
        out << job.dump(2);
    }
    std::string output;
    const bool ok = RunHiddenProcess(bridgeExe, L"--config \"" + jobPath.wstring() + L"\"",
                                     90000, output);
    std::error_code ec;
    std::filesystem::remove(jobPath, ec);

    std::istringstream lines(output);
    std::string line, lastJson;
    while (std::getline(lines, line)) {
        const auto parsed = Json::parse(line, nullptr, false);
        if (parsed.is_object()) lastJson = parsed.dump();
    }
    if (!lastJson.empty()) {
        outResult = Json::parse(lastJson, nullptr, false);
        outError = outResult.value("message", std::string{});
        return ok && outResult.value("success", false);
    }
    outError = output.empty() ? "Texture helper did not return a result." : output;
    return false;
}

std::filesystem::path FindCachedCarRoot(const std::filesystem::path& cacheDir,
                                          const std::string& bodyUpk) {
    const std::string stem = Lower(std::filesystem::u8path(bodyUpk).stem().string());
    std::filesystem::path best;
    std::filesystem::file_time_type bestTime = std::filesystem::file_time_type::min();
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(cacheDir, ec)) {
        if (!entry.is_directory()) continue;
        const auto pkgPath = entry.path() / L"packages" / std::filesystem::u8path(bodyUpk);
        const auto modDir = entry.path() / L"models" / std::filesystem::u8path(stem);
        if (!std::filesystem::is_regular_file(pkgPath, ec) &&
            !std::filesystem::is_directory(modDir, ec))
            continue;
        const auto t = entry.last_write_time(ec);
        if (best.empty() || t > bestTime) {
            best = entry.path();
            bestTime = t;
        }
    }
    return best;
}

std::filesystem::path UModelExportTexture(const std::filesystem::path& umodelExe,
                                          const std::filesystem::path& packagesDir,
                                          const std::string& pkgName,
                                          const std::string& texName,
                                          const std::filesystem::path& texturesDir) {
    if (texName.empty()) return {};
    const auto target = texturesDir / std::filesystem::u8path(texName + ".png");
    std::error_code ec;
    if (std::filesystem::is_regular_file(target, ec)) return target;

    const auto tmpOut = texturesDir / L"_umodel_tmp";
    std::filesystem::create_directories(tmpOut, ec);

    for (const std::string& candidatePkg : {pkgName, std::string("Startup.upk")}) {
        const auto pkgFile = packagesDir / std::filesystem::u8path(candidatePkg);
        if (!std::filesystem::is_regular_file(pkgFile, ec)) continue;
        std::wstring args = L"-export -png -game=rocketleague \"-path=" + packagesDir.wstring() +
                            L"\" \"-out=" + tmpOut.wstring() + L"\" \"" + Widen(candidatePkg) +
                            L"\" \"" + Widen(texName) + L"\"";
        std::string unused;
        RunHiddenProcess(umodelExe, args, 45000, unused);
        const std::string wanted = Lower(texName + ".png");
        for (const auto& f : std::filesystem::recursive_directory_iterator(tmpOut, ec)) {
            if (f.is_regular_file() && Lower(f.path().filename().string()) == wanted) {
                std::filesystem::copy_file(f.path(), target,
                                           std::filesystem::copy_options::overwrite_existing, ec);
                std::filesystem::remove_all(tmpOut, ec);
                return std::filesystem::is_regular_file(target, ec) ? target : std::filesystem::path{};
            }
        }
    }
    std::filesystem::remove_all(tmpOut, ec);
    return {};
}

bool EnsureFallbackNeutralMask(const std::filesystem::path& diffusePath,
                               const std::filesystem::path& outMaskPath) {
    std::error_code ec;
    if (std::filesystem::is_regular_file(outMaskPath, ec)) return true;
    RgbaImage diff;
    std::string err;
    if (!LoadRgbaImage(diffusePath, diff, err)) return false;
    RgbaImage mask;
    mask.width = diff.width;
    mask.height = diff.height;
    mask.pixels.assign(diff.pixels.size(), 0);
    for (size_t i = 0; i + 3 < diff.pixels.size(); i += 4) {
        mask.pixels[i] = diff.pixels[i + 3] > 128 ? 255 : 0;
    }
    return SaveRgbaPng(outMaskPath, mask, false, err);
}

bool FallbackPrepareCar(const std::filesystem::path& cacheDir,
                        const std::filesystem::path& umodelExe,
                        const StudioCar& car,
                        PreparedCarAssets& outAssets,
                        std::string& outError) {
    const auto root = FindCachedCarRoot(cacheDir, car.bodyUpk);
    if (root.empty()) {
        outError = "Could not locate prepared cache files for " + car.name + ".";
        return false;
    }

    const auto stem = std::filesystem::u8path(car.bodyUpk).stem().string();
    const auto packagesDir = root / L"packages";
    const auto modelsDir = root / L"models";
    const auto texturesDir = root / L"textures";
    std::error_code ec;
    std::filesystem::create_directories(modelsDir, ec);
    std::filesystem::create_directories(texturesDir, ec);

    const auto profilePath = root / std::filesystem::u8path(stem + "-profile-v1.json");
    if (!std::filesystem::is_regular_file(profilePath, ec)) {
        outError = "Mesh profile could not be discovered for " + car.name + ".";
        return false;
    }

    Json profile;
    try {
        std::ifstream in(profilePath, std::ios::binary);
        in >> profile;
    } catch (...) {
        outError = "Car profile metadata is unreadable.";
        return false;
    }

    const std::string pkgName = profile.value("Package", car.bodyUpk);
    const std::string meshName = profile.value("Mesh", std::string{});
    const auto pkgStem = std::filesystem::u8path(pkgName).stem().string();
    const auto modelGltf = modelsDir / std::filesystem::u8path(pkgStem) /
                           L"SkeletalMesh3" / std::filesystem::u8path(meshName + ".gltf");
    if (!std::filesystem::is_regular_file(modelGltf, ec)) {
        std::wstring args = L"-export -gltf -notex -noanim -game=rocketleague \"-path=" +
                            packagesDir.wstring() + L"\" \"-out=" + modelsDir.wstring() +
                            L"\" \"" + Widen(pkgName) + L"\" \"" + Widen(meshName) + L"\"";
        std::string unused;
        RunHiddenProcess(umodelExe, args, 45000, unused);
    }
    if (!std::filesystem::is_regular_file(modelGltf, ec)) {
        outError = "3D glTF mesh could not be exported for " + car.name + ".";
        return false;
    }

    auto wheelGltf = modelsDir / L"Startup" / L"StaticMesh3" / L"WHEEL_Star_SM.gltf";
    auto wheelTex = texturesDir / L"OEM_D.png";
    if (!std::filesystem::is_regular_file(wheelGltf, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(cacheDir, ec)) {
            const auto cand = entry.path() / L"models" / L"Startup" / L"StaticMesh3" / L"WHEEL_Star_SM.gltf";
            if (std::filesystem::is_regular_file(cand, ec)) {
                wheelGltf = cand;
                break;
            }
        }
    }
    if (!std::filesystem::is_regular_file(wheelTex, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(cacheDir, ec)) {
            const auto cand = entry.path() / L"textures" / L"OEM_D.png";
            if (std::filesystem::is_regular_file(cand, ec)) {
                wheelTex = cand;
                break;
            }
        }
    }

    const auto diffusePath = UModelExportTexture(umodelExe, packagesDir, pkgName,
                                                 profile.value("Diffuse", std::string{}), texturesDir);
    if (diffusePath.empty()) {
        outError = "Could not export body diffuse texture for " + car.name + ".";
        return false;
    }
    auto chassisPath = UModelExportTexture(umodelExe, packagesDir, pkgName,
                                           profile.value("Chassis", std::string{}), texturesDir);
    if (chassisPath.empty()) chassisPath = diffusePath;

    auto maskPath = UModelExportTexture(umodelExe, packagesDir, pkgName,
                                        profile.value("Mask", std::string{}), texturesDir);
    if (maskPath.empty()) {
        // "2": earlier versions saved this mask with red and blue swapped.
        maskPath = texturesDir / std::filesystem::u8path(stem + "_fallback_mask2.png");
        EnsureFallbackNeutralMask(diffusePath, maskPath);
    }

    outAssets.bodyId = car.id;
    outAssets.carName = car.name;
    outAssets.modelGltf = modelGltf;
    outAssets.wheelsGltf = std::filesystem::is_regular_file(wheelGltf, ec) ? wheelGltf : std::filesystem::path{};
    outAssets.bodyTexture = diffusePath;
    outAssets.chassisTexture = chassisPath;
    outAssets.maskTexture = maskPath;
    outAssets.wheelTexture = std::filesystem::is_regular_file(wheelTex, ec) ? wheelTex : std::filesystem::path{};
    outAssets.decalTexture.clear();
    outAssets.materialRoles = {0, 1};
    if (profile.contains("Roles") && profile["Roles"].is_array() && !profile["Roles"].empty()) {
        outAssets.materialRoles.clear();
        for (const auto& r : profile["Roles"]) outAssets.materialRoles.push_back(r.get<int>());
    }
    return true;
}

IWICImagingFactory* WicFactory() {
    static IWICImagingFactory* factory = nullptr;
    if (factory == nullptr) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                         IID_PPV_ARGS(&factory));
    }
    return factory;
}

template <typename T>
void SafeRelease(T*& ptr) {
    if (ptr != nullptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

}  // namespace

uint64_t CustomTexturesLibraryRevision() {
    return g_libraryRevision.load();
}

void BumpCustomTexturesLibraryRevision() {
    g_libraryRevision.fetch_add(1);
}

bool LoadStudioCatalog(const std::filesystem::path& assetsDir,
                       const std::filesystem::path& installRoot,
                       std::vector<StudioCar>& outCars,
                       std::string& outError) {
    outCars.clear();
    outError.clear();

    const auto catalogDir = assetsDir / L"tools" / L"rocketswap-textures" / L"assets";
    const auto bodiesPath = catalogDir / L"bodies_catalog.json";
    const auto skinsPath = catalogDir / L"skins_catalog.json";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(bodiesPath, ec)) {
        outError = "Car catalog is missing (assets/tools/rocketswap-textures/assets/bodies_catalog.json).";
        return false;
    }

    Json bodiesDoc, skinsDoc;
    try {
        std::ifstream bin(bodiesPath, std::ios::binary);
        bin >> bodiesDoc;
        if (std::filesystem::is_regular_file(skinsPath, ec)) {
            std::ifstream sin(skinsPath, std::ios::binary);
            sin >> skinsDoc;
        }
    } catch (const std::exception& exc) {
        outError = std::string("Could not parse car catalog: ") + exc.what();
        return false;
    }

    std::unordered_map<std::string, std::vector<StudioSkin>> skinsByCar;
    if (skinsDoc.is_object() && skinsDoc.contains("cars") && skinsDoc["cars"].is_object()) {
        for (const auto& [carName, carObj] : skinsDoc["cars"].items()) {
            if (!carObj.is_object() || !carObj.contains("skins") || !carObj["skins"].is_array())
                continue;
            auto& list = skinsByCar[Lower(carName)];
            for (const auto& skin : carObj["skins"]) {
                if (!skin.is_object() || skin.value("universal", false)) continue;
                const int sid = ParseJsonInt(skin, "id", 0);
                const std::string pkg = skin.value("skin_upk", std::string{});
                if (sid <= 0 || pkg.empty()) continue;
                list.push_back({sid, skin.value("name", "Decal " + std::to_string(sid)), pkg});
            }
        }
    }

    std::unordered_set<std::string> cookedUpks;
    if (!installRoot.empty()) {
        const auto cooked = installRoot / L"TAGame" / L"CookedPCConsole";
        for (const auto& entry : std::filesystem::directory_iterator(cooked, ec)) {
            if (entry.is_regular_file()) {
                cookedUpks.insert(Lower(entry.path().filename().string()));
            }
        }
    }

    if (!bodiesDoc.contains("bodies") || !bodiesDoc["bodies"].is_array()) {
        outError = "Invalid bodies_catalog.json structure.";
        return false;
    }
    for (const auto& b : bodiesDoc["bodies"]) {
        if (!b.is_object()) continue;
        const int id = ParseJsonInt(b, "id", -1);
        const std::string name = b.value("name", std::string{});
        const std::string upk = b.value("body_upk", std::string{});
        if (id < 0 || name.empty() || upk.empty()) continue;

        StudioCar car;
        car.id = id;
        car.name = name;
        car.bodyUpk = upk;
        car.popular = IsPopularBodyId(id);
        car.available = !cookedUpks.empty() && cookedUpks.contains(Lower(upk));
        if (auto it = skinsByCar.find(Lower(name)); it != skinsByCar.end()) {
            car.skins = it->second;
        }
        outCars.push_back(std::move(car));
    }

    std::sort(outCars.begin(), outCars.end(), [](const StudioCar& a, const StudioCar& b) {
        if (a.popular != b.popular) return a.popular;
        if (a.available != b.available) return a.available;
        return Lower(a.name) < Lower(b.name);
    });
    return !outCars.empty();
}

std::filesystem::path FindUModelExecutable(const std::filesystem::path& assetsDir) {
    std::error_code ec;
    const auto localTools = LocalDataRoot() / L"Tools" / L"umodel";
    const std::vector<std::filesystem::path> candidates = {
        assetsDir / L"tools" / L"umodel" / L"umodel_64.exe",
        assetsDir / L"tools" / L"umodel" / L"umodel.exe",
        localTools / L"umodel_64.exe",
        localTools / L"umodel.exe",
    };
    for (const auto& c : candidates) {
        if (std::filesystem::is_regular_file(c, ec)) return std::filesystem::weakly_canonical(c, ec);
    }
    return {};
}

bool VerifyFileSha256(const std::filesystem::path& filePath,
                      std::string_view expectedSha256Hex,
                      std::string& outError) {
    outError.clear();
    const std::string actual = update::Sha256FileHex(filePath);
    if (actual.empty()) {
        outError = "Could not hash downloaded UE Viewer archive for verification.";
        return false;
    }
    if (actual != expectedSha256Hex) {
        outError = "Downloaded UE Viewer archive failed SHA-256 verification and was rejected.";
        return false;
    }
    return true;
}

bool DownloadUModelExecutable(std::filesystem::path& outExecutable, std::string& outError) {
    outExecutable.clear();
    outError.clear();
    const auto root = LocalDataRoot();
    if (root.empty()) {
        outError = "Could not locate %LOCALAPPDATA% for tool storage.";
        return false;
    }

    HINTERNET session = WinHttpOpen(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64)",
                                    WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        outError = "Could not initialize Windows HTTP client.";
        return false;
    }
    WinHttpSetTimeouts(session, 10000, 10000, 30000, 30000);
    HINTERNET conn = WinHttpConnect(session, L"www.gildor.org", INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET req = conn ? WinHttpOpenRequest(conn, L"GET", L"/down/47/umodel/umodel_win32.zip",
                                              nullptr, L"https://www.gildor.org/en/projects/umodel",
                                              WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                         : nullptr;
    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    const bool policySet =
        req != nullptr &&
        WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy,
                         sizeof(redirectPolicy)) != FALSE;
    bool ok = false;
    std::vector<uint8_t> bytes;
    if (policySet &&
        WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                           WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
        DWORD status = 0, sz = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            std::array<uint8_t, 16384> buf{};
            for (;;) {
                DWORD read = 0;
                if (!WinHttpReadData(req, buf.data(), static_cast<DWORD>(buf.size()), &read)) break;
                if (read == 0) {
                    ok = true;
                    break;
                }
                if (bytes.size() + read > 32 * 1024 * 1024) break;
                bytes.insert(bytes.end(), buf.data(), buf.data() + read);
            }
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    WinHttpCloseHandle(session);

    if (!ok || bytes.empty()) {
        outError = "Could not download UE Viewer (umodel_win32.zip) from gildor.org.";
        return false;
    }

    const auto stamp = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto tmpZip = std::filesystem::temp_directory_path() /
                        (L"rs-umodel-download-" + std::to_wstring(stamp) + L".zip");
    std::error_code ec;
    {
        std::ofstream out(tmpZip, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out) {
            out.close();
            std::filesystem::remove(tmpZip, ec);
            outError = "Could not write downloaded UE Viewer archive to temporary folder.";
            return false;
        }
    }
    if (!VerifyFileSha256(tmpZip, kPinnedUModelArchiveSha256, outError)) {
        std::filesystem::remove(tmpZip, ec);
        return false;
    }

    const auto dest = root / L"Tools" / L"umodel";
    std::filesystem::create_directories(dest, ec);
    const bool extracted = ExtractZipSafely(tmpZip, dest, outError);
    std::filesystem::remove(tmpZip, ec);
    if (!extracted) return false;

    outExecutable = std::filesystem::is_regular_file(dest / L"umodel_64.exe", ec)
                        ? (dest / L"umodel_64.exe")
                        : (dest / L"umodel.exe");
    if (!std::filesystem::is_regular_file(outExecutable, ec)) {
        outError = "Downloaded archive did not contain umodel_64.exe.";
        return false;
    }
    return true;
}

bool PrepareCarAssets(const std::filesystem::path& assetsDir,
                      const std::filesystem::path& installRoot,
                      const std::filesystem::path& umodelExe,
                      const StudioCar& car,
                      int decalId,
                      PreparedCarAssets& outAssets,
                      std::string& outError) {
    outAssets = {};
    outError.clear();
    if (installRoot.empty()) {
        outError = "Select your Rocket League folder in Settings first.";
        return false;
    }
    if (umodelExe.empty() || !std::filesystem::is_regular_file(umodelExe)) {
        outError = "UE Viewer (umodel_64.exe) is missing.";
        return false;
    }

    std::error_code ec;
    const auto absAssets = std::filesystem::weakly_canonical(assetsDir, ec);
    const auto absInstall = std::filesystem::weakly_canonical(installRoot, ec);
    const auto absUModel = std::filesystem::weakly_canonical(umodelExe, ec);

    const auto bridge = absAssets / L"tools" / L"rocketswap-textures" / L"RocketSwap.Textures.exe";
    if (!std::filesystem::is_regular_file(bridge)) {
        outError = "RocketSwap.Textures.exe helper is missing.";
        return false;
    }

    const auto cookedDir = absInstall / L"TAGame" / L"CookedPCConsole";
    const auto cacheDir = LocalDataRoot() / L"GarageCache";
    std::filesystem::create_directories(cacheDir, ec);

    Json job{
        {"action", "prepare_garage"},
        {"cookedDir", Utf8(cookedDir.wstring())},
        {"cacheDir", Utf8(cacheDir.wstring())},
        {"exporterPath", Utf8(absUModel.wstring())},
        {"catalogDir", Utf8((absAssets / L"tools" / L"rocketswap-textures" / L"assets").wstring())},
        {"bodyId", car.id},
        {"decalId", decalId},
    };

    Json result;
    std::string bridgeErr;
    bool ok = RunTextureBridgeJob(bridge, job, result, bridgeErr);
    std::string decalWarning;

    if (!ok && decalId != 0) {
        decalWarning = bridgeErr.empty() ? "Selected stock decal could not be exported." : bridgeErr;
        job["decalId"] = 0;
        ok = RunTextureBridgeJob(bridge, job, result, bridgeErr);
    }

    if (ok) {
        outAssets.bodyId = car.id;
        outAssets.carName = car.name;
        outAssets.modelGltf = std::filesystem::u8path(result.value("model", std::string{}));
        outAssets.wheelsGltf = std::filesystem::u8path(result.value("wheels", std::string{}));
        outAssets.bodyTexture = std::filesystem::u8path(result.value("bodyTexture", std::string{}));
        outAssets.chassisTexture = std::filesystem::u8path(result.value("chassisTexture", std::string{}));
        outAssets.maskTexture = std::filesystem::u8path(result.value("bodyMaskTexture", std::string{}));
        outAssets.wheelTexture = std::filesystem::u8path(result.value("wheelTexture", std::string{}));
        outAssets.decalTexture = std::filesystem::u8path(result.value("decalTexture", std::string{}));
        outAssets.decalIsDiffuse = result.value("decalDiffuse", false);
        outAssets.warning = decalWarning;
        if (result.contains("materialRoles") && result["materialRoles"].is_array() &&
            !result["materialRoles"].empty()) {
            outAssets.materialRoles.clear();
            for (const auto& r : result["materialRoles"]) outAssets.materialRoles.push_back(r.get<int>());
        }
        return true;
    }

    if (FallbackPrepareCar(cacheDir, absUModel, car, outAssets, outError)) {
        outAssets.warning = decalWarning;
        return true;
    }
    // The helper's message names the real cause; the cache fallback's own
    // "could not locate / discover" text only says the fallback had nothing.
    if (!bridgeErr.empty()) outError = bridgeErr;
    return false;
}

bool LoadRgbaImage(const std::filesystem::path& path, RgbaImage& outImage, std::string& outError) {
    outImage = {};
    outError.clear();
    IWICImagingFactory* factory = WicFactory();
    if (!factory) {
        outError = "Windows Imaging Component unavailable.";
        return false;
    }

    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    HRESULT hr = factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                    WICDecodeMetadataCacheOnDemand, &decoder);
    if (SUCCEEDED(hr)) hr = decoder->GetFrame(0, &frame);
    if (SUCCEEDED(hr)) hr = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(hr)) {
        hr = converter->Initialize(frame, GUID_WICPixelFormat32bppRGBA,
                                   WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom);
    }

    UINT w = 0, h = 0;
    if (SUCCEEDED(hr)) hr = converter->GetSize(&w, &h);
    if (SUCCEEDED(hr) && w > 0 && h > 0 && w <= 8192 && h <= 8192) {
        const UINT stride = w * 4;
        outImage.width = static_cast<int>(w);
        outImage.height = static_cast<int>(h);
        outImage.pixels.resize(static_cast<size_t>(stride) * h);
        hr = converter->CopyPixels(nullptr, stride, static_cast<UINT>(outImage.pixels.size()),
                                   outImage.pixels.data());
    } else if (SUCCEEDED(hr)) {
        hr = E_FAIL;
    }

    SafeRelease(converter);
    SafeRelease(frame);
    SafeRelease(decoder);

    if (FAILED(hr) || !outImage.valid()) {
        outImage = {};
        outError = "Could not decode image: " + Utf8(path.filename().wstring());
        return false;
    }
    return true;
}

bool SaveRgbaPng(const std::filesystem::path& path, const RgbaImage& image,
                 bool forceOpaqueAlpha, std::string& outError) {
    outError.clear();
    if (!image.valid()) {
        outError = "Cannot save empty image.";
        return false;
    }
    IWICImagingFactory* factory = WicFactory();
    if (!factory) {
        outError = "Windows Imaging Component unavailable.";
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);

    std::vector<uint8_t> buffer = image.pixels;
    if (forceOpaqueAlpha) {
        for (size_t i = 3; i < buffer.size(); i += 4) buffer[i] = 255;
    }

    IWICStream* stream = nullptr;
    IWICBitmapEncoder* encoder = nullptr;
    IWICBitmapFrameEncode* frame = nullptr;
    IPropertyBag2* props = nullptr;

    HRESULT hr = factory->CreateStream(&stream);
    if (SUCCEEDED(hr)) hr = stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE);
    if (SUCCEEDED(hr)) hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
    if (SUCCEEDED(hr)) hr = encoder->Initialize(stream, WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr)) hr = encoder->CreateNewFrame(&frame, &props);
    if (SUCCEEDED(hr)) hr = frame->Initialize(props);
    if (SUCCEEDED(hr)) hr = frame->SetSize(static_cast<UINT>(image.width),
                                           static_cast<UINT>(image.height));
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppRGBA;
    if (SUCCEEDED(hr)) hr = frame->SetPixelFormat(&format);
    // SetPixelFormat reports the closest format the encoder supports. For PNG
    // that is BGRA, so the red and blue bytes have to change places.
    if (SUCCEEDED(hr) && IsEqualGUID(format, GUID_WICPixelFormat32bppBGRA)) {
        for (size_t i = 0; i + 3 < buffer.size(); i += 4) std::swap(buffer[i], buffer[i + 2]);
    } else if (SUCCEEDED(hr) && !IsEqualGUID(format, GUID_WICPixelFormat32bppRGBA)) {
        hr = WINCODEC_ERR_UNSUPPORTEDPIXELFORMAT;
    }
    if (SUCCEEDED(hr)) {
        const UINT stride = static_cast<UINT>(image.width * 4);
        hr = frame->WritePixels(static_cast<UINT>(image.height), stride,
                                static_cast<UINT>(buffer.size()), buffer.data());
    }
    if (SUCCEEDED(hr)) hr = frame->Commit();
    if (SUCCEEDED(hr)) hr = encoder->Commit();

    SafeRelease(props);
    SafeRelease(frame);
    SafeRelease(encoder);
    SafeRelease(stream);

    if (FAILED(hr)) {
        outError = "Could not write PNG file.";
        return false;
    }
    return true;
}

RgbaImage ResizeRgbaImage(const RgbaImage& source, int targetWidth, int targetHeight) {
    if (!source.valid() || targetWidth <= 0 || targetHeight <= 0) return {};
    if (source.width == targetWidth && source.height == targetHeight) return source;

    RgbaImage dst;
    dst.width = targetWidth;
    dst.height = targetHeight;
    dst.pixels.resize(static_cast<size_t>(targetWidth) * static_cast<size_t>(targetHeight) * 4);

    const float scaleX = static_cast<float>(source.width) / static_cast<float>(targetWidth);
    const float scaleY = static_cast<float>(source.height) / static_cast<float>(targetHeight);
    for (int y = 0; y < targetHeight; ++y) {
        const float sy = std::clamp((static_cast<float>(y) + 0.5f) * scaleY - 0.5f,
                                    0.0f, static_cast<float>(source.height - 1));
        const int y0 = static_cast<int>(sy);
        const int y1 = std::min(source.height - 1, y0 + 1);
        const float fy = sy - static_cast<float>(y0);

        for (int x = 0; x < targetWidth; ++x) {
            const float sx = std::clamp((static_cast<float>(x) + 0.5f) * scaleX - 0.5f,
                                        0.0f, static_cast<float>(source.width - 1));
            const int x0 = static_cast<int>(sx);
            const int x1 = std::min(source.width - 1, x0 + 1);
            const float fx = sx - static_cast<float>(x0);

            const size_t i00 = (static_cast<size_t>(y0) * source.width + x0) * 4;
            const size_t i10 = (static_cast<size_t>(y0) * source.width + x1) * 4;
            const size_t i01 = (static_cast<size_t>(y1) * source.width + x0) * 4;
            const size_t i11 = (static_cast<size_t>(y1) * source.width + x1) * 4;
            const size_t outIdx = (static_cast<size_t>(y) * targetWidth + x) * 4;

            for (size_t c = 0; c < 4; ++c) {
                const float top = source.pixels[i00 + c] * (1.0f - fx) + source.pixels[i10 + c] * fx;
                const float bot = source.pixels[i01 + c] * (1.0f - fx) + source.pixels[i11 + c] * fx;
                const float val = top * (1.0f - fy) + bot * fy;
                dst.pixels[outIdx + c] = static_cast<uint8_t>(std::clamp(val + 0.5f, 0.0f, 255.0f));
            }
        }
    }
    return dst;
}

bool InspectDecalTarget(const std::filesystem::path& assetsDir,
                        const std::filesystem::path& installRoot,
                        int skinId,
                        std::string& outError) {
    outError.clear();
    if (skinId <= 0) return true;
    std::error_code ec;
    const auto absAssets = std::filesystem::weakly_canonical(assetsDir, ec);
    const auto absInstall = std::filesystem::weakly_canonical(installRoot, ec);
    const auto bridge = absAssets / L"tools" / L"rocketswap-textures" / L"RocketSwap.Textures.exe";
    if (!std::filesystem::is_regular_file(bridge, ec)) {
        outError = "RocketSwap.Textures.exe helper is missing.";
        return false;
    }
    const auto cookedDir = absInstall / L"TAGame" / L"CookedPCConsole";
    Json job{
        {"action", "inspect_decal_target"},
        {"skinId", skinId},
        {"cookedDir", Utf8(cookedDir.wstring())},
    };
    Json result;
    std::string bridgeErr;
    RunTextureBridgeJob(bridge, job, result, bridgeErr);
    if (result.is_object() && result.value("ok", false)) return true;
    if (result.is_object() && result.contains("error") && result["error"].is_string() &&
        !result["error"].get<std::string>().empty()) {
        outError = result["error"].get<std::string>();
    } else if (!bridgeErr.empty()) {
        outError = bridgeErr;
    } else {
        outError = "The selected decal cannot be used as a full-color target. Choose another decal or No Decal.";
    }
    return false;
}

bool FilterUsableCarDecals(const std::filesystem::path& assetsDir,
                           const std::filesystem::path& installRoot,
                           const std::vector<int>& skinIds,
                           std::vector<int>& outValidIds) {
    outValidIds.clear();
    if (skinIds.empty()) return true;
    std::error_code ec;
    const auto absAssets = std::filesystem::weakly_canonical(assetsDir, ec);
    const auto absInstall = std::filesystem::weakly_canonical(installRoot, ec);
    const auto bridge = absAssets / L"tools" / L"rocketswap-textures" / L"RocketSwap.Textures.exe";
    if (!std::filesystem::is_regular_file(bridge, ec)) return false;
    const auto cookedDir = absInstall / L"TAGame" / L"CookedPCConsole";
    Json job{
        {"action", "inspect_car_decals"},
        {"skinIds", skinIds},
        {"cookedDir", Utf8(cookedDir.wstring())},
    };
    Json result;
    std::string bridgeErr;
    if (!RunTextureBridgeJob(bridge, job, result, bridgeErr)) return false;
    if (!result.is_object() || !result.value("ok", false) ||
        !result.contains("validSkinIds") || !result["validSkinIds"].is_array()) {
        return false;
    }
    for (const auto& v : result["validSkinIds"]) {
        if (v.is_number_integer()) outValidIds.push_back(v.get<int>());
    }
    return true;
}

bool ExportDecalZip(const std::filesystem::path& outZipPath,
                    int bodyId,
                    const std::string& decalName,
                    const RgbaImage& diffuse,
                    std::string& outError,
                    int targetSkinId) {
    outError.clear();
    const std::string cleanName = SanitizeName(decalName);
    const int safeSkinId = targetSkinId > 0 ? targetSkinId : 0;
    const auto stamp = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto stageDir = std::filesystem::temp_directory_path() /
                          (L"rs-decal-zip-" + std::to_wstring(stamp));
    std::error_code ec;
    std::filesystem::create_directories(stageDir, ec);

    const Json manifest{
        {cleanName, {
            {"BodyID", bodyId},
            {"SkinID", safeSkinId},
            {"Body", {{"Diffuse", "diffuse.png"}}},
        }},
    };
    {
        std::ofstream out(stageDir / L"decal.json", std::ios::binary | std::ios::trunc);
        out << manifest.dump(2);
        if (!out) {
            std::filesystem::remove_all(stageDir, ec);
            outError = "Could not write decal manifest.";
            return false;
        }
    }

    if (!SaveRgbaPng(stageDir / L"diffuse.png", diffuse, true, outError)) {
        std::filesystem::remove_all(stageDir, ec);
        return false;
    }

    std::filesystem::create_directories(outZipPath.parent_path(), ec);
    const bool zipped = CreateZipFromDirectory(stageDir, outZipPath, outError);
    std::filesystem::remove_all(stageDir, ec);
    return zipped;
}

bool SaveDecalToLibrary(int bodyId,
                        const std::string& carName,
                        const std::string& decalName,
                        const RgbaImage& diffuse,
                        std::filesystem::path& outFolder,
                        std::string& outError,
                        int targetSkinId,
                        const std::string& targetSkinName) {
    outFolder.clear();
    outError.clear();
    const int safeSkinId = targetSkinId > 0 ? targetSkinId : 0;
    const std::string equipLabel =
        safeSkinId > 0 && !targetSkinName.empty()
            ? (carName + " -> " + targetSkinName)
            : (safeSkinId > 0 ? (carName + " -> Decal " + std::to_string(safeSkinId))
                              : (carName + " -> No Decal"));
    const auto root = LocalDataRoot();
    if (root.empty()) {
        outError = "Could not locate %LOCALAPPDATA% for Custom Decals.";
        return false;
    }

    const std::string cleanName = SanitizeName(decalName);
    const auto modsDir = root / L"CustomTextures" / L"Mods" / L"Custom Decals";
    std::error_code ec;
    std::filesystem::create_directories(modsDir, ec);

    auto folder = modsDir / std::filesystem::u8path(cleanName);
    for (int suffix = 2; std::filesystem::exists(folder, ec); ++suffix) {
        folder = modsDir / std::filesystem::u8path(cleanName + " " + std::to_string(suffix));
    }
    std::filesystem::create_directories(folder / L"textures", ec);

    const auto zipPath = folder / L"uploaded-pack.zip";
    if (!ExportDecalZip(zipPath, bodyId, cleanName, diffuse, outError, safeSkinId)) {
        std::filesystem::remove_all(folder, ec);
        return false;
    }

    const auto primaryPng = folder / L"textures" / L"00-diffuse.png";
    if (!SaveRgbaPng(primaryPng, diffuse, true, outError)) {
        std::filesystem::remove_all(folder, ec);
        return false;
    }

    const Json manifest{
        {"type", "RocketSwap-custom-texture"},
        {"version", 3},
        {"category", "Custom Decals"},
        {"name", cleanName},
        {"bodyId", bodyId},
        {"skinId", safeSkinId},
        {"sourceSkinId", safeSkinId},
        {"bodyTextureMode", safeSkinId == 0},
        {"carBody", carName},
        {"targetSkinId", safeSkinId},
        {"equipTarget", equipLabel},
        {"archivePath", "uploaded-pack.zip"},
        {"manifestKey", "decal.json::" + cleanName},
        {"diffusePath", Utf8(primaryPng.wstring())},
        {"decalFields", {{"diffuse", Utf8(primaryPng.wstring())}}},
    };

    const auto modPath = folder / L"RocketSwap_custom_mod.RocketSwapcustom";
    {
        std::ofstream out(modPath, std::ios::binary | std::ios::trunc);
        out << manifest.dump(2);
        if (!out) {
            std::filesystem::remove_all(folder, ec);
            outError = "Could not save decal pack metadata.";
            return false;
        }
    }

    BumpCustomTexturesLibraryRevision();
    outFolder = folder;
    return true;
}

}  // namespace rs::backend
