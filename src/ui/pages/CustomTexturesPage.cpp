#include "ui/pages/CustomTexturesPage.h"
#include "app/Localization.h"
#include "backend/CatalogPaintability.h"
#include "backend/DecalStudio.h"
#include "backend/LoadoutBody.h"
#include <sstream>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <windows.h>
#include <commdlg.h>
#include <wincodec.h>

#include <nlohmann/json.hpp>

#include "backend/ZipArchive.h"
#include "ui/ConsoleLog.h"
#include "ui/components/Button.h"
#include "ui/components/Dropdown.h"
#include "ui/components/EmptyState.h"
#include "ui/components/PageHeader.h"
#include "ui/components/Panel.h"
#include "ui/components/SegmentedControl.h"
#include "ui/components/SearchField.h"
#include "ui/components/Toast.h"
#include "ui/components/Tooltip.h"
#include "ui/core/Draw.h"
#include "ui/core/Layout.h"
#include "ui/core/ScrollArea.h"
#include "ui/core/Widget.h"
#include "ui/theme/Theme.h"
#include "update/GameKeys.h"

namespace rs::ui {
namespace {

using Json = nlohmann::json;

enum TextureCategory { Decals = 0, Balls = 1, BoostHud = 2 };
constexpr const char* kCategoryNames[] = {"Custom Decals", "Custom Balls",
                                          "Boost HUD"};

std::filesystem::path LocalRoot() {
  wchar_t path[32768]{};
  if (!GetEnvironmentVariableW(L"LOCALAPPDATA", path,
                               static_cast<DWORD>(std::size(path))))
    return {};
  return std::filesystem::path(path) / L"RocketSwapRS" / L"CustomTextures";
}

std::filesystem::path ExeFolder() {
  wchar_t path[32768]{};
  GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
  return std::filesystem::path(path).parent_path();
}

std::string Utf8(const std::wstring& value) {
  if (value.empty()) return {};
  const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(),
                                       static_cast<int>(value.size()), nullptr,
                                       0, nullptr, nullptr);
  std::string result(static_cast<std::size_t>(std::max(0, size)), '\0');
  if (size > 0)
    WideCharToMultiByte(CP_UTF8, 0, value.data(),
                        static_cast<int>(value.size()), result.data(), size,
                        nullptr, nullptr);
  return result;
}

std::string Lower(std::string value) {
  std::transform(
      value.begin(), value.end(), value.begin(),
      [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}

std::string Sanitize(std::string value) {
  for (char& c : value)
    if (std::string("\\/:*?\"<>|").find(c) != std::string::npos || c == '\t' ||
        c == '\n')
      c = '_';
  while (!value.empty() && (value.back() == ' ' || value.back() == '.'))
    value.pop_back();
  return value.empty()
             ? "Texture Pack"
             : value.substr(0, std::min<std::size_t>(value.size(), 80));
}

// Hide generated archive identifiers without changing pack identity on disk.
std::string DisplayPackName(const std::string& name) {
  bool uuid = name.size() >= 36;
  for (size_t i = 0; uuid && i < 36; ++i)
    uuid = (i == 8 || i == 13 || i == 18 || i == 23)
               ? name[i] == '-'
               : std::isxdigit(static_cast<unsigned char>(name[i])) != 0;
  if (!uuid) return name;
  auto start = name.find_first_not_of(" -_", 36);
  if (start == std::string::npos) return "Untitled texture";
  std::string label = name.substr(start);
  if (label.starts_with("·")) {
    label.erase(0, std::string("·").size());
    label.erase(0, label.find_first_not_of(' '));
  }
  return label.empty() ? "Untitled texture" : label;
}

std::filesystem::path UniqueFolder(int category, const std::string& requested) {
  const auto parent =
      LocalRoot() / L"Mods" /
      std::filesystem::u8path(kCategoryNames[std::clamp(category, 0, 2)]);
  std::error_code ec;
  std::filesystem::create_directories(parent, ec);
  const std::string base = Sanitize(requested);
  auto candidate = parent / std::filesystem::u8path(base);
  for (int suffix = 2; std::filesystem::exists(candidate); ++suffix)
    candidate =
        parent / std::filesystem::u8path(base + " " + std::to_string(suffix));
  std::filesystem::create_directories(candidate, ec);
  return candidate;
}

std::vector<std::filesystem::path> FilesWithExtension(
    const std::filesystem::path& root, const std::string& extension) {
  std::vector<std::filesystem::path> result;
  std::error_code ec;
  for (const auto& file :
       std::filesystem::recursive_directory_iterator(root, ec))
    if (file.is_regular_file() &&
        Lower(file.path().extension().string()) == extension)
      result.push_back(file.path());
  std::sort(result.begin(), result.end());
  return result;
}

std::optional<std::filesystem::path> FindReferencedImage(
    const std::filesystem::path& extracted,
    const std::filesystem::path& manifest, const std::string& reference) {
  if (reference.empty()) return std::nullopt;
  std::string normal = reference;
  std::replace(normal.begin(), normal.end(), '\\', '/');
  while (normal.starts_with("../")) normal.erase(0, 3);
  const std::vector<std::filesystem::path> candidates = {
      manifest.parent_path() / std::filesystem::u8path(normal),
      extracted / std::filesystem::u8path(normal)};
  for (const auto& candidate : candidates)
    if (std::filesystem::is_regular_file(candidate) &&
        Lower(candidate.extension().string()) == ".png")
      return candidate;
  const std::string wanted =
      Lower(std::filesystem::u8path(normal).filename().string());
  for (const auto& png : FilesWithExtension(extracted, ".png"))
    if (Lower(png.filename().string()) == wanted) return png;
  return std::nullopt;
}

std::string CopyImage(const std::filesystem::path& source,
                      const std::filesystem::path& folder,
                      const std::string& stem) {
  std::error_code ec;
  std::string extension = Lower(source.extension().string());
  if (extension != ".png" && extension != ".jpg" && extension != ".jpeg")
    extension = ".png";
  const auto output =
      folder / std::filesystem::u8path(Sanitize(stem) + extension);
  std::filesystem::copy_file(
      source, output, std::filesystem::copy_options::overwrite_existing, ec);
  return ec ? std::string{} : output.filename().string();
}

bool WriteManifest(const std::filesystem::path& folder, Json manifest,
                   std::string& error) {
  const auto path = folder / L"RocketSwap_custom_mod.RocketSwapcustom";
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << manifest.dump(2);
  if (!out) {
    error = "RocketSwap could not save the imported texture pack.";
    return false;
  }
  return true;
}

int JsonInt(const Json& object, const char* key, int fallback = 0) {
  if (!object.contains(key)) return fallback;
  try {
    if (object[key].is_number_integer()) return object[key].get<int>();
    if (object[key].is_string())
      return std::stoi(object[key].get<std::string>());
  } catch (...) {
  }
  return fallback;
}

// Community Rocket League packs are not completely consistent about casing or
// whether a JSON file contains one direct entry or a map of named entries.
// Keep the importer tolerant here, while preserving the original Body field
// names for the reference decal patcher.
const Json* JsonField(const Json& object,
                      std::initializer_list<const char*> names) {
  if (!object.is_object()) return nullptr;
  for (const char* name : names) {
    if (object.contains(name)) return &object.at(name);
    const std::string wanted = Lower(name);
    for (auto it = object.begin(); it != object.end(); ++it)
      if (Lower(it.key()) == wanted) return &it.value();
  }
  return nullptr;
}

bool HasJsonField(const Json& object,
                  std::initializer_list<const char*> names) {
  return JsonField(object, names) != nullptr;
}

int JsonIntAny(const Json& object, std::initializer_list<const char*> names,
               int fallback = 0) {
  for (const char* name : names) {
    const Json* value = JsonField(object, {name});
    if (!value) continue;
    try {
      if (value->is_number_integer() || value->is_number_unsigned())
        return value->get<int>();
      if (value->is_string()) return std::stoi(value->get<std::string>());
    } catch (...) {
    }
  }
  return fallback;
}

std::string NormalizedFieldName(std::string value) {
  value = Lower(std::move(value));
  for (char& c : value)
    if (c == '.' || c == '-' || c == ' ' || c == '\\') c = '_';
  while (value.find("__") != std::string::npos)
    value.replace(value.find("__"), 2, "_");
  return value;
}

bool IsField(std::string value, std::initializer_list<const char*> names) {
  value = NormalizedFieldName(std::move(value));
  for (const char* name : names)
    if (value == NormalizedFieldName(name)) return true;
  return false;
}

bool IsDirectDecalEntry(const Json& value) {
  const Json* body = JsonField(value, {"Body"});
  const Json& fields = body && body->is_object() ? *body : value;
  return HasJsonField(value, {"BodyID", "BodyId", "SkinID", "SkinId"}) ||
         HasJsonField(fields,
                      {"1_Diffuse_Skin", "2_Diffuse_Skin_Mask", "Diffuse_Skin",
                       "Diffuse_Skin_Mask", "Skin_Mask", "Chassis.Diffuse",
                       "Chassis_Diffuse", "ChassisDiffuse"});
}

std::string CarLabel(int bodyId) {
  if (bodyId == -1) return "Universal skin";
  if (bodyId == 23) return "Octane";
  if (bodyId == 4284) return "Fennec";
  if (bodyId == 403 || bodyId == 4770) return "Dominus";
  return "Body " + std::to_string(bodyId);
}

std::string EquipTargetLabel(int bodyId, int skinId) {
  if (skinId <= 0) return CarLabel(bodyId) + " -> No Decal";
  try {
    const auto catalog = ExeFolder() / L"assets" / L"tools" /
                         L"rocketswap-textures" / L"assets" /
                         L"skins_catalog.json";
    Json root;
    std::ifstream input(catalog, std::ios::binary);
    input >> root;
    const auto cars = root.find("cars");
    if (cars != root.end() && cars->is_object())
      for (const auto& [carName, car] : cars->items()) {
        if (!car.is_object() || !car.contains("skins") ||
            !car["skins"].is_array())
          continue;
        for (const auto& skin : car["skins"])
          if (skin.is_object() && JsonInt(skin, "id", -1) == skinId)
            return CarLabel(bodyId) + " -> " +
                   skin.value("name", "Decal " + std::to_string(skinId));
      }
  } catch (...) {
  }
  return CarLabel(bodyId) + " -> Decal " + std::to_string(skinId);
}

struct DecalTarget {
  int id;
  std::string name;
  bool defaultOwned;
};

std::vector<DecalTarget> CompatibleDecalTargets(int bodyId) {
  static std::unordered_map<int, std::vector<DecalTarget>> cache;
  if (auto found = cache.find(bodyId); found != cache.end())
    return found->second;
  std::vector<DecalTarget> targets;
  try {
    Json bodies, skins;
    std::ifstream bodyInput(
        ExeFolder() /
        L"assets/tools/rocketswap-textures/assets/bodies_catalog.json");
    std::ifstream skinInput(
        ExeFolder() /
        L"assets/tools/rocketswap-textures/assets/skins_catalog.json");
    bodyInput >> bodies;
    skinInput >> skins;
    std::string bodyName;
    for (const auto& body : bodies.at("bodies"))
      if (JsonInt(body, "id", -2) == bodyId) {
        bodyName = body.value("name", std::string{});
        break;
      }
    if (bodyName.empty()) return cache[bodyId] = targets;
    for (const auto& [carName, car] : skins.at("cars").items()) {
      if (Lower(carName) != Lower(bodyName) || !car.is_object() ||
          !car.contains("skins") || !car["skins"].is_array())
        continue;
      for (const auto& skin : car["skins"]) {
        if (!skin.is_object()) continue;
        const int id = JsonInt(skin, "id", 0);
        const std::string package = skin.value("skin_upk", std::string{});
        if (id > 0 && !package.empty())
          targets.push_back(
              {id, skin.value("name", "Decal " + std::to_string(id)),
               skin.value("unlock_method", std::string{}) == "default"});
      }
      break;
    }
  } catch (...) {
  }
  std::sort(targets.begin(), targets.end(),
            [](const auto& left, const auto& right) {
              if (left.defaultOwned != right.defaultOwned)
                return left.defaultOwned;
              return Lower(left.name) < Lower(right.name);
            });
  return cache[bodyId] = targets;
}

int DecalTargetId(const Json& manifest) {
  return JsonInt(manifest, "targetSkinId", JsonInt(manifest, "skinId", 0));
}

std::pair<bool, std::string> ImportBall(const std::filesystem::path& source) {
  std::filesystem::path image = source;
  std::filesystem::path temporary;
  std::error_code ec;
  const std::string sourceExtension = Lower(source.extension().string());
  const bool directImage = sourceExtension == ".png" ||
                           sourceExtension == ".jpg" ||
                           sourceExtension == ".jpeg";
  if (!directImage) {
    temporary =
        LocalRoot() / L"ImportTemp" /
        std::to_wstring(static_cast<unsigned long long>(GetTickCount64()));
    std::filesystem::create_directories(temporary, ec);
    std::string extractionError;
    if (!backend::ExtractArchive(source, temporary, extractionError)) {
      std::filesystem::remove_all(temporary, ec);
      return {false, extractionError};
    }
    auto images = FilesWithExtension(temporary, ".png");
    const auto jpgs = FilesWithExtension(temporary, ".jpg");
    const auto jpegs = FilesWithExtension(temporary, ".jpeg");
    images.insert(images.end(), jpgs.begin(), jpgs.end());
    images.insert(images.end(), jpegs.begin(), jpegs.end());
    if (images.empty()) {
      std::filesystem::remove_all(temporary, ec);
      return {false, "The ball archive contains no PNG, JPG, or JPEG image."};
    }
    auto scoreBallImage = [](const std::filesystem::path& path) -> int {
      const std::string stem = Lower(path.stem().string());
      int score = 0;
      if (stem.find("diffuse") != std::string::npos ||
          stem.find("albedo") != std::string::npos ||
          stem.find("basecolor") != std::string::npos)
        score += 40;
      if (stem.size() >= 2 && stem.compare(stem.size() - 2, 2, "_d") == 0)
        score += 25;
      else if (stem.find("_d_") != std::string::npos)
        score += 25;
      if (stem.find("ball") != std::string::npos) score += 20;
      if (stem.find("color") != std::string::npos ||
          stem.find("tex") != std::string::npos)
        score += 10;
      if (stem.find("normal") != std::string::npos ||
          stem.find("norm") != std::string::npos ||
          stem.find("nrm") != std::string::npos ||
          (stem.size() >= 2 && stem.compare(stem.size() - 2, 2, "_n") == 0))
        score -= 80;
      if (stem.find("mask") != std::string::npos ||
          stem.find("rough") != std::string::npos ||
          stem.find("spec") != std::string::npos ||
          stem.find("metal") != std::string::npos ||
          stem.find("occl") != std::string::npos ||
          stem.find("emissive") != std::string::npos ||
          stem.find("bump") != std::string::npos ||
          stem.find("height") != std::string::npos)
        score -= 70;
      if (stem.find("preview") != std::string::npos ||
          stem.find("thumb") != std::string::npos ||
          stem.find("icon") != std::string::npos ||
          stem.find("banner") != std::string::npos ||
          stem.find("screenshot") != std::string::npos)
        score -= 60;
      return score;
    };
    image = *std::max_element(
        images.begin(), images.end(),
        [&](const std::filesystem::path& a, const std::filesystem::path& b) {
          const int sa = scoreBallImage(a);
          const int sb = scoreBallImage(b);
          if (sa != sb) return sa < sb;
          std::error_code sizeEcA, sizeEcB;
          const auto szA = std::filesystem::file_size(a, sizeEcA);
          const auto szB = std::filesystem::file_size(b, sizeEcB);
          return (sizeEcA ? 0ULL : szA) < (sizeEcB ? 0ULL : szB);
        });
  }
  const auto folder = UniqueFolder(Balls, source.stem().string());
  const std::string copied = CopyImage(image, folder, "ball");
  if (!temporary.empty()) std::filesystem::remove_all(temporary, ec);
  if (copied.empty())
    return {false, "RocketSwap could not copy the ball texture."};
  Json manifest{{"type", "RocketSwap-custom-texture"},
                {"version", 2},
                {"category", kCategoryNames[Balls]},
                {"name", source.stem().string()},
                {"diffusePath", copied}};
  std::string error;
  if (!WriteManifest(folder, std::move(manifest), error)) return {false, error};
  return {true, "Custom ball imported."};
}

std::pair<bool, std::string> RunBackendOutput(
    const std::filesystem::path& executable,
    const std::filesystem::path& config, std::string& text) {
  if (!std::filesystem::is_regular_file(executable))
    return {false, "The custom-texture runtime is missing."};
  const auto output =
      config.parent_path() / (config.stem().wstring() + L"_output.txt");
  SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE capture =
      CreateFileW(output.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &security,
                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (capture == INVALID_HANDLE_VALUE)
    return {false, "The texture result file could not be opened."};
  std::wstring command = L"\"" + executable.wstring() + L"\" --config \"" +
                         config.wstring() + L"\"";
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  startup.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
  startup.hStdOutput = capture;
  startup.hStdError = capture;
  startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  startup.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION process{};
  std::vector<wchar_t> mutableCommand(command.begin(), command.end());
  mutableCommand.push_back(L'\0');
  const BOOL started =
      CreateProcessW(executable.c_str(), mutableCommand.data(), nullptr,
                     nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                     executable.parent_path().c_str(), &startup, &process);
  CloseHandle(capture);
  if (!started)
    return {false, "RocketSwap could not start the custom-texture runtime."};
  const DWORD wait = WaitForSingleObject(process.hProcess, 10 * 60 * 1000);
  if (wait != WAIT_OBJECT_0) {
    TerminateProcess(process.hProcess, ERROR_TIMEOUT);
    WaitForSingleObject(process.hProcess, 5000);
  }
  DWORD code = 1;
  GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  {
    std::ifstream in(output, std::ios::binary);
    text.assign(std::istreambuf_iterator<char>(in), {});
  }
  std::error_code ec;
  std::filesystem::remove(output, ec);
  if (wait == WAIT_TIMEOUT) return {false, "The texture operation timed out."};
  // Python emits progress lines before its final JSON result. Keep the last
  // structured result rather than parsing the entire transcript as JSON.
  std::istringstream lines(text);
  std::string line, finalResult;
  while (std::getline(lines, line)) {
    const auto value = Json::parse(line, nullptr, false);
    if (value.is_object() && value.contains("success") &&
        value["success"].is_boolean())
      finalResult = value.dump();
  }
  if (!finalResult.empty()) text = finalResult;
  return {code == 0, text};
}

std::pair<bool, std::string> ImportDecalArchive(
    const std::filesystem::path& source) {
  const auto temporary =
      LocalRoot() / L"ImportTemp" /
      std::to_wstring(static_cast<unsigned long long>(GetTickCount64()));
  std::error_code ec;
  std::filesystem::create_directories(temporary, ec);
  std::filesystem::path archive = source;
  std::string error;
  if (Lower(source.extension().string()) != ".zip") {
    const auto extracted = temporary / L"extracted";
    std::filesystem::create_directories(extracted, ec);
    if (!backend::ExtractArchive(source, extracted, error)) {
      std::filesystem::remove_all(temporary, ec);
      return {false, error};
    }
    archive = temporary / L"uploaded-pack.zip";
    if (!backend::CreateZipFromDirectory(extracted, archive, error)) {
      std::filesystem::remove_all(temporary, ec);
      return {false, error.empty()
                         ? "RocketSwap could not convert the decal pack to ZIP."
                         : error};
    }
  }

  const auto runtime = ExeFolder() / L"assets" / L"tools" /
                       L"rocketswap-textures" / L"RocketSwap.Textures.exe";
  const auto job = temporary / L"inspect-decal.json";
  {
    std::ofstream output(job, std::ios::binary | std::ios::trunc);
    output << Json{{"action", "inspect_decal"},
                   {"archivePath", Utf8(archive.wstring())}}
                  .dump(2);
  }
  std::string response;
  auto [ran, detail] = RunBackendOutput(runtime, job, response);
  if (!ran) {
    std::filesystem::remove_all(temporary, ec);
    try {
      detail = Json::parse(response).value("message", detail);
    } catch (...) {
    }
    return {false, detail.empty()
                       ? "ChallengeCompleted could not parse this decal pack."
                       : detail};
  }

  Json inspection;
  try {
    inspection = Json::parse(response);
  } catch (...) {
    std::filesystem::remove_all(temporary, ec);
    return {false, "The reference decal parser returned an invalid result."};
  }
  if (!inspection.value("success", false) || !inspection.contains("variants") ||
      !inspection["variants"].is_array()) {
    const std::string message =
        inspection.value("message", "No valid decal variants were found.");
    std::filesystem::remove_all(temporary, ec);
    return {false, message};
  }

  int imported = 0;
  for (const Json& variant : inspection["variants"]) {
    if (!variant.is_object()) continue;
    const std::string key = variant.value("ManifestKey", std::string{});
    const int bodyId = variant.value("BodyId", -2);
    const int skinId = JsonInt(variant, "SkinId", 0);
    if (key.empty() || bodyId < -1) continue;
    const std::string car =
        variant.contains("car") && variant["car"].is_string()
            ? variant["car"].get<std::string>()
            : CarLabel(bodyId);
    const int storedSkinId = 0;
    const int targetSkinId = 0;
    const std::string skin =
        variant.contains("skin") && variant["skin"].is_string()
            ? variant["skin"].get<std::string>()
            : (skinId <= 0 ? "No Decal" : "Decal");
    const std::string label =
        variant.contains("label") && variant["label"].is_string()
            ? variant["label"].get<std::string>()
            : car + " - " + skin;
    const std::string displayName = source.stem().string() + " · " + label;
    const auto folder = UniqueFolder(Decals, displayName);
    const auto savedArchive = folder / L"uploaded-pack.zip";
    ec.clear();
    std::filesystem::copy_file(
        archive, savedArchive,
        std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
      std::filesystem::remove_all(folder, ec);
      std::filesystem::remove_all(temporary, ec);
      return {false, "RocketSwap could not preserve the uploaded decal pack."};
    }
    const auto textureFolder = folder / L"textures";
    const auto extractJob = temporary / L"extract-decal.json";
    {
      std::ofstream output(extractJob, std::ios::binary | std::ios::trunc);
      output << Json{{"action", "extract_decal"},
                     {"archivePath", Utf8(savedArchive.wstring())},
                     {"manifestKey", key},
                     {"outputDir", Utf8(textureFolder.wstring())}}
                    .dump(2);
    }
    std::string extractResponse;
    auto [extracted, extractDetail] =
        RunBackendOutput(runtime, extractJob, extractResponse);
    Json extraction;
    try {
      extraction = Json::parse(extractResponse);
    } catch (...) {
    }
    if (!extracted || !extraction.value("success", false) ||
        !extraction.contains("primaryPath") ||
        !extraction["primaryPath"].is_string()) {
      std::filesystem::remove_all(folder, ec);
      std::filesystem::remove_all(temporary, ec);
      return {
          false,
          extraction.value(
              "message",
              extractDetail.empty()
                  ? "RocketSwap could not extract the selected decal texture."
                  : extractDetail)};
    }
    const std::string primaryPath =
        extraction["primaryPath"].get<std::string>();
    Json manifest{{"type", "RocketSwap-custom-texture"},
                  {"version", 3},
                  {"category", kCategoryNames[Decals]},
                  {"name", displayName},
                  {"bodyId", bodyId},
                  {"skinId", storedSkinId},
                  {"sourceSkinId", skinId},
                  {"bodyTextureMode", true},
                  {"carBody", car},
                  {"targetSkinId", targetSkinId},
                  {"equipTarget",
                   bodyId >= 0 ? EquipTargetLabel(bodyId, 0) : std::string{}},
                  {"archivePath", savedArchive.filename().string()},
                  {"manifestKey", key},
                  {"diffusePath", primaryPath}};

    if (extraction.contains("fields") && extraction["fields"].is_object())
      manifest["decalFields"] = extraction["fields"];
    if (!WriteManifest(folder, std::move(manifest), error)) {
      std::filesystem::remove_all(temporary, ec);
      return {false, error};
    }
    ++imported;
  }
  std::filesystem::remove_all(temporary, ec);
  if (imported == 0)
    return {
        false,
        "ChallengeCompleted found no supported decal variants in this pack."};
  return {true,
          "Imported " + std::to_string(imported) +
              (imported == 1 ? " custom decal." : " custom decal variants.")};
}

std::pair<bool, std::string> ImportBoostArchive(
    const std::filesystem::path& source) {
  const auto temporary =
      LocalRoot() / L"ImportTemp" /
      std::to_wstring(static_cast<unsigned long long>(GetTickCount64()));
  std::error_code ec;
  std::filesystem::create_directories(temporary, ec);
  std::string error;
  if (!backend::ExtractArchive(source, temporary, error)) {
    std::filesystem::remove_all(temporary, ec);
    return {false, error};
  }
  int imported = 0;
  for (const auto& jsonPath : FilesWithExtension(temporary, ".json")) {
    Json root;
    try {
      std::ifstream in(jsonPath, std::ios::binary);
      in >> root;
    } catch (...) {
      continue;
    }
    if (!root.is_object()) continue;
    for (const auto& [variantName, value] : root.items()) {
      if (!value.is_object() || !value.contains("Background") ||
          !value.contains("Fill"))
        continue;
      const std::string displayName =
          source.stem().string() + " · " + variantName;
      const auto folder = UniqueFolder(BoostHud, displayName);
      Json textures = Json::object();
      const std::pair<const char*, const char*> roles[] = {
          {"Background", "Background"},
          {"Fill", "Fill"},
          {"Tint", "Tintable"},
          {"FillTintablePortion", "Tintable"},
          {"Glow", "Glow"}};
      for (const auto& [sourceKey, destinationKey] : roles) {
        if (!value.contains(sourceKey) || !value[sourceKey].is_string() ||
            textures.contains(destinationKey))
          continue;
        const auto image = FindReferencedImage(
            temporary, jsonPath, value[sourceKey].get<std::string>());
        if (!image) continue;
        const std::string copied = CopyImage(*image, folder, destinationKey);
        if (!copied.empty()) textures[destinationKey] = copied;
      }
      if (!textures.contains("Background") || !textures.contains("Fill")) {
        std::filesystem::remove_all(folder, ec);
        continue;
      }
      Json manifest{{"type", "RocketSwap-custom-texture"},
                    {"version", 2},
                    {"category", kCategoryNames[BoostHud]},
                    {"name", displayName},
                    {"textures", textures}};
      if (!WriteManifest(folder, std::move(manifest), error)) {
        std::filesystem::remove_all(temporary, ec);
        return {false, error};
      }
      ++imported;
    }
  }
  std::filesystem::remove_all(temporary, ec);
  if (imported == 0)
    return {false,
            "No valid boost HUD manifest with Background and Fill images was "
            "found."};
  return {true, "Imported " + std::to_string(imported) +
                    (imported == 1 ? " boost HUD." : " boost HUD variants.")};
}

std::pair<bool, std::string> ImportPack(int category,
                                        const std::filesystem::path& source) {
  if (category == Balls) return ImportBall(source);
  if (category == Decals) return ImportDecalArchive(source);
  return ImportBoostArchive(source);
}

std::pair<bool, std::string> RunBackend(const std::filesystem::path& executable,
                                        const std::filesystem::path& config) {
  std::string text;
  const auto run = RunBackendOutput(executable, config, text);
  if (text.empty())
    return {false,
            run.first ? "The texture runtime returned no result." : run.second};
  std::string message = text;
  try {
    const auto json = Json::parse(text);
    message = json.value("message", text);
    if (!json.value("success", false)) return {false, message};
  } catch (...) {
    return {false, "The texture runtime returned an invalid result: " +
                       text.substr(0, 1500)};
  }
  return {run.first,
          message.empty() ? "Texture operation completed." : message};
}

std::filesystem::path BackupFolder(int category) {
  return LocalRoot() / L"Backups" /
         std::filesystem::u8path(kCategoryNames[category]) / L"_Active";
}

std::filesystem::path RecordPath(int category) {
  const char* records[] = {"custom_decal_ranges.json",
                           "custom_ball_ranges.json",
                           "boost_meter_ranges.json"};
  return BackupFolder(category) / std::filesystem::u8path(records[category]);
}

std::string ActivePackName(int category) {
  const auto backup = BackupFolder(category);
  if (category == Decals) {
    bool hasActivePatch =
        std::filesystem::is_regular_file(RecordPath(category)) ||
        std::filesystem::is_regular_file(backup / L"fennec_none_material.json") ||
        std::filesystem::is_regular_file(backup / L"no_decal_slot.json");
    if (!hasActivePatch && std::filesystem::is_directory(backup))
      for (const auto& file : std::filesystem::directory_iterator(backup)) {
        if (!file.is_regular_file()) continue;
        const auto ext = file.path().extension();
        hasActivePatch |=
            ext == L".bin" || ext == L".full-package" ||
            (ext == L".upk" && file.path().filename() !=
                                   L"body_grain_SF.none-material.vanilla.upk");
      }
    if (!hasActivePatch) return {};
  }
  std::ifstream in(backup / L"active-pack.txt", std::ios::binary);
  std::string name;
  std::getline(in, name);
  return name;
}

void ResolveManifestPaths(Json& manifest, const std::filesystem::path& folder) {
  const char* fields[] = {"diffusePath",
                          "skinPath",
                          "maskPath",
                          "chassisDiffusePath",
                          "skinPackageTexturePath",
                          "trimSheetPath",
                          "archivePath"};
  for (const char* field : fields)
    if (manifest.contains(field) && manifest[field].is_string()) {
      auto path = std::filesystem::u8path(manifest[field].get<std::string>());
      if (path.is_relative()) path = folder / path;
      manifest[field] = Utf8(path.wstring());
    }
  if (manifest.contains("textures") && manifest["textures"].is_object())
    for (auto& [key, value] : manifest["textures"].items())
      if (value.is_string()) {
        auto path = std::filesystem::u8path(value.get<std::string>());
        if (path.is_relative()) path = folder / path;
        value = Utf8(path.wstring());
      }
  if (manifest.contains("decalFields") && manifest["decalFields"].is_object())
    for (auto& [key, value] : manifest["decalFields"].items())
      if (value.is_string()) {
        auto path = std::filesystem::u8path(value.get<std::string>());
        if (path.is_relative()) path = folder / path;
        value = Utf8(path.wstring());
      }
}

std::vector<std::pair<std::string, std::string>> TextureFields(
    const Json& config) {
  std::vector<std::pair<std::string, std::string>> fields;
  for (const char* group : {"textures", "decalFields"})
    if (config.contains(group) && config[group].is_object())
      for (const auto& [key, value] : config[group].items())
        if (value.is_string())
          fields.emplace_back(key, value.get<std::string>());
  for (const char* key :
       {"diffusePath", "skinPath", "maskPath", "chassisDiffusePath",
        "skinPackageTexturePath", "trimSheetPath"})
    if (config.contains(key) && config[key].is_string()) {
      const auto path = config[key].get<std::string>();
      if (std::none_of(fields.begin(), fields.end(),
                       [&](const auto& f) { return f.second == path; }))
        fields.emplace_back(key, path);
    }
  return fields;
}

std::string ValidateTextures(const Json& config, int category,
                             const PageContext& context) {
  if (!config.is_object()) return "Invalid pack manifest. [RS-T01]";
  if (category != BoostHud &&
      (!config.contains("diffusePath") || !config["diffusePath"].is_string() ||
       config["diffusePath"].get<std::string>().empty()))
    return "Missing primary texture. Reimport this pack. [RS-T02]";
  if (category == BoostHud &&
      (!config.contains("textures") || !config["textures"].is_object() ||
       !config["textures"].contains("Background") ||
       !config["textures"]["Background"].is_string() ||
       !config["textures"].contains("Fill") ||
       !config["textures"]["Fill"].is_string()))
    return "HUD needs Background and Fill images. [RS-T02]";
  if (category == Decals) {
    try {
      const int body = config.value("bodyId", -1);
      if (body < 0) return "Choose a compatible car body. [RS-T03]";
      std::string bodyName;
      if (body >= 0) {
        Json catalog;
        std::ifstream in(
            ExeFolder() /
            L"assets/tools/rocketswap-textures/assets/bodies_catalog.json");
        in >> catalog;
        bool found = false;
        for (const auto& entry : catalog.at("bodies"))
          if (entry.value("id", std::string{}) == std::to_string(body)) {
            found = true;
            bodyName = entry.value("name", std::string{});
          }
        if (!found) return "This car body is not supported. [RS-T03]";
      }
      if (config.value("bodyTextureMode", false) &&
          config.value("skinId", 0) != 0)
        return "Custom decals must use No Decal. [RS-T03]";
    } catch (...) {
      return "Cannot verify car compatibility. Reinstall the texture helper. "
             "[RS-T03]";
    }
  }
  const auto fields = TextureFields(config);
  if (fields.empty())
    return "No texture images found. Reimport this pack. [RS-T02]";
  for (const auto& [name, path] : fields) {
    const auto ext = Lower(std::filesystem::u8path(path).extension().string());
    if (ext != ".png" &&
        !(category == Balls && (ext == ".jpg" || ext == ".jpeg")))
      return "Unsupported image format; use PNG" +
             std::string(category == Balls ? " or JPEG." : ".") + " [RS-T04]";
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    UINT width = 0, height = 0;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                  CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr))
      hr = factory->CreateDecoderFromFilename(
          std::filesystem::u8path(path).c_str(), nullptr, GENERIC_READ,
          WICDecodeMetadataCacheOnDemand, &decoder);
    if (SUCCEEDED(hr)) hr = decoder->GetFrame(0, &frame);
    if (SUCCEEDED(hr)) hr = frame->GetSize(&width, &height);
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();
    if (FAILED(hr)) return "An image is missing or unreadable. [RS-T05]";
    if (width < 1 || height < 1 || width > 8192 || height > 8192)
      return "Image dimensions must be between 1 and 8192 pixels. [RS-T06]";
    if (!context.textures || !context.textures->Get(path).valid())
      return "An image is missing or unreadable. [RS-T05]";
  }
  return {};
}

std::pair<bool, std::string> DeletePack(const std::filesystem::path& folder) {
  std::error_code ec;
  std::filesystem::remove_all(folder, ec);
  return ec ? std::pair{false, "RocketSwap could not remove the texture pack."}
            : std::pair{true, "Texture pack removed."};
}

const char* CategoryDescription(int category) {
  if (category == Decals)
    return "Import compatible Rocket League decal packs and apply them "
           "locally.";
  if (category == Balls) return "Import and apply local custom ball textures.";
  return "Import compatible Rocket League boost meter designs for the local "
         "HUD.";
}

}  // namespace

bool CustomTexturesPage::RestoreSessionTextures(
    const std::filesystem::path& assets, const std::string& installPath) {
  bool success = true;
  for (int category = 0; category < 3; ++category) {
    // Decals are applied to the car's local package before the game starts.
    // Closing or reopening RocketSwap must not silently undo one before
    // Rocket League has loaded it. The page's Restore action owns removal.
    if (category == Decals) continue;
    try {
      const auto backup = BackupFolder(category);
      if (!std::filesystem::is_directory(backup)) continue;
      const auto marker = backup / L"active-pack.txt";
      bool haveBackup = std::filesystem::is_regular_file(RecordPath(category));
      for (const auto& file : std::filesystem::directory_iterator(backup)) {
        const auto ext = file.path().extension();
        haveBackup |=
            file.is_regular_file() &&
            (ext == L".bin" || ext == L".full-package" || ext == L".upk");
      }
      if (!haveBackup && !std::filesystem::exists(marker)) continue;
      const auto tools = assets / L"tools" / L"custom-textures";
      if (!update::HaveGameKeys(assets)) throw std::runtime_error(update::kGameKeysMissing);
      const bool python =
          category == Balls ||
          (category == Decals &&
           std::filesystem::is_regular_file(RecordPath(Decals)));
      const auto runtime =
          python
              ? tools / L"runtime" / L"rocketswap_custom_texture_injector.exe"
              : assets / L"tools" / L"rocketswap-textures" /
                    L"RocketSwap.Textures.exe";
      const char* actions[] = {"restore", "restore_ball",
                               "restore_boost_meter"};
      const auto job = backup / L"session-restore.json";
      Json config{{"action", actions[category]},
                  {"cookedDir", Utf8((std::filesystem::u8path(installPath) /
                                      L"TAGame" / L"CookedPCConsole")
                                         .wstring())},
                  {"backupDir", Utf8(backup.wstring())},
                  {"workDir", Utf8((LocalRoot() / L"Work").wstring())},
                  {"itemsPath", Utf8((tools / L"items.json").wstring())},
                  {"texconvPath", Utf8((tools / L"texconv.exe").wstring())},
                  {"vanillaBackupDir",
                   Utf8((LocalRoot() / L"Backups" / L"_Vanilla").wstring())},
                  {"keysPath", Utf8((tools / L"keys.txt").wstring())}};
      {
        std::ofstream out(job);
        out << config.dump(2);
        if (!out) throw std::runtime_error("Cannot save texture restore job.");
      }
      const auto result = RunBackend(runtime, job);
      std::error_code ec;
      std::filesystem::remove(job, ec);
      if (result.first)
        std::filesystem::remove(marker, ec);
      else {
        success = false;
        LogError("Texture cleanup", result.second);
      }
    } catch (const std::exception& error) {
      success = false;
      LogError("Texture cleanup", error.what());
    }
  }
  return success;
}

#ifndef ROCKETSWAP_TEXTURE_VALIDATION_TEST
void CustomTexturesPage::Refresh() {
  packs_.clear();
  std::error_code ec;
  const auto root = LocalRoot() / L"Mods" /
                    std::filesystem::u8path(kCategoryNames[category_]);
  std::filesystem::create_directories(root, ec);
  for (const auto& file :
       std::filesystem::recursive_directory_iterator(root, ec)) {
    if (!file.is_regular_file() ||
        !file.path().filename().string().ends_with(".RocketSwapcustom"))
      continue;
    std::string name = file.path().parent_path().filename().string();
    std::string equipTarget;
    try {
      Json manifest;
      std::ifstream in(file.path(), std::ios::binary);
      in >> manifest;
      name = manifest.value("name", name);
      equipTarget = manifest.value("equipTarget", std::string{});
      if (category_ == Decals) {
        const int bodyId = manifest.value("bodyId", -1);
        equipTarget = bodyId >= 0 ? EquipTargetLabel(bodyId, 0)
                                  : "Active car - No Decal";
      }
    } catch (...) {
    }
    packs_.push_back({name, category_, file.path().string(), equipTarget});
  }
  std::sort(packs_.begin(), packs_.end(), [](const Pack& a, const Pack& b) {
    return Lower(a.name) < Lower(b.name);
  });
  loaded_ = true;
  libraryRevision_ = backend::CustomTexturesLibraryRevision();
}

void CustomTexturesPage::Upload(const PageContext&) {
  if (working_) return;
  wchar_t selected[32768]{};
  OPENFILENAMEW dialog{};
  dialog.lStructSize = sizeof(dialog);
  dialog.hwndOwner = GetActiveWindow();
  dialog.lpstrFile = selected;
  dialog.nMaxFile = static_cast<DWORD>(std::size(selected));
  dialog.lpstrFilter =
      category_ == Balls
          ? L"Texture packs "
            L"(*.zip;*.7z;*.png;*.jpg;*.jpeg)\0*.zip;*.7z;*.png;*.jpg;*."
            L"jpeg\0All files\0*.*\0"
          : L"Texture packs (*.zip;*.7z)\0*.zip;*.7z\0All files\0*.*\0";
  dialog.Flags =
      OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
  if (!GetOpenFileNameW(&dialog)) return;
  const std::filesystem::path source(selected);
  const std::string extension = Lower(source.extension().string());
  if ((category_ != Balls && extension != ".zip" && extension != ".7z") ||
      (category_ == Balls && extension != ".zip" && extension != ".7z" &&
       extension != ".png" && extension != ".jpg" && extension != ".jpeg")) {
    PushToast(ToastTone::Error, kCategoryNames[category_],
              category_ == Balls
                  ? "Choose a ZIP, 7Z, PNG, JPG, or JPEG texture."
                  : "Choose a supported ZIP or 7Z pack.");
    return;
  }
  working_ = importing_ = true;
  workingName_ = source.stem().string();
  const int selectedCategory = category_;
  task_ = std::async(std::launch::async, [selectedCategory, source] {
    return ImportPack(selectedCategory, source);
  });
}

void CustomTexturesPage::Start(const Pack& pack, bool restore,
                               const PageContext& context) try {
  if (working_) return;
  context.services.game->Refresh();
  const auto& game = context.services.game->Status();
  if (game.running) {
    PushToast(ToastTone::Error, kCategoryNames[pack.category],
              "Close Rocket League before changing local textures.");
    return;
  }
  if (!game.installed || game.installPath.empty()) {
    PushToast(ToastTone::Error, kCategoryNames[pack.category],
              "Rocket League was not detected.");
    return;
  }
  Json config = Json::object();
  Json manifest = Json::object();
  if (!pack.manifest.empty()) {
    try {
      std::ifstream in(pack.manifest, std::ios::binary);
      in >> manifest;
    } catch (...) {
      PushToast(ToastTone::Error, kCategoryNames[pack.category],
                "The texture manifest is invalid.");
      return;
    }
  }
  // The page-wide Restore action has no Pack manifest. Recover the active
  // pack's target so older releases can also undo its material redirect.
  if (restore && pack.category == Decals && pack.manifest.empty()) {
    const auto activeName = ActivePackName(Decals);
    std::error_code searchError;
    const auto library = LocalRoot() / L"Mods" / L"Custom Decals";
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(library, searchError)) {
      if (!entry.is_regular_file() ||
          !entry.path().filename().string().ends_with(".RocketSwapcustom"))
        continue;
      try {
        Json candidate;
        std::ifstream input(entry.path(), std::ios::binary);
        input >> candidate;
        if (candidate.value("name", std::string{}) == activeName) {
          manifest = std::move(candidate);
          break;
        }
      } catch (...) {
      }
    }
  }
  if (!restore) config = manifest;
  if (!config.is_object() ||
      (config.contains("bodyId") && !config["bodyId"].is_number_integer()) ||
      (config.contains("skinId") && !config["skinId"].is_number_integer())) {
    PushToast(ToastTone::Error, "Texture validation",
              "Invalid pack fields. Reimport this pack. [RS-T01]");
    return;
  }
  const auto folder = std::filesystem::path(pack.manifest).parent_path();
  ResolveManifestPaths(config, folder);
  const int bodyId =
      pack.category == Decals ? JsonInt(manifest, "bodyId", -1) : -1;
  const int selectedSkinId = 0;
  const bool redirectMaterial = false;
  backend::Item targetItem, sourceItem;
  backend::Paint noPaint;
  if (!restore && pack.category == Decals) {
    if (JsonInt(config, "bodyId", -1) < 0) {
      const auto* loadout = context.services.loadouts
                                ? context.services.loadouts->Active()
                                : nullptr;
      const backend::Item* body = nullptr;
      if (loadout && context.services.items)
        for (const auto& slot : loadout->slots)
          if (slot.category == backend::ItemCategory::Body) {
            body = backend::ResolveLoadoutBody(context.services.items->All(),
                                               slot.itemId);
            break;
          }
      if (!body || body->category != backend::ItemCategory::Body ||
          body->productId <= 0) {
        PushToast(ToastTone::Error, "Custom decal",
                  "Select your car in Equip Items before applying a universal pack.");
        return;
      }
      config["bodyId"] = body->productId;
      config["carBody"] = body->name;
    }
    config["skinId"] = 0;
    config["targetSkinId"] = 0;
    config["bodyTextureMode"] = true;
    config["fullColorCarrier"] = false;
    config.erase("skinPackageTexturePath");
  }
  config["routeThroughNoDecal"] = false;
  pendingDecalProductId_ = 0;
  pendingDecalEquipTarget_ =
      (!restore && pack.category == Decals)
          ? EquipTargetLabel(config.value("bodyId", -1), selectedSkinId)
          : std::string{};
  const char* applyActions[] = {"apply", "apply_ball", "apply_boost_meter"};
  const char* restoreActions[] = {"restore", "restore_ball",
                                  "restore_boost_meter"};
  config["action"] =
      restore ? restoreActions[pack.category] : applyActions[pack.category];
  const auto tools = ExeFolder() / L"assets" / L"tools" / L"custom-textures";
  std::error_code ec;
  // Upgrade decals imported by earlier RocketSwap builds on first use. Those
  // manifests retained only the source archive; the fixed-slot runtime needs
  // the selected variant's actual PNG path.
  if (!restore && pack.category == Decals &&
      (!config.contains("diffusePath") || !config["diffusePath"].is_string())) {
    const auto bridge = ExeFolder() / L"assets" / L"tools" /
                        L"rocketswap-textures" / L"RocketSwap.Textures.exe";
    const auto extractJob = folder / L"extract-decal.json";
    const auto outputFolder = folder / L"textures";
    {
      std::ofstream output(extractJob, std::ios::binary | std::ios::trunc);
      output << Json{{"action", "extract_decal"},
                     {"archivePath",
                      config.value("archivePath", std::string{})},
                     {"manifestKey",
                      config.value("manifestKey", std::string{})},
                     {"outputDir", Utf8(outputFolder.wstring())}}
                    .dump(2);
    }
    std::string response;
    auto [ok, detail] = RunBackendOutput(bridge, extractJob, response);
    std::filesystem::remove(extractJob, ec);
    Json extraction = Json::object();
    try {
      extraction = Json::parse(response);
    } catch (...) {
    }
    if (!extraction.is_object()) extraction = Json::object();
    if (!ok || !extraction.value("success", false) ||
        !extraction.contains("primaryPath") ||
        !extraction["primaryPath"].is_string()) {
      PushToast(
          ToastTone::Error, "Decals",
          extraction
              .value("message",
                     detail.empty()
                         ? "The selected decal texture could not be prepared."
                         : detail)
              .c_str());
      return;
    }
    const std::string primaryPath =
        extraction["primaryPath"].get<std::string>();
    config["diffusePath"] = primaryPath;

    if (extraction.contains("fields") && extraction["fields"].is_object())
      config["decalFields"] = extraction["fields"];
  }
  if (!restore) {
    const auto issue = ValidateTextures(config, pack.category, context);
    if (!issue.empty()) {
      PushToast(ToastTone::Error, "Texture validation", issue.c_str());
      return;
    }
  }
  if (!update::HaveGameKeys(tools.parent_path().parent_path())) {
    PushToast(ToastTone::Error, "Game keys", update::kGameKeysMissing);
    return;
  }
  const auto backup = BackupFolder(pack.category);
  const auto configRoot = LocalRoot() / L"Configs";
  const auto cooked = std::filesystem::u8path(game.installPath) / L"TAGame" /
                      L"CookedPCConsole";
  std::filesystem::create_directories(configRoot, ec);
  std::filesystem::create_directories(backup, ec);
  config["cookedDir"] = Utf8(cooked.wstring());
  config["backupDir"] = Utf8(backup.wstring());
  config["vanillaBackupDir"] =
      Utf8((LocalRoot() / L"Backups" / L"_Vanilla").wstring());
  config["workDir"] = Utf8((LocalRoot() / L"Work").wstring());
  config["keysPath"] = Utf8((tools / L"keys.txt").wstring());
  config["itemsPath"] = Utf8((tools / L"items.json").wstring());
  config["texconvPath"] = Utf8((tools / L"texconv.exe").wstring());
  const auto configPath =
      configRoot /
      std::filesystem::u8path(Sanitize(pack.name) +
                              (restore ? "_restore.json" : "_apply.json"));
  {
    std::ofstream out(configPath, std::ios::binary | std::ios::trunc);
    out << config.dump(2);
    out.close();
    if (!out)
      throw std::runtime_error(
          "Could not save the texture job. Check folder permissions and free "
          "space.");
  }
  // Balls use the fixed-slot runtime. Custom decals patch stock body textures
  // with SkinID 0; prior named-material redirects are restored below.
  const bool restorePythonDecal =
      pack.category == Decals && restore &&
      std::filesystem::is_regular_file(RecordPath(Decals));
  const auto injector =
      (pack.category == Balls || restorePythonDecal)
          ? tools / L"runtime" / L"rocketswap_custom_texture_injector.exe"
          : ExeFolder() / L"assets" / L"tools" / L"rocketswap-textures" /
                L"RocketSwap.Textures.exe";
  const auto marker = backup / L"active-pack.txt";
  const auto redirectRecord = backup / L"decal-target-redirect.json";
  std::optional<backend::AppliedSwap> previousRedirect;
  if (pack.category == Decals &&
      std::filesystem::is_regular_file(redirectRecord)) {
    Json record;
    std::ifstream input(redirectRecord, std::ios::binary);
    input >> record;
    previousRedirect = backend::AppliedSwap{
        record.at("targetName").get<std::string>(),
        record.at("donorName").get<std::string>(), "Decal", "none"};
  }
  if (pack.category == Decals && !previousRedirect) {
    const auto activeName = ActivePackName(Decals);
    if (!activeName.empty()) {
      std::error_code ignored;
      const auto library = LocalRoot() / L"Mods" / L"Custom Decals";
      for (const auto& entry :
           std::filesystem::recursive_directory_iterator(library, ignored)) {
        if (!entry.is_regular_file() ||
            !entry.path().filename().string().ends_with(".RocketSwapcustom"))
          continue;
        Json oldPack;
        try {
          std::ifstream input(entry.path(), std::ios::binary);
          input >> oldPack;
        } catch (...) {
          continue;
        }
        if (oldPack.value("name", std::string{}) != activeName) continue;
        const int oldTarget = DecalTargetId(oldPack);
        int oldSource = JsonInt(oldPack, "skinId", 0);
        if (oldSource <= 0 && JsonInt(oldPack, "bodyId", -1) == 4284)
          oldSource = 8913;
        const auto& items = context.services.items->All();
        const auto target = std::find_if(items.begin(), items.end(),
                                         [&](const backend::Item& item) {
                                           return item.productId == oldTarget;
                                         });
        const auto donor = std::find_if(items.begin(), items.end(),
                                        [&](const backend::Item& item) {
                                          return item.productId == oldSource;
                                        });
        if (oldTarget != oldSource && target != items.end() &&
            donor != items.end())
          previousRedirect =
              backend::AppliedSwap{target->name, donor->name, "Decal", "none"};
        break;
      }
    }
  }
  working_ = true;
  workingName_ = pack.name;
  restoring_ = restore;
  auto* swaps = context.services.swaps;
  task_ = std::async(std::launch::async, [injector, configPath, marker, restore,
                                          name = pack.name, redirectMaterial,
                                          swaps, targetItem, sourceItem,
                                          noPaint, previousRedirect,
                                          redirectRecord] {
    // Only the currently selected replacement may point to this artwork.
    // Otherwise applying a second pack also changes every earlier target.
    if (previousRedirect) {
      const auto& active = swaps->Active();
      const bool ours = std::any_of(
          active.begin(), active.end(), [&](const backend::AppliedSwap& swap) {
            return swap.targetName == previousRedirect->targetName &&
                   swap.donorName == previousRedirect->donorName &&
                   swap.paint == "none";
          });
      if (ours && !swaps->Revert(*previousRedirect))
        return std::pair{
            false, "The previous custom decal target could not be restored: " +
                       swaps->LastError()};
      std::error_code ignored;
      std::filesystem::remove(redirectRecord, ignored);
    }
    std::pair<bool, std::string> result = RunBackend(injector, configPath);
    if (result.first && redirectMaterial) {
      const backend::AppliedSwap mapping{targetItem.name, sourceItem.name,
                                         "Decal", "none"};
      if (restore) {
        const auto& active = swaps->Active();
        const bool ours =
            std::any_of(active.begin(), active.end(),
                        [&](const backend::AppliedSwap& swap) {
                          return swap.targetName == mapping.targetName &&
                                 swap.donorName == mapping.donorName;
                        });
        if (ours && !swaps->Revert(mapping))
          result = {false,
                    "The texture was restored, but its item redirect could not "
                    "be removed: " +
                        swaps->LastError()};
      } else if (!swaps->Apply(targetItem, sourceItem, noPaint)) {
        const std::string swapError = swaps->LastError();
        std::string rollbackError;
        try {
          Json rollback;
          std::ifstream input(configPath, std::ios::binary);
          input >> rollback;
          rollback["action"] = "restore";
          const auto rollbackPath = configPath.wstring() + L".rollback.json";
          {
            std::ofstream output(rollbackPath,
                                 std::ios::binary | std::ios::trunc);
            output << rollback.dump(2);
          }
          const auto reverted = RunBackend(injector, rollbackPath);
          std::error_code ec;
          std::filesystem::remove(rollbackPath, ec);
          if (!reverted.first)
            rollbackError = " Texture rollback also failed: " + reverted.second;
        } catch (const std::exception& error) {
          rollbackError =
              std::string(" Texture rollback also failed: ") + error.what();
        }
        result = {
            false,
            "The selected item could not use its original decal material: " +
                swapError + "." + rollbackError};
      } else {
        try {
          auto stage = redirectRecord;
          stage += L".stage";
          std::ofstream output(stage, std::ios::binary | std::ios::trunc);
          output << Json{{"targetName", targetItem.name},
                         {"donorName", sourceItem.name},
                         {"targetProductId", targetItem.productId},
                         {"sourceProductId", sourceItem.productId}}
                        .dump(2);
          output.close();
          if (!output ||
              !MoveFileExW(stage.c_str(), redirectRecord.c_str(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error(
                "The custom decal recovery record could not be saved.");
        } catch (const std::exception& error) {
          swaps->Revert(mapping);
          Json rollback;
          std::ifstream input(configPath, std::ios::binary);
          input >> rollback;
          rollback["action"] = "restore";
          auto recovery = configPath;
          recovery += L".recovery.json";
          {
            std::ofstream output(recovery, std::ios::binary | std::ios::trunc);
            output << rollback.dump(2);
          }
          const auto restored = RunBackend(injector, recovery);
          std::error_code ignored;
          std::filesystem::remove(recovery, ignored);
          result = {
              false,
              std::string(error.what()) +
                  (restored.first
                       ? " Original textures were restored."
                       : " Use Restore to recover the original textures.")};
        }
        if (result.first)
          result.second +=
              " The chosen decal now uses the pack's compatible material.";
      }
    }
    if (result.first) {
      std::error_code markerError;
      if (restore)
        std::filesystem::remove(marker, markerError);
      else {
        std::ofstream out(marker, std::ios::binary | std::ios::trunc);
        out << name;
      }
    }
    return result;
  });
} catch (const std::exception& error) {
  working_ = false;
  PushToast(ToastTone::Error, "Texture action failed", error.what());
}

void CustomTexturesPage::Remove(const Pack& pack, bool categoryApplied,
                                const PageContext& context) {
  if (working_) return;
  if (categoryApplied) {
    Start(pack, true, context);
    if (working_) {
      removing_ = true;
      pendingRemoval_ = std::filesystem::path(pack.manifest).parent_path();
    }
    return;
  }
  working_ = removing_ = true;
  workingName_ = pack.name;
  pendingRemoval_ = std::filesystem::path(pack.manifest).parent_path();
  task_ = std::async(std::launch::async,
                     [path = pendingRemoval_] { return DeletePack(path); });
}

bool CustomTexturesPage::Rename(const Pack& pack,
                                const std::string& requestedName) {
  const std::string name = Sanitize(requestedName);
  if (name.empty()) return false;
  try {
    Json manifest;
    std::ifstream input(pack.manifest, std::ios::binary);
    input >> manifest;
    manifest["name"] = name;
    std::ofstream output(pack.manifest, std::ios::binary | std::ios::trunc);
    output << manifest.dump(2);
    if (!output) return false;
    if (ActivePackName(pack.category) == pack.name) {
      std::ofstream marker(BackupFolder(pack.category) / L"active-pack.txt",
                           std::ios::binary | std::ios::trunc);
      marker << name;
    }
    return true;
  } catch (...) {
    return false;
  }
}

void CustomTexturesPage::Draw(const ImRect& content, PageContext& context) {
  const uint64_t libRev = backend::CustomTexturesLibraryRevision();
  if (!loaded_ || libraryRevision_ != libRev) Refresh();
  if (working_ && task_.valid() &&
      task_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    std::pair<bool, std::string> result;
    try {
      result = task_.get();
    } catch (const std::exception& error) {
      result = {false, error.what()};
    } catch (...) {
      result = {false,
                "The texture operation failed unexpectedly. Your restore "
                "backups were retained."};
    }
    if (result.first && !pendingDecalEquipTarget_.empty()) {
      result.second +=
          " In Rocket League Garage, equip " + pendingDecalEquipTarget_ + ".";
    }
    pendingDecalProductId_ = 0;
    if (removing_ && result.first && !pendingRemoval_.empty())
      result = DeletePack(pendingRemoval_);
    const std::string completedTitle = importing_  ? "Textures imported"
                                       : removing_ ? "Texture removed"
                                       : restoring_
                                           ? "Original texture restored"
                                           : "Texture applied";
    const std::string completedDetail =
        importing_   ? "Your textures are ready to apply."
        : removing_  ? "The texture was removed from your library."
        : restoring_ ? result.second.c_str()
        : pendingDecalEquipTarget_.empty()
            ? "Ready for your next game. Restores when RocketSwap closes."
            : "In the Garage, equip " + pendingDecalEquipTarget_ + ".";
    pendingDecalEquipTarget_.clear();
    working_ = importing_ = removing_ = false;
    pendingRemoval_.clear();
    workingName_.clear();
    if (result.first) Refresh();
    PushToast(result.first ? ToastTone::Success : ToastTone::Error,
              result.first ? completedTitle.c_str() : "Texture action failed",
              result.first ? completedDetail.c_str() : result.second.c_str());
    if (result.first)
      LogInfo(kCategoryNames[category_], result.second);
    else
      LogError(kCategoryNames[category_], result.second);
  }

  const auto& m = theme::M();
  ImGui::SetCursorScreenPos(content.Min);
  if (!BeginScrollArea("##customTextures", content.GetSize())) {
    EndScrollArea();
    return;
  }
  ImRect area = PageColumn(content.GetWidth());
  const float width = area.GetWidth();
  PageHeader(
      TakeTop(area, PageHeaderHeight(CategoryDescription(category_), width)),
      "Custom Textures", CategoryDescription(category_));
  const std::vector<std::string> categories = {"Decals", "Balls", "Boost HUD"};
  const int previous = category_;
  SegmentedOptions tabs;
  if (SegmentedControl("##textureCategories",
                       TakeTop(area, SegmentedHeight(tabs)), categories,
                       category_, tabs) &&
      category_ != previous) {
    loaded_ = false;
    Refresh();
  }
  SkipTop(area, m.lg);
  ButtonOptions upload;
  upload.variant = ButtonVariant::Primary;
  upload.disabled = working_;
  const char* uploadLabel = importing_
                                ? "Importing..."
                                : (category_ == Decals  ? "Import decal pack"
                                   : category_ == Balls ? "Import ball texture"
                                                        : "Import boost HUD");
  ImRect actionRow = TakeTop(area, ButtonHeight(upload.size));
  if (category_ == Decals && context.state != nullptr) {
    ButtonOptions studio;
    studio.variant = ButtonVariant::Secondary;
    studio.leadingIcon = icons::Icon::Cube;
    const char* studioLabel = app::Tr("Open Decal Studio");
    const float studioW = ButtonWidth(studioLabel, studio);
    if (studioW + m.sm + ButtonWidth(uploadLabel, upload) <= actionRow.GetWidth()) {
      ImRect studioBox = TakeRight(actionRow, studioW);
      actionRow.Max.x -= m.sm;
      if (Button("##openDecalStudio", studioBox, studioLabel, studio))
        context.state->Navigate(app::PageId::DecalStudio);
    }
  }
  if (Button("##uploadTexturePack", actionRow, uploadLabel, upload))
    Upload(context);
  SkipTop(area, m.xl);

  const std::string activeName = ActivePackName(category_);
  const bool hasRecord =
      std::filesystem::is_regular_file(RecordPath(category_)) ||
      std::filesystem::is_regular_file(BackupFolder(category_) /
                                       L"active-pack.txt");
  const bool activePackVisible =
      std::any_of(packs_.begin(), packs_.end(),
                  [&](const Pack& pack) { return pack.name == activeName; });
  if (hasRecord && !activePackVisible) {
    ButtonOptions revert;
    revert.variant = ButtonVariant::Danger;
    revert.disabled = working_;
    if (Button("##revertUntrackedTexture",
               TakeTop(area, ButtonHeight(revert.size)),
               "Revert currently applied texture", revert)) {
      Start(Pack{activeName.empty() ? "Current texture" : activeName,
                 category_,
                 {},
                 {}},
            true, context);
    }
    SkipTop(area, m.md);
  }
  for (const Pack& pack : packs_) {
    const bool renaming = renamingManifest_ == pack.manifest;
    const float scale = theme::Active().scale();
    const bool active = hasRecord && activeName == pack.name;
    const bool busy = working_ && workingName_ == pack.name;
    const bool stacked = width < 760.0f * scale;
    ImRect row = TakeTop(area, std::round((renaming  ? 112.0f
                                           : stacked ? 124.0f
                                                     : 86.0f) *
                                          scale));
    Surface(row);
    ImRect controls = Inset(row, m.xl, m.md);
    ImRect toolbar = controls;
    toolbar.Min.y =
        stacked || renaming
            ? toolbar.Max.y - ButtonHeight(ButtonSize::Small)
            : toolbar.GetCenter().y - ButtonHeight(ButtonSize::Small) * 0.5f;
    toolbar.Max.y = toolbar.Min.y + ButtonHeight(ButtonSize::Small);
    ButtonOptions remove;
    remove.variant = ButtonVariant::Danger;
    remove.disabled = working_;
    remove.size = ButtonSize::Small;
    ImRect removeBox = TakeRight(toolbar, ButtonWidth("Remove", remove));
    toolbar.Max.x -= m.sm;
    ButtonOptions action;
    action.variant = active ? ButtonVariant::Subtle : ButtonVariant::Primary;
    action.size = ButtonSize::Small;
    action.disabled = working_;
    const char* actionLabel = busy     ? (removing_    ? "Removing..."
                                          : restoring_ ? "Restoring..."
                                                       : "Applying...")
                              : active ? "Restore"
                                       : "Apply";
    ImRect actionBox = TakeRight(toolbar, 132.0f * scale);
    toolbar.Max.x -= m.sm;
    ButtonOptions rename;
    rename.variant = ButtonVariant::Subtle;
    rename.disabled = working_;
    rename.size = ButtonSize::Small;
    ImRect renameBox =
        TakeRight(toolbar, ButtonWidth(renaming ? "Cancel" : "Rename", rename));
    toolbar.Max.x -= m.sm;
    ButtonOptions preview;
    preview.variant = ButtonVariant::Subtle;
    preview.disabled = working_;
    preview.size = ButtonSize::Small;
    ImRect previewBox = TakeRight(toolbar, ButtonWidth("Preview", preview));
    if (stacked || renaming)
      controls.Max.y = toolbar.Min.y - m.md;
    else
      controls.Max.x = previewBox.Min.x - m.lg;
    if (busy) {
      // Indeterminate motion: no fabricated completion percentage.
      const float travel = row.GetWidth() - 2.0f * m.xl;
      const float segment = travel * 0.22f;
      const float phase =
          theme::Active().motion().reduced
              ? 0.5f
              : float((std::sin(ImGui::GetTime() * 2.2) + 1.0) * 0.5);
      const float x = row.Min.x + m.xl + (travel - segment) * phase;
      draw::Rect(ImGui::GetWindowDrawList(),
                 ImRect(x, row.Max.y - 4.0f * scale, x + segment,
                        row.Max.y - 2.0f * scale),
                 theme::C().accent, scale);
    }
    if (Button(("##previewTexture" + pack.manifest).c_str(), previewBox,
               "Preview", preview)) {
      previewManifest_ =
          previewManifest_ == pack.manifest ? std::string{} : pack.manifest;
      previewFields_.clear();
      previewIssue_.clear();
      if (!previewManifest_.empty()) try {
          Json manifest;
          std::ifstream in(pack.manifest);
          in >> manifest;
          ResolveManifestPaths(
              manifest, std::filesystem::path(pack.manifest).parent_path());
          previewIssue_ = ValidateTextures(manifest, pack.category, context);
          if (previewIssue_.empty()) previewFields_ = TextureFields(manifest);
        } catch (...) {
          previewIssue_ =
              "Cannot preview this manifest. Reimport the pack. [RS-T01]";
        }
    }
    if (renaming) {
      ImRect nameField = TakeTop(controls, SearchFieldHeight());
      ImRect saveBox = TakeRight(nameField, 110.0f * scale);
      nameField.Max.x -= m.sm;
      TextFieldOptions nameOptions;
      nameOptions.placeholder = "Texture pack name";
      nameOptions.maxLength = 80;
      TextField(("##textureName" + pack.manifest).c_str(), nameField,
                renameValue_, nameOptions);
      ButtonOptions save;
      save.variant = ButtonVariant::Primary;
      save.size = ButtonSize::Small;
      if (Button(("##saveTextureName" + pack.manifest).c_str(), saveBox,
                 "Save name", save)) {
        if (Rename(pack, renameValue_)) {
          renamingManifest_.clear();
          renameValue_.clear();
          Refresh();
          PushToast(ToastTone::Success, "Texture renamed",
                    "The imported pack name was updated.");
          break;  // Refresh invalidates the pack reference used by this row.
        } else
          PushToast(ToastTone::Error, "Rename failed",
                    "Choose a valid name and try again.");
      }
    } else {
      ImRect titleLine = controls;
      titleLine.Max.y = titleLine.Min.y + controls.GetHeight() * 0.52f;
      const auto displayName = DisplayPackName(pack.name);
      draw::TextIn(ImGui::GetWindowDrawList(), type::Role::SectionTitle,
                   titleLine, theme::C().textPrimary, displayName.c_str(),
                   draw::Align::Left);
      {
        ImRect targetLine = controls;
        targetLine.Min.y = titleLine.Max.y - m.xs;
        const std::string hint = busy ? "Updating game textures. Please wait."
                                 : active ? "Applied for this session"
                                 : pack.category == Decals ? "Uses No Decal"
                                 : "Ready to apply";
        draw::TextIn(ImGui::GetWindowDrawList(), type::Role::Secondary,
                     targetLine,
                     active ? theme::C().accent : theme::C().textSecondary,
                     hint.c_str(), draw::Align::Left);
      }
    }
    if (Button(("##renameTexture" + pack.manifest).c_str(), renameBox,
               renaming ? "Cancel" : "Rename", rename)) {
      if (renaming) {
        renamingManifest_.clear();
        renameValue_.clear();
      } else {
        renamingManifest_ = pack.manifest;
        renameValue_ = DisplayPackName(pack.name);
      }
    }
    if (Button(("##removeTexture" + pack.manifest).c_str(), removeBox, "Remove",
               remove))
      Remove(pack, active, context);
    TooltipForRect(("##removeHint" + pack.manifest).c_str(), removeBox,
                   "Remove texture");
    if (Button(("##applyTexture" + pack.manifest).c_str(), actionBox,
               actionLabel, action))
      Start(pack, active, context);
    if (previewManifest_ == pack.manifest) {
      try {
        const auto& issue = previewIssue_;
        auto line = TakeTop(area, 32.0f * theme::Active().scale());
        draw::TextIn(ImGui::GetWindowDrawList(), type::Role::Caption, line,
                     theme::C().textPrimary,
                     issue.empty() ? "Texture preview" : issue.c_str(),
                     draw::Align::Left);
        for (const auto& [name, path] : previewFields_) {
          const auto image = context.textures->Get(path);
          if (!image.valid()) continue;
          auto box = TakeTop(area, 180.0f * theme::Active().scale());
          Surface(box);
          auto label = TakeTop(box, 28.0f * theme::Active().scale());
          const auto caption = name + " - " +
                               std::to_string(int(image.size.x)) + " x " +
                               std::to_string(int(image.size.y));
          draw::TextIn(ImGui::GetWindowDrawList(), type::Role::Caption, label,
                       theme::C().textPrimary, caption.c_str(),
                       draw::Align::Left);
          draw::ImageContain(ImGui::GetWindowDrawList(), image.id, image.size,
                             box);
          SkipTop(area, m.sm);
        }
      } catch (...) {
        auto line = TakeTop(area, 32.0f * theme::Active().scale());
        draw::TextIn(
            ImGui::GetWindowDrawList(), type::Role::Caption, line,
            theme::C().textPrimary,
            "Cannot preview this manifest. Reimport the pack. [RS-T01]",
            draw::Align::Left);
      }
    }
    SkipTop(area, m.md);
  }
  if (packs_.empty()) {
    ImRect empty = TakeTop(area, std::round(190.0f * theme::Active().scale()));
    EmptyStateOptions options;
    options.icon = icons::Icon::None;
    options.title = category_ == Decals  ? "No custom decals"
                    : category_ == Balls ? "No custom balls"
                                         : "No custom boost HUDs";
    options.description =
        category_ == Balls
            ? "Upload a PNG, ZIP, or 7Z containing a ball texture."
            : "Upload a compatible Rocket League ZIP or 7Z texture pack.";
    EmptyState("##noTexturePacks", empty, options);
  }
  ReserveTo(area.Min.y + PageBottomPadding());
  EndScrollArea();
}

#endif
}  // namespace rs::ui
