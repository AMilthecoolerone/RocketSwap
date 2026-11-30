#include "backend/CarColors.h"
#include "backend/HelperLaunchError.h"
#include <windows.h>
#include <thread>
#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <nlohmann/json.hpp>

namespace rs::backend {
std::atomic_bool carColorsBusy{false};
namespace {
std::filesystem::path StateFolder() {
  wchar_t local[MAX_PATH]{};
  if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return {};
  return std::filesystem::path(local) / L"RocketSwapRS";
}
std::wstring Quote(const std::filesystem::path& path) {
  return L"\"" + path.wstring() + L"\"";
}
std::pair<bool, std::string> Run(const std::string& gameRoot,
                                 const std::filesystem::path& assets,
                                 bool restore) {
  const auto root = StateFolder();
  if (root.empty())
    return {false, "The saved car-color folder is unavailable."};
  const auto recovery = root / L"CarColorsRecovery";
  if (restore && !std::filesystem::is_directory(recovery)) return {true, {}};
  if (!restore && !std::filesystem::is_regular_file(root / L"car-colors.txt"))
    return {true, {}};
  const auto tool =
      assets / L"tools/car-colors/runtime/rocketswap_car_colors_patcher.exe";
  if (!std::filesystem::is_regular_file(tool))
    return {
        false,
        "The car-color helper is missing. Repair RocketSwap before launching."};
  if (gameRoot.empty())
    return {false, "Rocket League's game folder is unavailable."};
  const auto live =
      std::filesystem::u8path(gameRoot) / L"TAGame/CookedPCConsole/TAGame.upk";
  std::wstring command =
      Quote(tool) + (restore ? L" --session-restore" : L" --session-apply") +
      L" --input " + Quote(live) + L" --state-dir " + Quote(recovery);
  if (!restore)
    command += L" --palette-file " + Quote(root / L"car-colors.txt") +
               L" --keys-dir " + Quote(assets / L"tools/custom-textures");
  if (carColorsBusy.exchange(true))
    return {false, "Car colors are already being prepared."};
  struct Guard {
    ~Guard() { carColorsBusy = false; }
  } guard;
  SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
  HANDLE reader = nullptr, writer = nullptr;
  if (!CreatePipe(&reader, &writer, &security, 0))
    return {false, "Could not capture car-color preparation results."};
  SetHandleInformation(reader, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW startup{sizeof(startup)};
  startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  startup.wShowWindow = SW_HIDE;
  startup.hStdOutput = writer;
  startup.hStdError = writer;
  PROCESS_INFORMATION process{};
  if (!CreateProcessW(tool.c_str(), command.data(), nullptr, nullptr, TRUE,
                      CREATE_NO_WINDOW, nullptr, tool.parent_path().c_str(),
                      &startup, &process)) {
    const DWORD startError = GetLastError();
    CloseHandle(reader);
    CloseHandle(writer);
    return {false, HelperLaunchError(startError)};
  }
  CloseHandle(writer);
  std::string output;
  std::thread capture([&] {
    char buffer[4096];
    DWORD count;
    while (ReadFile(reader, buffer, sizeof(buffer), &count, nullptr) && count)
      output.append(buffer, count);
  });
  const DWORD waited = WaitForSingleObject(process.hProcess, 10 * 60 * 1000);
  if (waited != WAIT_OBJECT_0) {
    TerminateProcess(process.hProcess, 124);
    WaitForSingleObject(process.hProcess, 5000);
  }
  capture.join();
  DWORD code = 1;
  GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(reader);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  if (waited != WAIT_OBJECT_0)
    return {false,
            "Car-color preparation timed out. The recovery backup has been "
            "retained."};
  try {
    const auto result = nlohmann::json::parse(output);
    if (code == 0 && result.value("success", false)) return {true, {}};
    return {false,
            result.value("error",
                         std::string("Car colors could not be prepared."))};
  } catch (...) {
    return {false,
            "The car-color helper returned an unreadable result. Restart "
            "RocketSwap and retry."};
  }
}
}  // namespace
std::pair<bool, std::string> PrepareCarColors(
    const std::string& gameRoot, const std::filesystem::path& assets) {
  try {
    const auto restored = Run(gameRoot, assets, true);
    if (!restored.first) return restored;
    return Run(gameRoot, assets, false);
  } catch (const std::exception& error) {
    return {false, error.what()};
  }
}
std::pair<bool, std::string> RestoreCarColors(
    const std::string& gameRoot, const std::filesystem::path& assets) {
  try {
    return Run(gameRoot, assets, true);
  } catch (const std::exception& error) {
    return {false, error.what()};
  }
}
CarPaletteSnapshot ReadCarColors(const std::string& gameRoot,
                                 const std::filesystem::path& assets) {
  CarPaletteSnapshot snapshot;
  try {
    if (gameRoot.empty())
      throw std::runtime_error(
          "Locate Rocket League on the Launch page, then refresh its colors.");
    const auto tool =
        assets / L"tools/car-colors/runtime/rocketswap_car_colors_patcher.exe";
    const auto input = std::filesystem::u8path(gameRoot) /
                       L"TAGame/CookedPCConsole/TAGame.upk";
    if (!std::filesystem::is_regular_file(tool))
      throw std::runtime_error(
          "The palette reader is missing. Repair RocketSwap and retry.");
    if (!std::filesystem::is_regular_file(input))
      throw std::runtime_error(
          "Rocket League's color package was not found. Check its location on "
          "the Launch page.");
    std::wstring command = Quote(tool) + L" --read-palette --input " +
                           Quote(input) + L" --keys-dir " +
                           Quote(assets / L"tools/custom-textures");
    SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
    HANDLE reader = nullptr, writer = nullptr;
    if (!CreatePipe(&reader, &writer, &security, 0))
      throw std::runtime_error("The game colors could not be read.");
    SetHandleInformation(reader, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    startup.hStdOutput = writer;
    startup.hStdError = writer;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(tool.c_str(), command.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW, nullptr, tool.parent_path().c_str(),
                        &startup, &process)) {
      CloseHandle(reader);
      CloseHandle(writer);
      throw std::runtime_error("The game palette reader could not start.");
    }
    CloseHandle(writer);
    std::string output;
    std::thread capture([&] {
      char bytes[4096];
      DWORD count;
      while (ReadFile(reader, bytes, sizeof(bytes), &count, nullptr) && count)
        if (output.size() < 1024 * 1024) output.append(bytes, count);
    });
    const auto wait = WaitForSingleObject(process.hProcess, 120000);
    if (wait != WAIT_OBJECT_0) {
      TerminateProcess(process.hProcess, 124);
      WaitForSingleObject(process.hProcess, 5000);
    }
    capture.join();
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(reader);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (wait != WAIT_OBJECT_0)
      throw std::runtime_error(
          "Reading game colors timed out. Refresh to try again.");
    const auto data = nlohmann::json::parse(output);
    if (code != 0 || !data.value("success", false))
      throw std::runtime_error(
          data.value("error", "The game colors could not be read."));
    const auto& palettes = data.at("palettes");
    if (!palettes.is_array() || palettes.size() != 3)
      throw std::runtime_error(
          "The game palette returned an unsupported layout.");
    for (size_t index = 0; index < 3; ++index) {
      const auto rows =
          palettes[index].get<std::vector<std::vector<std::string>>>();
      if (rows.size() < 7 || rows.size() > 39)
        throw std::runtime_error(
            "The game palette returned an unsupported row count.");
      for (const auto& row : rows) {
        if (row.size() != (index == 2 ? 15 : 10))
          throw std::runtime_error(
              "The game palette returned an incomplete row.");
        for (const auto& hex : row)
          if (hex.size() != 6 ||
              !std::all_of(hex.begin(), hex.end(), [](unsigned char ch) {
                return std::isxdigit(ch) != 0;
              }))
            throw std::runtime_error(
                "The game palette returned an invalid color.");
      }
      snapshot.palettes[index] = rows;
    }
    snapshot.success = true;
  } catch (const std::exception& error) {
    snapshot.error = error.what();
  }
  return snapshot;
}
}  // namespace rs::backend
