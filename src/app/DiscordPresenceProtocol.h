#pragma once
#include <string>
#include <nlohmann/json.hpp>

namespace rs::app {
enum class PresenceAction { Publish, Clear, Idle };
inline PresenceAction PresenceActionForGame(bool gameRunning,bool alreadyCleared) {
    return gameRunning ? PresenceAction::Publish : alreadyCleared ? PresenceAction::Idle : PresenceAction::Clear;
}
inline bool PresenceReplyIsError(const nlohmann::json& reply) {
    if(!reply.is_object()) return false;
    const auto event=reply.find("evt");
    // A successful SET_ACTIVITY response has evt:null, not an event string.
    return event!=reply.end() && event->is_string() && event->get<std::string>()=="ERROR";
}
// A usable Discord client answers the handshake with READY and its signed-in user.
inline bool PresenceReadyHasUser(const std::string& payload) {
    try {
        const auto ready=nlohmann::json::parse(payload);
        return ready.value("evt",std::string{})=="READY" &&
            !ready.at("data").at("user").value("id",std::string{}).empty();
    } catch(...) { return false; }
}
}
