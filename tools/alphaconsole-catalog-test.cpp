// Contract tests for the AlphaConsole catalog reader and download addresses.
#include "backend/AlphaConsoleCatalog.h"

#include <cassert>
#include <iostream>

using namespace rs::backend::alphaconsole;

int main() {
    const std::string good =
        "3bb30d1e-8dd8-4858-b13c-7a901282464b\tball\tSoulyBlossomBall\tSoul\t"
        "A beautiful pink flowered ball\t192079\t158\t0\tjpg\t1";

    // A full row.
    auto item = ParseLine(good);
    assert(item);
    assert(item->id == "3bb30d1e-8dd8-4858-b13c-7a901282464b");
    assert(item->kind == Kind::Ball);
    assert(item->name == "SoulyBlossomBall" && item->author == "Soul");
    assert(item->downloads == 192079 && item->likes == 158 && item->version == 0);
    assert(item->imageExt == "jpg" && item->approved);

    // CRLF and a BOM are tolerated; comments and blank lines are skipped.
    assert(ParseLine("\xEF\xBB\xBF" + good + "\r"));
    assert(!ParseLine("# id\ttype\tname"));
    assert(!ParseLine(""));

    // Rows that could build a bad address or path are rejected.
    auto with = [&](int column, const std::string& value) {
        std::vector<std::string> fields;
        std::size_t start = 0;
        for (;;) {
            const auto tab = good.find('\t', start);
            fields.push_back(good.substr(start, tab == std::string::npos ? tab : tab - start));
            if (tab == std::string::npos) break;
            start = tab + 1;
        }
        fields[column] = value;
        std::string line;
        for (std::size_t i = 0; i < fields.size(); ++i) line += (i ? "\t" : "") + fields[i];
        return ParseLine(line);
    };
    assert(!with(0, "../../evil"));
    assert(!with(0, "3BB30D1E-8DD8-4858-B13C-7A901282464B"));  // ids are lowercase
    assert(!with(0, "3bb30d1e-8dd8-4858-b13c-7a901282464"));
    assert(!with(1, "wheel"));
    assert(!with(2, ""));
    assert(!with(5, "-1"));
    assert(!with(7, "1.5"));
    assert(!with(8, "exe"));
    assert(!ParseLine("3bb30d1e-8dd8-4858-b13c-7a901282464b\tball\tToo few"));

    // Addresses always point at AlphaConsole's file host.
    item->version = 4;
    assert(ArchiveUrl(*item) ==
           L"https://s3.alphaconsole.io/uploads/3bb30d1e-8dd8-4858-b13c-7a901282464b.zip?v=4");
    assert(PreviewUrl(*item) ==
           L"https://s3.alphaconsole.io/images/3bb30d1e-8dd8-4858-b13c-7a901282464b/"
           L"3bb30d1e-8dd8-4858-b13c-7a901282464b.jpg?v=4");

    // Search covers name, author and description, ignoring case.
    assert(Matches(*item, "") && Matches(*item, "blossom") && Matches(*item, "SOUL") &&
           Matches(*item, "flowered") && !Matches(*item, "octane"));

    // Whole files.
    const auto items = ParseCatalog("# header\n" + good + "\nbroken\n" + good + "\n");
    assert(items.size() == 2);

    std::cout << "AlphaConsole catalog contracts passed\n";
    return 0;
}
