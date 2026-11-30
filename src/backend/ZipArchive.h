#pragma once

#include <filesystem>
#include <string>

namespace rs::backend {

// Extracts a ZIP archive without starting PowerShell, tar.exe, Explorer, or
// another process. Paths are validated before anything is written.
bool ExtractZipSafely(const std::filesystem::path& archive,
                      const std::filesystem::path& destination,
                      std::string& error);

// Extracts a user-supplied archive into `destination`, dispatching on extension:
// .zip is handled in-process by ExtractZipSafely; .7z is extracted via the
// installed 7-Zip (7z.exe) in a hidden child process. Returns false with a
// human-readable `error` on failure (including "7-Zip not installed").
bool ExtractArchive(const std::filesystem::path& archive,
                    const std::filesystem::path& destination,
                    std::string& error);

// Creates a ZIP from an already validated/extracted directory. Used to
// normalize user-uploaded .7z decal packs so the reference decal parser sees
// exactly the same archive structure as it does for a normal ZIP upload.
bool CreateZipFromDirectory(const std::filesystem::path& source,
                            const std::filesystem::path& archive,
                            std::string& error);

}  // namespace rs::backend
