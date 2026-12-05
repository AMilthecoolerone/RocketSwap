#include "app/MatchPresenceData.h"
#include "backend/LivePresenceSnapshot.h"
#include <cassert>
#include <sstream>
#include <iostream>
using namespace rs::app;
MatchPresence Read(const std::string& live,bool connected=true) {
    std::istringstream stream(std::string("S\t0\t0\t0\t0\t0\t0\t0\t")+(connected?"1":"0")+"\n"+live);
    return ParseMatchPresence(stream,1000);
}
int main() {
    rs::backend::presenceSnapshot.Publish("S\t0\t0\t0\t0\t0\t0\t0\t1\nL\t1\t2v2\t3\t2\t125\t0\t0\t\t0\t1450\t11\t0\t0\t1000\t1\n");
    std::istringstream memory(rs::backend::presenceSnapshot.Read());
    assert(PresenceDetails(ParseMatchPresence(memory,1000))=="Ranked 2v2 | MMR: 1450");
    auto m=Read("L\t1\t1v1\t3\t2\t125\t0\t0\tTester\t0\t1450\t10\t1\t0\t1000\n");
    assert(PresenceDetails(m)=="Freeplay" && PresenceScore(m).empty() && !PresenceMatch(m));
    m=Read("L\t1\t2v2\t3\t2\t125\t0\t0\tTester\t0\t1450\t11\t0\t0\t1000\n");
    assert(PresenceDetails(m)=="Ranked 2v2 | MMR: 1450");
    assert(PresenceScore(m)=="Score 3 - 2 | 2:05 remaining");
    m.overtime=true; assert(PresenceScore(m)=="Score 3 - 2 | Overtime");
    m.mmr=0; assert(PresenceDetails(m)=="Ranked 2v2");
    m.ranked=false; m.mmr=1450; assert(PresenceDetails(m)=="2v2 | MMR: 1450");
    m.mmr=0; assert(PresenceDetails(m)=="2v2");
    m.replay=true; assert(PresenceDetails(m)=="Watching a replay" && PresenceScore(m).empty());
    m=Read("L\t1\tHoops\t1\t2\t60\t0\t0\tTester\t0\t900\t27\t0\t0\t1000\n");
    assert(PresenceDetails(m)=="Ranked Hoops | MMR: 900");
    m=Read("L\t1\t2v2\t3\t2\t125\t0\t0\t\t0\t0\t11\t0\t0\t1000\t1\n");
    assert(PresenceDetails(m)=="Ranked 2v2" && PresenceScore(m)=="Score 3 - 2 | 2:05 remaining");
    assert(!Read("L\t1\tMatch\t0\t0\t0\t0\t0\t\t0\t0\t0\t0\t0\t1000\t0\n").active);
    assert(!Read("L\t1\t1v1\t0\t0\t300\t0\t0\tTester\t0\t1450\n").active);
    assert(!Read("L\t1\t1v1\t0\t0\t300\t0\t0\tTester\t0\t1450\t10\t0\t0\t980\n").active);
    assert(!Read("L\t1\t1v1\t0\t0\t300\t0\t0\tTester\t0\t1450\t10\t0\t0\t1000\n",false).active);
    std::cout<<"Presence freeplay, ranked rating/score/clock, overtime and stale-state checks passed\n";
}
