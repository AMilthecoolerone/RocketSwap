#include "app/PrivateBuildArchive.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <iostream>
using namespace rs::app;
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
int main(int argc, char** argv) {
    try {
        require(argc == 2, "fixture directory required");
        const auto root = std::filesystem::absolute(argv[1]);
        require(PrivateBuildIdValid("2.5.0-qa.1"), "valid ID refused");
        require(!PrivateBuildIdValid("../outside"), "traversal ID accepted");
        require(!PrivateBuildHashValid("bad"), "bad hash accepted");
        require(PrivateBuildFileHash(root / "sha.txt") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "streamed SHA-256 mismatch");
        std::string error;
        for (auto name : {"good", "traversal", "drive", "duplicate", "symlink", "reserved", "dot", "ads", "slash"}) {
            const auto output = root / (std::string(name) + "-output");
            std::filesystem::create_directory(output);
            const bool ok = ExtractPrivateBuild(root / (std::string(name) + ".zip"), output, error);
            require(ok == (std::string(name) == "good"), name);
            if (!ok) require(std::filesystem::is_empty(output), "unsafe ZIP wrote data before validation");
        }
        require(!std::filesystem::exists(root / "escape.txt"), "ZIP escaped destination");
        std::cout << "Private archive safety and streaming hash contracts passed.\n";
        return 0;
    } catch (const std::exception& exception) { std::cerr << exception.what() << '\n'; return 1; }
}
