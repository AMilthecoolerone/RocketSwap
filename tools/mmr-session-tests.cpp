#include "backend/RankedSession.h"
#include "backend/MatchLogContext.h"
#include <cassert>
#include <iostream>
int main() {
    using namespace rs::backend;
    RankedSession session;
    session.Account("Epic|test|0");
    session.Observe(RankedMode(10), 700);
    session.Observe(RankedMode(11), 1100);
    assert(session.Complete("one", RankedMode(10), 0, 0));
    assert(!session.Complete("one", RankedMode(10), 0, 0));
    session.Observe("1v1", 712);
    assert(session.Get("1v1").Delta() == 12 && session.Get("1v1").wins == 1);
    assert(session.Get("2v2").Delta() == 0 && session.Get("2v2").wins == 0);
    assert(session.Complete("two", "2v2", 1, 0));
    session.Observe("2v2", 1092);
    assert(session.Get("2v2").Delta() == -8 && session.Get("2v2").losses == 1);
    assert(session.Get("2v2").streak == -1);
    assert(!session.Complete("casual", RankedMode(2), 0, 1));
    assert(!session.Complete("spectator", "1v1", 255, 0));
    assert(!session.Complete("unknown", "1v1", 0, -1));
    session.Observe("1v1", -1);
    assert(session.Get("1v1").rating == 712);
    session.Account("Epic|test|0");
    assert(session.Get("1v1").wins == 1);
    session.Account("Steam|other|0");
    assert(session.Get("1v1").wins == 0 && session.Get("1v1").baseline == -1);
    MatchLogContext log;
    log.Line("[1] DevOnline: Logged in as 'Tester'");
    assert(log.username == "Tester");
    log.Line("[2] JoinGame: StartJoin Reservation=((Playlist=10)) JoinSettings=((PlaylistId=10))");
    log.Line("[3] DevNet: Browse: JoinGameTransition?GameTags=Freeplay");
    assert(log.pendingPlaylist == 10 && log.activePlaylist == 0);
    log.Line("[4] DevNet: Browse: 127.0.0.1:50406/MENU_Main_p?Name=.");
    assert(log.activePlaylist == 10);
    log.Line("[5] DevNet: Browse: MENU_Main_p?closed?Name=.");
    assert(log.activePlaylist == 0);
    log.Line("[6] CheckReservation: Received game Playlist=11,Region=test");
    log.Line("[7] DevNet: Browse: 127.0.0.1:50406/MENU_Main_p");
    assert(log.activePlaylist == 11);
    log.Line("[8] DevNet: Browse: woods_p?GameTags=Freeplay");
    assert(log.activePlaylist == 0 && log.pendingPlaylist == 0);
    assert(log.freeplay);
    for(int i=0;i<20;++i) {
        const auto mode=log.Presence(i%2 ? 10 : 0,false,i%2==0,true);
        assert(mode.freeplay && !mode.replay && mode.playlist==0);
    }
    log.Line("[9] CheckReservation: Received game Playlist=10,Region=test");
    log.Line("[10] DevNet: Browse: 127.0.0.1:50406/MENU_Main_p");
    assert(!log.freeplay && log.activePlaylist==10);
    const auto goalReplay=log.Presence(10,false,true,false);
    assert(!goalReplay.freeplay && !goalReplay.replay && goalReplay.playlist==10);
    MatchLogContext offline;
    offline.Line("DevNet: Browse: woods_p?Game=TAGame.GameInfo_Soccar_TA");
    assert(offline.Presence(10,false,true,true).freeplay);
    assert(offline.Presence(10,false,true,false).replay);
    offline.Line("DevNet: Browse: MENU_Main_p?closed");
    assert(!offline.Presence(10,false,true,true).active);
    log.Line("PartyChallenge: InitializeCompetitiveChallenges Online_X.UniqueNetIDToString(OnlinePlayer.PlayerID)=(Epic|test-local|0)");
    assert(log.primaryId=="Epic|test-local|0");

    MatchLogContext mmrLog;
    mmrLog.Line("[0054.34] Matchmaking: OnlineGameMatchmaking_X::RecordStart");
    mmrLog.Line("[0054.34] Matchmaking: Pre-divide PartyLeaderMMR: 64.6767");
    mmrLog.Line("[0054.34] Matchmaking: StartMatchmaking at 2026-12-05 01:11:43 in EU5 for playlists 2 on game server ");
    mmrLog.Line("[0054.34] Matchmaking: PreferredRegions.Length=(1) PreferredPlaylists.Length=(1) Party.GetOrderedPartyMemberIDs().Length=(1)");
    mmrLog.Line("[0074.49] JoinGame: StartJoin Reservation=((Playlist=2)) JoinSettings=((PlaylistId=2))");
    mmrLog.Line("[0079.89] DevNet: Browse: 127.0.0.1:50406/Stadium_P?Name=.");
    assert(mmrLog.OnlineMmr(2) == 1394 && mmrLog.OnlineMmr(11) == 0);
    mmrLog.Line("[0090.00] Matchmaking: OnlineGameMatchmaking_X::RecordStart");
    mmrLog.Line("[0090.00] Matchmaking: Pre-divide PartyLeaderMMR: 70.0000");
    mmrLog.Line("[0090.00] Matchmaking: StartMatchmaking at 2026-12-05 01:15:00 in EU5 for playlists 11 on game server ");
    mmrLog.Line("[0090.00] Matchmaking: PreferredRegions.Length=(1) PreferredPlaylists.Length=(1) Party.GetOrderedPartyMemberIDs().Length=(2)");
    mmrLog.Line("[0095.00] JoinGame: StartJoin Reservation=((Playlist=11)) JoinSettings=((PlaylistId=11))");
    mmrLog.Line("[0099.00] DevNet: Browse: 127.0.0.1:50407/Stadium_P?Name=.");
    assert(mmrLog.OnlineMmr(11) == 0);
    std::cout << "Ranked session and game playlist tests passed\n";
}
