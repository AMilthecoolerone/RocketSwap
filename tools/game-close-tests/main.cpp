#include "backend/GameClose.h"
#include <iostream>
#include <stdexcept>
#include <vector>
using namespace rs::backend;
void Check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
int main(){try{
 std::vector<std::string> events;
 auto action=[&](std::string name,bool success=true){return SessionRestoreStep{name,[&,name,success]{events.push_back(name);return std::make_pair(success,success?std::string{}:std::string("retained backup"));}};};
 auto result=RestoreClosedGameSession([]{return true;},{action("proxy"),action("inventory")});
 Check(!result.first && events.empty(),"Restored while game was running");
 result=RestoreClosedGameSession([]{return false;},{action("proxy"),action("inventory"),action("visuals")});
 Check(result.first && events==std::vector<std::string>{"proxy","inventory","visuals"},"Closed-game restorations not completed");
 events.clear();result=RestoreClosedGameSession([]{return false;},{action("proxy",false),action("inventory"),action("visuals",false)});
 Check(!result.first && events.size()==3 && result.second.find("proxy: retained backup")!=std::string::npos && result.second.find("visuals: retained backup")!=std::string::npos,"Failure swallowed or independent cleanup skipped");
 events.clear();result=RestoreClosedGameSession([]{return false;},{{"proxy",[]{throw std::runtime_error("fixture");return std::make_pair(true,std::string{});}},action("inventory")});
 Check(!result.first && events==std::vector<std::string>{"inventory"},"Exception prevented remaining cleanup or reported success");
 events.clear();int checks=0;result=RestoreClosedGameSession([&]{return ++checks>=2;},{action("proxy"),action("inventory")});
 Check(!result.first && events==std::vector<std::string>{"proxy"},"Game restart did not stop restoration");
 events.clear();checks=0;result=RestoreClosedGameSession([&]{return ++checks>=2;},{action("proxy")});
 Check(!result.first,"Game restart after last restoration reported success");
 std::cout<<"PASS: running-game refusal, ordered cleanup, independent failures, exceptions, restart guards and truthful completion. No real processes or user files modified.\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
