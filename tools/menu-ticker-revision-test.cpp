#include "backend/MenuTickerRevision.h"
#include "ui/PublicError.h"
#include <stdexcept>
#include <string>

int main() {
    using namespace rs::backend;
    const auto updated = FindMenuTickerRevision("5a636b32161918571b4a46111b995ad3d50fcd6a41c4c8ace89d97f307c1bdf1");
    if (!updated || std::wstring(updated->asset) != L"GFxShell_SF.updated.upk")
        throw std::runtime_error("The updated game menu selected the legacy ticker");
    const auto patched = FindMenuTickerRevision(updated->patched);
    if (!patched || patched->original != updated->original)
        throw std::runtime_error("The updated ticker lost its exact original revision");
    const auto update60 = FindMenuTickerRevision("936ffb471c126bcb678836d7a76136d0b6041a8eecd6376371b70d008f839382");
    if (!update60 || std::wstring(update60->asset) != L"GFxShell_SF.update60.upk" ||
        FindMenuTickerRevision(update60->patched)->original != update60->original)
        throw std::runtime_error("Update60.1 did not retain its own menu patch and original");
    for (const auto original : {
        "7586ff859040eb3e9008351a825bc72381fd07f8a79cc68370c59b68c7684118",
        "10f4abf4fdecddbee84a8076727932bbcf0b9b626baba04947c62fa67c14c95c"}) {
        const auto revision = FindMenuTickerRevision(original);
        if (!revision || revision->original != original ||
            FindMenuTickerRevision(revision->patched)->original != original)
            throw std::runtime_error("An earlier supported revision was lost");
    }
    if (FindMenuTickerRevision("another tool's changes") || FindMenuTickerRevision(""))
        throw std::runtime_error("An unknown menu revision was accepted");
    for (const auto failure : {MenuTickerFailure::MissingGame, MenuTickerFailure::MissingAsset,
        MenuTickerFailure::Integrity, MenuTickerFailure::Unsupported, MenuTickerFailure::Backup,
        MenuTickerFailure::Watcher, MenuTickerFailure::Write, MenuTickerFailure::Verify}) {
        const std::string message = MenuTickerFailureMessage(failure);
        if (rs::ui::PublicError(message) != message || message.find("[RS-H05]") == std::string::npos)
            throw std::runtime_error("The actionable menu failure was hidden by console sanitization");
    }
    const std::string unsupported = MenuTickerFailureMessage(MenuTickerFailure::Unsupported);
    if (unsupported.find("Update RocketSwap") == std::string::npos || unsupported.find("Verify game") != std::string::npos)
        throw std::runtime_error("Unsupported revisions still recommend verifying valid game files");
}
