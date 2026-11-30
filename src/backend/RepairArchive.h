#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace rs::backend {

// A small JSON file at the root of assets/repair/helpers.zip, written by
// tools/build-release-repair.ps1: {"schema":1,"version":"2.6.3","buildId":""}.
// It names the release the archive was built for. It is not a helper: Repair
// never copies it and the install check ignores it.
inline constexpr char kRepairReleaseEntry[] = "repair-release.json";

// Checked by full Repair before it replaces any file. A failure message when
// the archive has no release file or was built for another version or build
// (a leftover archive would otherwise roll helpers back, even ones whose
// neighbours, such as the save helper, are unchanged between releases).
// None when the archive cannot be opened (Repair reports that itself) or when
// expectedVersion is empty (a build without a version cannot tell).
std::optional<std::string> RepairArchiveReleaseBlock(const std::filesystem::path& archive,
                                                     std::string_view expectedVersion,
                                                     std::string_view expectedBuildId);

}  // namespace rs::backend
