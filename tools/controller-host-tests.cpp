#include "backend/LegacyControllerClient.h"
#include <windows.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <algorithm>
using namespace std::chrono_literals;
using rs::backend::detail::LegacyControllerClient;
void require(bool ok, const char* text) { if (!ok) throw std::runtime_error(text); }
template<class Predicate> void until(Predicate predicate) {
    auto deadline = std::chrono::steady_clock::now() + 2s;
    while (!predicate()) {
        if (std::chrono::steady_clock::now() >= deadline) throw std::runtime_error("Controller fixture timed out");
        std::this_thread::sleep_for(5ms);
    }
}
unsigned launches(const std::filesystem::path& marker) {
    std::ifstream in(marker); unsigned count = 0, pid; while (in >> pid) ++count; return count;
}
int main(int argc, char** argv) {
    try {
        require(argc == 3, "Supply fake helper and a new fixture directory");
        auto helper = std::filesystem::absolute(argv[1]);
        auto root = std::filesystem::absolute(argv[2]);
        require(!std::filesystem::exists(root), "Fixture directory must be new");
        std::filesystem::create_directories(root);
        auto arguments = [&](const wchar_t* mode) { return std::wstring(mode) + L" \"" + (root / (std::wstring(mode) + L".txt")).wstring() + L"\""; };
        HANDLE goodProcess{};
        {
            LegacyControllerClient client(helper, arguments(L"good"));
            require(launches(root / L"good.txt") == 0, "Idle client launched a helper");
            until([&] { auto sample = client.Read(); return sample.connected &&
                std::find(sample.buttons.begin(), sample.buttons.end(), 0x408) != sample.buttons.end() &&
                std::find(sample.buttons.begin(), sample.buttons.end(), 2) != sample.buttons.end(); });
            unsigned pid = 0; { std::ifstream in(root / L"good.txt"); in >> pid; }
            goodProcess = OpenProcess(SYNCHRONIZE, FALSE, pid);
            require(goodProcess != nullptr, "Could not track owned fixture lifetime");
        }
        require(WaitForSingleObject(goodProcess, 1000) == WAIT_OBJECT_0, "Owned helper survived client destruction");
        CloseHandle(goodProcess);
        {
            LegacyControllerClient client(helper, arguments(L"disconnect"));
            until([&] { return client.Read().connected; });
            until([&] { auto sample = client.Read(); return !sample.connected && sample.buttons.empty(); });
        }
        for (auto mode : {L"crash", L"hang", L"malformed", L"short"}) {
            const auto start = std::chrono::steady_clock::now();
            {
                LegacyControllerClient client(helper, arguments(mode));
                const auto deadline = std::chrono::steady_clock::now() + 350ms;
                while (std::chrono::steady_clock::now() < deadline) {
                    const auto call = std::chrono::steady_clock::now();
                    auto sample = client.Read();
                    require(std::chrono::steady_clock::now() - call < 100ms, "Snapshot read blocked on driver or IPC");
                    require(!sample.connected && sample.buttons.empty(), "Invalid helper published pressed buttons");
                    std::this_thread::sleep_for(2ms);
                }
                require(launches(root / (std::wstring(mode) + L".txt")) == 1, "Failed helper was not exercised exactly once under restart backoff");
            }
            require(std::chrono::steady_clock::now() - start < 2s, "Driver/IPC failure blocked the parent or shutdown");
        }
        {
            LegacyControllerClient client(root / L"missing.exe");
            for (int i = 0; i < 40; ++i) require(!client.Read().connected, "Missing helper reported a controller");
        }
        std::cout << "PASS: lazy isolated helper, legacy buttons/POV, helper teardown, crash after held input releases state, crash/hang/malformed/truncated/missing helper cannot terminate or block the parent; restart backoff. No real driver calls.\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
