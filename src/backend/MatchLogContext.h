#pragma once
#include <cmath>
#include <cstdlib>
#include <string>

namespace rs::backend {
enum class GameSession { Unknown, Menu, Freeplay, Online, Replay, Local };
struct PresenceSession { bool active=true, freeplay=false, replay=false; int playlist=0; };
// The exporter does not include a playlist on every game version. Consume the
// game's own join/browse context instead of inferring a queue from roster size.
struct MatchLogContext {
    int pendingPlaylist = 0, activePlaylist = 0;
    int queuedMmr = 0, queuedPlaylist = 0, queuedPlaylists = 0, partySize = 0, activeMmr = 0;
    bool freeplay = false;
    GameSession session = GameSession::Unknown;
    std::string username;
    std::string primaryId;
    void Line(const std::string& line) {
        // These log entries refer specifically to the local online player,
        // unlike arbitrary player IDs elsewhere in a match log.
        const std::string localId="Online_X.UniqueNetIDToString(OnlinePlayer.PlayerID)=(";
        const auto idStart=line.find(localId);
        if(idStart!=std::string::npos) {
            const auto start=idStart+localId.size(); const auto end=line.find(')',start);
            if(end!=std::string::npos) primaryId=line.substr(start,end-start);
        }
        const auto login = line.find("DevOnline: Logged in as '");
        if (login != std::string::npos) {
            const auto start = login + 25;
            const auto end = line.find('\'', start);
            if (end != std::string::npos) username = line.substr(start, end-start);
        }
        if (line.find("Matchmaking: OnlineGameMatchmaking_X::RecordStart") != std::string::npos) {
            queuedMmr = 0; queuedPlaylist = 0; queuedPlaylists = 0; partySize = 0;
        }
        const auto leaderMmr = line.find("Matchmaking: Pre-divide PartyLeaderMMR:");
        if (leaderMmr != std::string::npos) {
            const double raw = std::atof(line.c_str() + leaderMmr + 39);
            const long rounded = std::lround(raw * 20.0 + 100.0);
            if (rounded > 0 && rounded < 10000) queuedMmr = static_cast<int>(rounded);
        }
        if (line.find("Matchmaking: StartMatchmaking ") != std::string::npos) {
            const auto pos = line.find(" for playlists ");
            if (pos != std::string::npos) queuedPlaylist = std::atoi(line.c_str() + pos + 15);
        }
        if (line.find("PreferredPlaylists.Length=(") != std::string::npos) {
            const auto pl = line.find("PreferredPlaylists.Length=(");
            queuedPlaylists = std::atoi(line.c_str() + pl + 27);
            const auto party = line.find("Party.GetOrderedPartyMemberIDs().Length=(");
            if (party != std::string::npos) partySize = std::atoi(line.c_str() + party + 41);
        }
        if (line.find("JoinGame:") != std::string::npos ||
            line.find("CheckReservation:") != std::string::npos) {
            auto pos = line.find("PlaylistId=");
            std::size_t len = 11;
            if (pos == std::string::npos) { pos = line.find("Playlist="); len = 9; }
            if (pos != std::string::npos) pendingPlaylist = std::atoi(line.c_str()+pos+len);
        }
        const auto browse = line.find("DevNet: Browse: ");
        if (browse == std::string::npos) return;
        const auto url = line.substr(browse+16);
        if (url.find("JoinGameTransition") != std::string::npos) return;
        freeplay = url.find("GameTags=Freeplay") != std::string::npos ||
                   url.find("GameTags=FreePlay") != std::string::npos ||
                   url.find("GameInfo_Tutorial") != std::string::npos;
        // A numeric host and port identify a server join, including local proxy addresses.
        const auto colon = url.find(':');
        if (!url.empty() && url[0] >= '0' && url[0] <= '9' && colon != std::string::npos) {
            session=GameSession::Online;
            activePlaylist = pendingPlaylist;
            activeMmr = (partySize == 1 && queuedPlaylists == 1 &&
                         queuedPlaylist > 0 && queuedPlaylist == activePlaylist && queuedMmr > 0)
                            ? queuedMmr
                            : 0;
            queuedMmr = 0; queuedPlaylist = 0; queuedPlaylists = 0; partySize = 0;
        } else {
            session=freeplay ? GameSession::Freeplay :
                (url.find("GameInfo_Replay")!=std::string::npos || url.find("?Replay")!=std::string::npos ? GameSession::Replay :
                 url.find("MENU_")!=std::string::npos || url.find("Menu_")!=std::string::npos ? GameSession::Menu : GameSession::Local);
            activePlaylist = 0; pendingPlaylist = 0; activeMmr = 0;
        }
    }
    int OnlineMmr(int playlist) const {
        return session == GameSession::Online && activePlaylist > 0 && activePlaylist == playlist ? activeMmr : 0;
    }
    PresenceSession Presence(int reportedPlaylist,bool practice,bool replay,bool solo) const {
        // PlaylistId and bReplay can retain values from the preceding match or
        // transient goal/instant replays. A confirmed map/server session wins.
        if(session==GameSession::Menu) return {false,false,false,0};
        if(session==GameSession::Freeplay) return {true,true,false,0};
        if(session==GameSession::Replay) return {true,false,true,0};
        if(session==GameSession::Online)
            return {true,false,false,activePlaylist ? activePlaylist : reportedPlaylist};
        if(practice || solo) return {true,true,false,0};
        if(session==GameSession::Local) return {true,false,replay,0};
        return {true,false,replay,reportedPlaylist};
    }
};
}
