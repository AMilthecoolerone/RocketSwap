// The signed special title list: a title this version doesn't know hides only
// that player's title, and a malformed list is still refused as a whole.
#include "app/SpecialTitleRoster.h"
#include <iostream>
#include <stdexcept>
#include <vector>

using Json = nlohmann::json;

int main() {
    const auto check = [](bool ok, const std::string& what) { if (!ok) throw std::runtime_error(what); };
    const auto player = [](const std::string& id, const std::string& key) {
        return Json{{"primaryId", id}, {"expiresInSeconds", 60}, {"titleKey", key}, {"color", "#123456"}, {"glowColor", "#ABCDEF"}};
    };
    const auto list = [](const std::vector<Json>& entries) { return Json{{"protocol", 2}, {"roster", entries}}; };
    // Refused either by returning nothing or by a JSON error, which the caller handles.
    const auto refused = [](const Json& document) {
        try { return !rs::app::ReadSpecialTitleRoster(document, 1000); }
        catch (const Json::exception&) { return true; }
    };
    const std::string steam = "Steam|76561198000000000", other = "Steam|76561198000000001", epic = "Epic|" + std::string(32, 'a');

    try {
        const auto known = rs::app::ReadSpecialTitleRoster(list({player(steam + "|0", "qa")}), 1000);
        const Json saved{{"primaryId", steam}, {"expiresAtMs", 61000}, {"titleKey", "qa"}, {"color", "#123456"}, {"glowColor", "#ABCDEF"}};
        check(known && known->size() == 1 && known->front() == saved, "A known title must be kept.");

        const auto mixed = rs::app::ReadSpecialTitleRoster(
            list({player(steam, "qa"), player(epic, "title_from_a_newer_version"), player(other, "supporter")}), 1000);
        check(mixed.has_value(), "A title from a newer version must not hide everyone's titles.");
        check(mixed->size() == 2 && (*mixed)[0].at("primaryId") == steam && (*mixed)[1].at("primaryId") == other,
            "Only the player with the unknown title may be left out.");
        const auto onlyUnknown = rs::app::ReadSpecialTitleRoster(list({player(epic, "title_from_a_newer_version")}), 1000);
        check(onlyUnknown && onlyUnknown->empty(), "A list of unknown titles must read as empty.");

        const std::vector<std::pair<std::string, Json>> damage{
            {"primaryId", "name"}, {"expiresInSeconds", 0}, {"color", "<script>"}, {"glowColor", "red"}};
        for (const auto& [field, value] : damage) {
            auto broken = player(epic, "supporter");
            broken[field] = value;
            check(refused(list({player(steam, "qa"), broken})), "A malformed entry must refuse the list: " + field);
        }
        auto lasting = player(steam, "qa");
        lasting["expiresInSeconds"] = 91;
        check(refused(list({lasting})), "A title must not outlive its 90-second limit.");
        auto untitled = player(steam, "qa");
        untitled.erase("titleKey");
        check(refused(list({untitled})), "An entry without a title must refuse the list.");
        check(refused(Json{{"protocol", 3}, {"roster", Json::array()}}), "Another list format must be refused.");
        const std::vector<Json> crowd(257, player(steam, "title_from_a_newer_version"));
        check(refused(list(crowd)), "A list over the limit must be refused.");
        std::cout << "PASS: unknown special titles are skipped one by one; malformed lists are refused\n";
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
