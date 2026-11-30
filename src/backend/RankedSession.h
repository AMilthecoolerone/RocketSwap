#pragma once
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace rs::backend {
inline std::string RankedMode(int playlist) {
    return playlist == 10 ? "1v1" : playlist == 11 ? "2v2" : playlist == 13 ? "3v3" : "";
}
// Session changes are measured against a separate first rating for each playlist.
// Teardown events and unconfirmed results must never call Complete.
class RankedSession {
public:
    struct Mode {
        int baseline = -1, rating = -1, wins = 0, losses = 0, streak = 0;
        int Delta() const { return rating - baseline; }
    };
    void Account(const std::string& id) {
        if (id.empty() || id == account_) return;
        account_ = id; modes_.clear(); completed_.clear();
    }
    Mode& Get(const std::string& mode) { return modes_[mode]; }
    void Observe(const std::string& mode, int rating) {
        if (mode.empty() || rating < 0) return;
        auto& s = Get(mode);
        if (s.baseline < 0) s.baseline = rating;
        s.rating = rating;
    }
    bool Complete(const std::string& key, const std::string& mode, int team, int winner) {
        if (key.empty() || mode.empty() || team < 0 || team > 1 || winner < 0 || winner > 1 ||
            !completed_.insert(key).second) return false;
        auto& s = Get(mode);
        if (winner == team) { ++s.wins; s.streak = s.streak > 0 ? s.streak + 1 : 1; }
        else { ++s.losses; s.streak = s.streak < 0 ? s.streak - 1 : -1; }
        return true;
    }
private:
    std::string account_;
    std::unordered_map<std::string, Mode> modes_;
    std::unordered_set<std::string> completed_;
};
}
