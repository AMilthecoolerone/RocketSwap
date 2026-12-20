#pragma once
#include <initializer_list>
#include <optional>
#include <string_view>

namespace rs::backend {
struct MenuTickerRevision {
    std::string_view original, patched;
    const wchar_t* asset;
};

inline std::optional<MenuTickerRevision> FindMenuTickerRevision(std::string_view hash) {
    constexpr MenuTickerRevision legacy{
        "7586ff859040eb3e9008351a825bc72381fd07f8a79cc68370c59b68c7684118",
        "298886c1ad79cfcf3d8abf4c78a80dae419dffd15c1aa76c7a0b82f7b8990bb9", L"GFxShell_SF.upk"};
    constexpr MenuTickerRevision current{
        "10f4abf4fdecddbee84a8076727932bbcf0b9b626baba04947c62fa67c14c95c",
        "9cdb6ae3e740e0a7e7b9073c9deb7b029cb19e4c0b7f8b8c7d8e9feb50b0cfb5", L"GFxShell_SF.current.upk"};
    constexpr MenuTickerRevision updated{
        "5a636b32161918571b4a46111b995ad3d50fcd6a41c4c8ace89d97f307c1bdf1",
        "daa5cd5d3fbb823be0104ab8517347c90c310b0e94f46a3c849e3e351be99356", L"GFxShell_SF.updated.upk"};
    constexpr MenuTickerRevision update60{
        "936ffb471c126bcb678836d7a76136d0b6041a8eecd6376371b70d008f839382",
        "34585783ac498de6ac6553d5fe2084959587d5b1d197e67fc5de0781a8647efa", L"GFxShell_SF.update60.upk"};
    constexpr MenuTickerRevision update61{
        "5918e62740d77e9c00907aa8c33c4e545c73c4926a9aec5db50621f93539f40c",
        "f9e5bfb2b9f2f10f26ec60782fb8e55fbe3ebec466a70854b2dabe55efe19a85", L"GFxShell_SF.update61.upk"};
    constexpr MenuTickerRevision update62{
        "9fbc7dc31074649fe647c2d840b2bdb3b9c0cb1cbde9a8eba871b16f01aea93f",
        "181104e606c48f3b7188845459203da364dd98019e0e3a1edcd628206e2e5dc7", L"GFxShell_SF.update62.upk"};
    for (const auto& revision : {legacy, current, updated, update60, update61, update62})
        if (hash == revision.original || hash == revision.patched) return revision;
    for (const auto previous : {
        "7de7c515033d57f65cfe2775d69080079c8e281dbce412957e97c6472c59f4e4",
        "5fc834bfeb24a94b59bcb72dac8af1b30d1cf790d60f7616ecbbb7f3a4d7fdd8",
        "ef1cd5246b2500f5e4b3427a3ee4e7210425d4579cd7bd215f1a40aace4db76d"})
        if (hash == previous) return current;
    return std::nullopt;
}

enum class MenuTickerFailure { Unknown, MissingGame, MissingAsset, Integrity, Unsupported, Backup, Watcher, Write, Verify };
inline const char* MenuTickerFailureMessage(MenuTickerFailure failure) {
    switch (failure) {
    case MenuTickerFailure::MissingGame: return "The game menu could not be found. Check the game location and verify game files. [RS-H05]";
    case MenuTickerFailure::MissingAsset: return "The menu appearance files are missing. Repair RocketSwap and retry. [RS-H05]";
    case MenuTickerFailure::Integrity: return "The menu appearance files failed verification. Repair RocketSwap and retry. [RS-H05]";
    case MenuTickerFailure::Unsupported: return "This game menu revision is not supported yet. Update RocketSwap for menu appearance support. [RS-H05]";
    case MenuTickerFailure::Backup: return "The original menu backup could not be verified. Verify game files and retry. [RS-H05]";
    case MenuTickerFailure::Watcher: return "Menu cleanup could not start. Repair RocketSwap and retry. [RS-H05]";
    case MenuTickerFailure::Write: return "Windows could not update the menu appearance. Close the game and check access to its folder. [RS-H05]";
    case MenuTickerFailure::Verify: return "The menu appearance did not pass verification. Verify game files before retrying. [RS-H05]";
    default: return "Menu appearance could not be prepared. Retry after verifying game files. [RS-H05]";
    }
}
}
