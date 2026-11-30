// Execute the actual AS3 controller after removing only declarations/type syntax.
const fs=require('fs'),vm=require('vm'),assert=require('assert');
const source=fs.readFileSync(__dirname+'/InstantSuite.as','utf8');
let body=source.match(/public final class InstantSuite\s*\{([\s\S]*)\}\s*\}\s*$/)[1]
 .replace(/private static var /g,'let ').replace(/private static const /g,'const ')
 .replace(/(?:private|public) static function /g,'function ')
 .replace(/:\s*(?:TimerEvent|Timer|String|Boolean|Number|Object|Array|int|void|Error)\b(?!\s*\()/g,'');
function fixture(wire='1|1|freeplay|1.000|current|0|0') {
 let now=0,timers=0,calls=[];
 const event={bOnline:true,bRankedMatch:true,bFullMatchWinnerDecided:false,bHasLeaveMatchPenalty:false,
 bServerTraveling:false,GameState:'ACTIVE',MatchType:'ONLINE',ServerName:'server-a',PlaylistId:'13'};
 const local={bPrimaryPlayer:true,bIsPlayerTrading:false,bIsInParty:false,bPartyLeader:true};
 const api={GameEvent:event,LocalPlayer:local,OnlineMatchStatus:{bSearching:false},Playlists:{getAllRows:()=>[]},
 Matchmaking:{StartMatchmaking:id=>{calls.push(['queue',id]);return true;}},
 Training:{PlayFreeplayWithoutPopup:()=>calls.push(['freeplay']),PlayFreeplayMap:(map,mode)=>calls.push(['map',map,mode])},
 Shell:{ExitToMainMenu:()=>calls.push(['menu'])},DevUtil:{Log:()=>{}}};
 let liveReply=''; const hooks={SHELL_CallUnrealFunction:()=> 'RocketSwap.DeveloperTitles.v2'}; api.Shell.CopyToClipboard=()=>{}; api.Shell.PasteFromClipboard=()=>liveReply || 'RSINS1\n'+wire+'\n'+now; const context={getDefinitionByName:name=>{if(name==='projectx.proxy::UIShellHooks')return hooks;let key=name.split('::')[1];if(!api[key])throw Error(key);return api[key];},
 getTimer:()=>now,Timer:function(){timers++;this.addEventListener=()=>{};this.start=()=>{};},TimerEvent:{TIMER:'timer'},
 int:n=>n|0,Math,isNaN,Boolean,Number,String,Error};
 const run=vm.runInNewContext('(()=>{'+body+';return {start,tick};})()',context);
 run.start(wire);
 return {event,local,api,calls,run,live:reply=>{liveReply=reply;},arm:()=>run.tick(null),tick:t=>{now=t;run.tick(null);},
 finish:()=>{event.GameState='POSTGAME';event.bFullMatchWinnerDecided=true;},timers:()=>timers};
}
let count=0;function test(name,fn){fn();count++;console.log('PASS',name);}
test('disabled creates no timer',()=>assert.equal(fixture('0|1|freeplay|0|current|0|0').timers(),0));
test('no action when attached after completion',()=>{let f=fixture();f.finish();f.tick(9000);assert.deepEqual(f.calls,[]);});
test('Freeplay then same-mode queue once after delay',()=>{let f=fixture();f.arm();f.finish();f.tick(0);f.tick(999);assert.equal(f.calls.length,0);f.tick(1000);f.tick(3000);assert.deepEqual(f.calls,[['freeplay'],['queue',13]]);});
test('penalty flag delays all actions',()=>{let f=fixture();f.arm();f.finish();f.event.bHasLeaveMatchPenalty=true;f.tick(0);f.tick(1000);assert.equal(f.calls.length,0);f.event.bHasLeaveMatchPenalty=false;f.tick(2000);assert.equal(f.calls.length,2);});
test('unsafe completion times out',()=>{let f=fixture();f.arm();f.finish();f.event.bHasLeaveMatchPenalty=true;f.tick(0);f.tick(16001);f.event.bHasLeaveMatchPenalty=false;f.tick(17000);assert.equal(f.calls.length,0);});
test('leaving manually cancels pending actions',()=>{let f=fixture();f.arm();f.finish();f.tick(0);f.event.bOnline=false;f.tick(500);f.event.bOnline=true;f.tick(2000);assert.equal(f.calls.length,0);});
test('server change cancels pending actions',()=>{let f=fixture();f.arm();f.finish();f.tick(0);f.event.ServerName='other';f.tick(2000);assert.equal(f.calls.length,0);});
test('existing queue remains active',()=>{let f=fixture();f.api.OnlineMatchStatus.bSearching=true;f.arm();f.finish();f.tick(0);f.tick(1000);assert.deepEqual(f.calls,[['freeplay']]);});
test('party follower does not act',()=>{let f=fixture();f.local.bIsInParty=true;f.local.bPartyLeader=false;f.arm();f.finish();f.tick(2000);assert.equal(f.calls.length,0);});
test('casual default excluded and opt-in honored',()=>{let f=fixture();f.event.bRankedMatch=false;f.arm();f.finish();f.tick(2000);assert.equal(f.calls.length,0);f=fixture('1|1|stay|0|current|1|0');f.event.bRankedMatch=false;f.arm();f.finish();f.tick(0);assert.deepEqual(f.calls,[['queue',13]]);});
test('private opt-in never queues',()=>{let f=fixture('1|1|menu|0|current|0|1');f.event.MatchType='PRIVATE';f.arm();f.finish();f.tick(0);assert.deepEqual(f.calls,[['menu']]);});
test('tournaments LAN replays training skipped',()=>{for(let kind of ['TOURNAMENT','LAN','REPLAY','TRAINING']){let f=fixture('1|1|menu|0|current|1|1');f.event.MatchType=kind;f.arm();f.finish();f.tick(0);assert.equal(f.calls.length,0);}});
test('legacy arena setting always uses last Freeplay arena',()=>{let f=fixture('1|0|freeplay|0|Stadium_P|0|0');f.arm();f.finish();f.tick(0);assert.deepEqual(f.calls,[['freeplay']]);});
test('missing UI playlist uses native previous-selection sentinel',()=>{let f=fixture();f.event.PlaylistId=undefined;f.arm();f.finish();f.tick(0);f.tick(1000);assert.deepEqual(f.calls,[['freeplay'],['queue',-1]]);});
test('preserves actual playlist before postgame clears UI data',()=>{let f=fixture();f.arm();f.event.PlaylistId='';f.finish();f.tick(0);f.tick(1000);assert.deepEqual(f.calls,[['freeplay'],['queue',13]]);});
test('resolves native playlist key instead of casting it as a number',()=>{let f=fixture();f.event.PlaylistId='RankedDoubles';f.api.Playlists.getAllRows=()=>[{Id:11,KeyName:'RankedDoubles',bRanked:true},{Id:10,KeyName:'RankedDuels',bRanked:true,bSelected:true}];f.arm();f.finish();f.tick(0);f.tick(1000);assert.deepEqual(f.calls,[['freeplay'],['queue',11]]);});
test('resolves exact match name when UI ID is absent',()=>{let f=fixture();f.event.PlaylistId='';f.event.PlaylistName='Doubles';f.api.Playlists.getAllRows=()=>[{Id:2,FriendlyName:'Doubles',bRanked:false},{Id:11,FriendlyName:'Doubles',bRanked:true}];f.arm();f.finish();f.tick(0);f.tick(1000);assert.deepEqual(f.calls,[['freeplay'],['queue',11]]);});
test('unambiguous selected playlist retains ranked mode',()=>{let f=fixture();f.event.PlaylistId='';f.api.Playlists.getAllRows=()=>[{Id:2,bRanked:false,bSelected:true},{Id:11,bRanked:true,bSelected:true}];f.arm();f.finish();f.tick(0);f.tick(1000);assert.deepEqual(f.calls,[['freeplay'],['queue',11]]);});
test('ambiguous selection uses native requeue instead of guessing a mode',()=>{let f=fixture();f.event.PlaylistId='';f.api.Playlists.getAllRows=()=>[{Id:10,bRanked:true,bSelected:true},{Id:11,bRanked:true,bSelected:true}];f.arm();f.finish();f.tick(0);f.tick(1000);assert.deepEqual(f.calls,[['freeplay'],['queue',-1]]);});
test('travel flags changed by Freeplay do not suppress captured requeue',()=>{let f=fixture();f.api.Training.PlayFreeplayWithoutPopup=()=>{f.calls.push(['freeplay']);f.event.bServerTraveling=true;f.event.bOnline=false;f.event.PlaylistId='';};f.arm();f.finish();f.tick(0);f.tick(1000);assert.deepEqual(f.calls,[['freeplay'],['queue',13]]);});
test('queue-off still loads Freeplay without searching',()=>{let f=fixture('1|0|freeplay|0|current|0|0');f.arm();f.finish();f.tick(0);assert.deepEqual(f.calls,[['freeplay']]);});
test('new match rearms once',()=>{let f=fixture('1|1|stay|0|current|0|0');f.arm();f.finish();f.tick(0);f.event.GameState='ACTIVE';f.event.bFullMatchWinnerDecided=false;f.event.ServerName='new';f.tick(1000);f.finish();f.tick(2000);assert.deepEqual(f.calls,[['queue',13],['queue',13]]);});
test('queue failure cannot prevent requested Freeplay',()=>{let f=fixture();f.api.Matchmaking.StartMatchmaking=()=>{throw Error('native failure');};f.arm();f.finish();f.tick(0);f.tick(1000);f.tick(2000);assert.deepEqual(f.calls,[['freeplay']]);});
test('live off cancels a pending post-match action',()=>{let f=fixture();f.arm();f.finish();f.tick(0);f.live('RSINS1\n0|1|freeplay|1|current|0|0');f.tick(500);f.tick(2000);assert.deepEqual(f.calls,[]);});
test('stale live settings cannot authorize actions',()=>{let f=fixture('1|1|freeplay|0|current|0|0');f.arm();f.live('RSINS1\n1|1|freeplay|0|current|0|0\nfixed');f.tick(500);f.finish();f.tick(2501);assert.deepEqual(f.calls,[]);});
console.log(count+' actual-controller checks passed');
