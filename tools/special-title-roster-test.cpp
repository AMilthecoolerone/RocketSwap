// The signed special title list, and how a server reply changes the player's
// choice. Protocol 2: a title this version doesn't know hides only that player,
// and a malformed list is refused. Protocol 4: titles come with their text, and
// a bad entry hides only that player.
#include "app/SpecialTitleRoster.h"
#include <iostream>
#include <optional>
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

        const auto shown = [](const std::string& id, const std::string& key, const std::string& title) {
            return Json{{"primaryId", id}, {"expiresInSeconds", 60}, {"titleKey", key}, {"title", title}, {"color", "#123456"}, {"glowColor", "#ABCDEF"}};
        };
        const auto texts = [](const std::vector<Json>& entries) { return Json{{"protocol", 4}, {"roster", entries}}; };
        const std::string text = "NEW TITLE (#1), IT'S-OK!";
        const auto sent = rs::app::ReadSpecialTitleRoster(texts({shown(steam, "never_seen_before", text)}), 1000);
        const Json kept{{"primaryId", steam}, {"expiresAtMs", 61000}, {"titleKey", "never_seen_before"}, {"title", text}, {"color", "#123456"}, {"glowColor", "#ABCDEF"}};
        check(sent && sent->size() == 1 && sent->front() == kept, "A title this version has never seen must show the text it came with.");

        auto lasts = shown(steam, "qa", "RS QA TESTER");
        lasts["expiresInSeconds"] = 600;
        const auto listed = rs::app::ReadSpecialTitleRoster(texts({lasts}), 1000);
        check(listed && listed->front().at("expiresAtMs") == 601000, "A title must last the whole time the server lists it.");
        check(rs::app::ListedTitleKey(*listed, steam + "|0") == "qa", "The player's own title must be found in the list.");
        check(rs::app::ListedTitleKey(*listed, other).empty() && rs::app::ListedTitleKey(*listed, "").empty() &&
              rs::app::ListedTitleKey(Json::array(), steam).empty(), "A player who is not listed has no title.");

        // The published file was signed a while before it was downloaded.
        const auto lasting100 = [](Json entry) { entry["expiresInSeconds"] = 100; return entry; };
        const auto minuteOld = rs::app::ReadSpecialTitleRoster(
            texts({lasting100(shown(steam, "qa", "RS QA TESTER")), shown(other, "supporter", "RS SUPPORTER"), lasts}), 1000000, 60000);
        check(minuteOld && minuteOld->size() == 2 && (*minuteOld)[0].at("primaryId") == steam && (*minuteOld)[0].at("expiresAtMs") == 1040000,
            "100 seconds in a 60-second-old file are 40 seconds.");
        check((*minuteOld)[1].at("expiresAtMs") == 1540000, "A title that ran out since the file was written is left out, and only that one.");
        const auto oldList = rs::app::ReadSpecialTitleRoster(list({player(steam, "qa"), player(other, "supporter")}), 1000000, 59000);
        check(oldList && oldList->size() == 2 && oldList->front().at("expiresAtMs") == 1001000, "The older format counts the age too.");
        check(rs::app::ReadSpecialTitleRoster(list({player(steam, "qa")}), 1000000, 60000)->empty(), "A list whose titles all ran out is empty, not refused.");

        using rs::app::TitleFileAgeMs;
        constexpr long long signedAt = 1798450475429;
        check(TitleFileAgeMs(signedAt + 90000, signedAt) == 90000, "The file's age is the server's time now minus the time it was signed.");
        check(TitleFileAgeMs(signedAt - 429, signedAt) == 0, "A reply's date has no milliseconds.");
        check(TitleFileAgeMs(signedAt + rs::app::kMaxTitleFileAgeMs, signedAt) == rs::app::kMaxTitleFileAgeMs &&
              !TitleFileAgeMs(signedAt + rs::app::kMaxTitleFileAgeMs + 1, signedAt), "A file older than 5 minutes must not be used.");
        check(!TitleFileAgeMs(0, signedAt) && !TitleFileAgeMs(signedAt, 0) && !TitleFileAgeMs(signedAt - 60001, signedAt),
            "A file whose age is unknown must not be used.");
        std::cout << "PASS: a title in the published file never lasts longer than the server said\n";

        std::vector<Json> entries{shown(steam, "qa", "RS QA TESTER")};
        const std::vector<std::pair<std::string, Json>> bad{
            {"title", ""}, {"title", "   "}, {"title", std::string(33, 'X')}, {"title", "TAB\tHERE"}, {"title", "LINE\nBREAK"},
            {"title", "CAF\xC3\x89"}, {"title", 5}, {"titleKey", "Bad Key"}, {"titleKey", nullptr}, {"primaryId", "name"},
            {"expiresInSeconds", 0}, {"expiresInSeconds", rs::app::kMaxTitleSeconds + 1}, {"color", "red"}, {"glowColor", nullptr}};
        for (const auto& [field, value] : bad) {
            auto broken = shown(epic, "supporter", "RS SUPPORTER");
            broken[field] = value;
            entries.push_back(broken);
        }
        entries.push_back(Json::object());
        entries.push_back(nullptr);
        entries.push_back(shown(other, "supporter", std::string(32, 'X')));
        const auto cleaned = rs::app::ReadSpecialTitleRoster(texts(entries), 1000);
        check(cleaned && cleaned->size() == 2 && (*cleaned)[0].at("primaryId") == steam && (*cleaned)[1].at("primaryId") == other,
            "A bad entry must leave out only that player.");
        std::vector<Json> everyone;
        for (int i = 0; i < 5050; ++i) {
            auto id = std::to_string(i);
            id.insert(0, 32 - id.size(), '0');
            everyone.push_back(shown("Epic|" + id, "test_one", "TITLE " + std::to_string(i)));
        }
        const auto capped = rs::app::ReadSpecialTitleRoster(texts(everyone), 1000);
        check(capped && capped->size() == rs::app::kMaxTitleTextPlayers, "Players past the limit are left out, not everyone.");
        for (size_t i = 0; i < capped->size(); ++i)
            check((*capped)[i].at("primaryId") == everyone[i].at("primaryId") && (*capped)[i].at("title") == everyone[i].at("title"),
                "Every player up to the limit is kept, in order.");
        std::cout << "PASS: title text comes from the list; bad entries and extra players are skipped one by one\n";

        using rs::app::SpecialTitleChoice;
        using Titles = std::vector<rs::app::SpecialTitleOption>;
        using Pick = std::optional<std::string>;
        const auto role = [](const std::string& key) { return Json{{"key", key}, {"title", "ROLE"}, {"color", "#123456"}, {"glowColor", "#ABCDEF"}}; };
        const auto earned = [](const std::string& key) {
            return Json{{"key", key}, {"title", "EARNED"}, {"color", "#123456"}, {"glowColor", "#ABCDEF"}, {"source", "earned"}};
        };
        const auto reply = [](const std::vector<Json>& titles, Json extra = Json::object()) { extra["availableTitles"] = titles; return extra; };

        SpecialTitleChoice choice; Titles titles;
        rs::app::ApplyTitleReply(choice, titles, reply({role("qa"), role("supporter"), earned("one")}, {{"wornKey", nullptr}}), {});
        check(choice.selected == "qa" && choice.saved && titles.size() == 3, "The first sync shows the highest role title.");
        choice = {}; titles.clear();
        rs::app::ApplyTitleReply(choice, titles, reply({earned("one")}, {{"wornKey", nullptr}}), {});
        check(choice.selected.empty() && !choice.saved, "An earned title is never shown before the player picks it.");
        rs::app::ApplyTitleReply(choice, titles, reply({earned("one"), earned("two")}, {{"wornKey", "two"}}), {});
        check(choice.selected == "two" && choice.worn == "two", "A title worn on the website is shown.");

        choice.selected = "one"; choice.picked = "one";
        rs::app::ApplyTitleReply(choice, titles, reply({earned("one"), earned("two")}, {{"wornKey", "two"}}), {});
        check(choice.selected == "one" && choice.picked, "A reply sent before the player's pick must not undo it.");
        rs::app::ApplyTitleReply(choice, titles, reply({earned("one"), earned("two")}, {{"wornKey", "one"}}), Pick{"one"});
        check(choice.selected == "one" && !choice.picked && choice.worn == "one", "The server confirms the pick.");
        rs::app::ApplyTitleReply(choice, titles, reply({earned("one"), earned("two")}, {{"wornKey", "one"}}), {});
        check(choice.selected == "one", "Nothing changes while the website agrees.");
        choice.selected = "two"; choice.picked = "two";
        rs::app::ApplyTitleReply(choice, titles, reply({earned("one"), earned("two")}, {{"wornKey", "one"}}), Pick{"one"});
        check(choice.selected == "two" && choice.picked == Pick{"two"}, "A second quick pick beats the reply to the first.");

        choice = {"qa", true, "", {}};
        rs::app::ApplyTitleReply(choice, titles, reply({role("qa"), earned("one")}, {{"wornKey", nullptr}}), {});
        check(choice.selected == "qa", "Taking a title off the website leaves a role title on.");
        rs::app::ApplyTitleReply(choice, titles, reply({role("qa")}, {{"earnedUnavailable", true}}), {});
        check(titles.size() == 2 && choice.selected == "qa", "Earned titles stay listed while the website is down.");
        choice = {"one", true, "one", Pick{"one"}};
        rs::app::ApplyTitleReply(choice, titles, reply({role("qa")}, {{"earnedUnavailable", true}}), Pick{"one"});
        check(choice.selected == "one" && choice.picked, "A website outage keeps the choice, and the pick is sent again.");
        rs::app::ApplyTitleReply(choice, titles, reply({earned("one")}, {{"rolesUnavailable", true}, {"wornKey", "one"}}), Pick{"one"});
        check(titles.size() == 2 && titles[0].key == "qa" && !choice.picked, "Role titles stay listed, and first, while Discord is down.");
        rs::app::ApplyTitleReply(choice, titles, reply({role("qa")}, {{"wornKey", nullptr}}), {});
        check(choice.selected.empty() && choice.saved && titles.size() == 1, "A title the player lost is turned off.");

        choice = {}; titles.clear();
        auto unnamed = role("qa"); unnamed.erase("title");
        auto unknown = role("never_seen_before"); unknown["title"] = "TAB\tHERE";
        rs::app::ApplyTitleReply(choice, titles, reply({unnamed, unknown, nullptr, role("BAD KEY")}), {});
        check(titles.size() == 1 && titles[0].title == "RS QA TESTER" && choice.selected == "qa", "An older server's reply still works.");
        std::cout << "PASS: the newest title choice wins, outages change nothing, and lost titles turn off\n";
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
