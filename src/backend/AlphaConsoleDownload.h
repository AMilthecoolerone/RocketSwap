#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace rs::backend::alphaconsole {

// Downloads `url` to `output` over HTTPS from AlphaConsole's file host only
// (kFileHost). Writes to a temporary file beside `output` and renames it when
// complete. `progress` receives (bytes received, total bytes or 0 if unknown).
bool DownloadFile(const std::wstring& url, const std::filesystem::path& output,
                  std::uint64_t maxBytes, std::string& error,
                  const std::function<void(std::uint64_t, std::uint64_t)>& progress = {});

}  // namespace rs::backend::alphaconsole
