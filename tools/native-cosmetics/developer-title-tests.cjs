// Exercise the actual pure ActionScript methods after removing their type annotations.
const fs=require('node:fs'),vm=require('node:vm'),assert=require('node:assert/strict');
const source=fs.readFileSync(__dirname+'/DeveloperTitle.as','utf8');
function method(name){
  const start=source.indexOf('function '+name+'('),body=source.indexOf('{',start);
  let depth=1,end=body+1;for(;depth;end++){if(source[end]==='{')depth++;if(source[end]==='}')depth--;}
  return source.slice(start,end).replace(/:\s*(String|Object|Number|int|uint|Boolean|void|TextField|Array|TimerEvent|Error)\b/g,'')
    .replace(/for each\(var (\w+) in (\w+)\)/g,'for(var $1 of $2)').replace(/ as TextField/g,'');
}
const context={String,Number,uint:Number,isNaN,getTimer:()=>1000,roster:{},matchedSeen:false,log:()=>{},GlowFilter:function(...args){this.args=args;}};
vm.createContext(context);
vm.runInContext(['normalize','label','plain','parseText','parse','paint','shown'].map(method).join('\n'),context);
const id='Epic|'+'a'.repeat(32),other='Epic|'+'b'.repeat(32);
assert.equal(context.normalize('Epic|'+'A'.repeat(32)+'|0'),id);
for(const bad of ['name',id+'/1',id+'\n','prefix'+id])assert.equal(context.normalize(bad),'');
assert.equal(context.parse('RSDEV1\n10\t'+id+'\n',1000)[id].expires,11000);
for(const input of ['wrong\n10\t'+id,'RSDEV1\n91\t'+id,'RSDEV1\nNaN\t'+id,'RSDEV1\n10\tname'])
  assert.equal(Object.keys(context.parse(input,1000)).length,0);
const state={id,html:'<b>Original title</b>',color:0x123456,filters:['original'],visible:false,applied:false};
const field={htmlText:state.html,text:'Original title',textColor:state.color,filters:state.filters,visible:false};
context.roster={[other]:{expires:5000,title:'RS DEVELOPER',color:0xFF00BE,glow:0xFF0070}};context.paint(field,state);
assert.equal(field.text,'Original title');assert.equal(state.applied,false);
context.roster={[id]:{expires:5000,title:'RS DEVELOPER',color:0xFF00BE,glow:0xFF0070}};context.paint(field,state);
assert.equal(field.text,'RS DEVELOPER');assert.equal(field.textColor,0xFF00BE);assert.equal(field.filters[0].args[0],0xFF0070);assert.equal(field.visible,true);
field.textColor=0xFFFFFF;context.paint(field,state);assert.equal(field.textColor,0xFF00BE);
context.roster={};context.paint(field,state);
assert.equal(field.htmlText,state.html);assert.equal(field.textColor,0x123456);assert.equal(field.filters,state.filters);assert.equal(field.visible,false);
state.id='';context.roster={[id]:{expires:5000,title:'RS DEVELOPER',color:0xFF00BE,glow:0xFF0070}};context.paint(field,state);assert.equal(state.applied,false);
console.log('PASS: actual AS3 ID matching, bounded roster parser, colors, expiration and original-title restoration');
let now=1000,copies=[],pastes=0,cap='',body='';
context.getTimer=()=>now;context.fields={};context.pending=false;context.pendingAt=0;context.lastRequest=-10000;
context.bridgeReady=false;context.SEND='RocketSwap.DeveloperTitles.v2:send:';context.POLL='RocketSwap.DeveloperTitles.v2:poll';context.ABI='RocketSwap.DeveloperTitles.v2';
context.lastRosterCount=-1;context.watching=false;context.lastPaint=-500;
context.log=()=>{};
context.getDefinitionByName=name=> name.includes('UIShellHooks')?{SHELL_CallUnrealFunction:()=>cap}:
 name.includes('LocalPlayer')?{PlayerID:id+'|0'}:{CopyToClipboard:command=>copies.push(command),PasteFromClipboard:()=>{pastes++;return body;}};
vm.runInContext(method('tick'),context);
context.tick(null);assert.equal(copies.length,0);assert.equal(pastes,0); // Missing ABI must never touch clipboard APIs.
now=7000;cap=context.ABI;context.tick(null);assert.equal(copies.pop(),context.SEND+id+';');assert.equal(context.pending,true);
now=7500;body='';context.tick(null);assert.equal(copies.pop(),context.POLL);assert.equal(context.pending,true);
now=8000;body='RSDEV1\n30\t'+id+'\n';context.tick(null);assert.equal(context.pending,false);assert.equal(context.roster[id].expires,38000);
console.log('PASS: missing native ABI makes zero reserved calls; native send/poll/roster completion uses actual AS3 tick');
// Viewer with no avatar callbacks: the real scoreboard attachment must start
// polling itself, once per movie, without requiring developer eligibility.
let timerStarts=0;
context.Timer=function(){this.addEventListener=()=>{};this.start=()=>{timerStarts++;};};
context.TimerEvent={TIMER:'timer'};context.timer=null;context.scoreboardSeen=false;
context.identitySeen=false;context.unsupportedSeen=false;context.roster={};context.bridgeReady=false;cap='';
vm.runInContext([method('start'),method('attach')].join('\n'),context);
context.attach(field,id,false);assert.equal(timerStarts,1);assert.equal(context.identitySeen,true);
context.attach(field,other,false);assert.equal(timerStarts,1);
assert.equal(context.fields[field].id,other);
console.log('PASS: scoreboard-only viewer starts its reader without an avatar callback and does not create duplicate timers');

for(const [key,title] of Object.entries({developer:'RS DEVELOPER',admin:'RS DISCORD ADMIN',community_manager:'RS COMMUNITY MANAGER',core_contributor:'RS CORE CONTRIBUTOR',qa:'RS QA TESTER',senior_support:'RS SENIOR SUPPORT',tier2_support:'RS TIER 2 SUPPORT',tier1_support:'RS TIER 1 SUPPORT',vip_supporter:'RS VIP SUPPORTER',elite_supporter:'RS ELITE SUPPORTER',supporter:'RS SUPPORTER'})){
 const parsed=context.parse('RSDEV2\n30\t'+id+'\t'+key+'\t123456\tABCDEF\n',now);
 assert.equal(parsed[id].title,title);context.roster=parsed;state.id=id;state.applied=false;context.paint(field,state);
 assert.equal(field.text,title);assert.equal(field.textColor,0x123456);assert.equal(field.filters[0].args[0],0xABCDEF);
}
for(const suffix of ['forged\t123456\tABCDEF','qa\t<script>\tABCDEF','qa\t123456\tNaN'])assert.equal(Object.keys(context.parse('RSDEV2\n30\t'+id+'\t'+suffix+'\n',now)).length,0);
console.log('PASS: all nine role titles, per-role colors/glow and invalid metadata rejection');

const steam='Steam|76561198000000001';
{
 const text="NEW TITLE (#1), IT'S-OK!",row=(who,title,color='123456',glow='ABCDEF',ttl=30)=>[ttl,who,color,glow,title].join('\t');
 const bad=[row(other,''),row(other,'X'.repeat(33)),row(other,'CAF\u00c9'),row(other,'A\tB'),row(other,'A','red'),row(other,'A','123456',''),
  row(other,'A','123456','ABCDEF',91),row(other,'A','123456','ABCDEF',0),row('name','A'),row(id,'SECOND'),'x',''];
 const parsed=context.parse(['RSDEV3',row(id,text),...bad,row(steam,'X'.repeat(32)),''].join('\n'),now);
 assert.deepEqual(Object.keys(parsed),[id,steam]);assert.equal(parsed[id].title,text);assert.equal(parsed[id].expires,now+30000);
 context.roster=parsed;state.id=id;state.applied=false;context.paint(field,state);
 assert.equal(field.text,text);assert.equal(field.textColor,0x123456);assert.equal(field.filters[0].args[0],0xABCDEF);
 const crowd=Array.from({length:300},(_,i)=>row('Epic|'+i.toString(16).padStart(32,'0'),'X'));
 assert.equal(Object.keys(context.parse(['RSDEV3',...crowd].join('\n'),now)).length,256);
 context.fields={};context.bridgeReady=true;context.pending=true;body='RSDEV3\n'+row(id,text)+'\n';context.tick(null);
 assert.equal(context.pending,false);assert.equal(context.roster[id].title,text);
 console.log('PASS: RSDEV3 shows the text it came with; bad lines and extra players are skipped one by one');

 // Far more players than the game reads: each request names the scoreboard's
 // players, and every one of them gets a title from the reply.
 const list=Array.from({length:5000},(_,i)=>'Epic|'+i.toString(16).padStart(32,'0'));
 const reply=request=>{ // What developer_bridge.py does: the named players first, 256 at most.
  const asked=request.split(';')[1].split(',');
  return ['RSDEV3',...[...list.filter(who=>asked.includes(who)),...list.filter(who=>!asked.includes(who))].slice(0,256).map(who=>row(who,'T'+list.indexOf(who)))].join('\n')+'\n';
 };
 for(const from of [0,250,2496,4992]){
  const match=list.slice(from,from+8);
  context.fields=Object.fromEntries([...match,match[0],''].map((who,i)=>['row'+i,{id:who,filters:[]}]));
  context.roster={};context.pending=false;context.watching=true;copies.length=0;context.tick(null);
  const request=copies.pop();
  assert.equal(request,context.SEND+id+':watch;'+match.join(','));
  body=reply(request);context.tick(null);
  assert.equal(context.pending,false);
  match.forEach((who,i)=>{
   const label={text:'Original title',visible:true,alpha:1};context.paint(label,{id:who,filters:[],applied:false});
   assert.equal(label.text,'T'+(from+i));
  });
 }
 context.fields=Object.fromEntries(list.slice(0,500).map((who,i)=>['row'+i,{id:who}]));
 assert.ok(context.shown().length<2500);
 context.fields={};context.watching=false;
 console.log('PASS: with 5000 titled players, everyone on the scoreboard is asked for and shown');
}
assert.equal(context.normalize(steam+'|0'),steam);
const mixed=context.parse('RSDEV2\n30\t'+id+'\tdeveloper\tFF00BE\tFF0070\n30\t'+steam+'\tqa\tFFD56C\tB3954C\n',now);
assert.equal(Object.keys(mixed).length,2);assert.equal(mixed[steam].title,'RS QA TESTER');
state.id=id;state.applied=false;state.alpha=.4;context.roster={[id]:{expires:now+5000,title:'RS DEVELOPER',color:0xFF00BE,glow:0xFF0070}};
field.alpha=.4;field.visible=false;context.paint(field,state);assert.equal(field.alpha,1);
field.visible=false;field.alpha=.6;context.paint(field,state);assert.equal(field.visible,true);assert.equal(field.alpha,1);
context.roster={};context.paint(field,state);assert.equal(field.alpha,.4);
console.log('PASS: mixed Steam/Epic roster, inherited opacity/visibility and original-alpha restoration');

// Reuse the live reader: no extra timer or HTTP request for arena changes.
context.fields={};context.lastLobby='';context.bridgeReady=true;
let lobbyCalls=[],lobbyResult='deferred';
context.getDefinitionByName=name=>name.includes('UIShellHooks')?{SHELL_CallUnrealFunction:(...args)=>{
 lobbyCalls.push(args);return 'RocketSwap.Lobby.v1:'+lobbyResult;
}}:name.includes('LocalPlayer')?{PlayerID:id}:{CopyToClipboard:command=>copies.push(command),PasteFromClipboard:()=>body};
body='RSLOBBY1\tMMBG_Woods\nRSDEV1\n30\t'+id+'\n';
context.pending=true;context.tick(null);
assert.equal(context.lastLobby,'');assert.ok(context.roster[id]);
assert.deepEqual(lobbyCalls[0],['GFxShell_TA','Shell',0,'ReplaceHtmlEntities','RocketSwap.Lobby.v1:MMBG_Woods']);
lobbyResult='ok:MMBG_Woods';context.pending=true;context.tick(null);assert.equal(context.lastLobby,'MMBG_Woods');
context.pending=true;context.tick(null);assert.equal(lobbyCalls.length,2);
body='RSLOBBY1\tMMBG_Default\nRSDEV1\n';lobbyResult='ok:MMBG_Default';context.pending=true;context.tick(null);
assert.equal(context.lastLobby,'MMBG_Default');assert.equal(lobbyCalls.length,3);
console.log('PASS: lobby command arguments, match deferral/retry, duplicate suppression, roster preservation and default reset');






context.lastLook='';context.lastPreview='';context.fields={};context.bridgeReady=true;
let looks=[],scope='RSLOOK3:ready:mesh|body|wheel';
context.getDefinitionByName=name=>name.includes('UIShellHooks')?{SHELL_CallUnrealFunction:(...args)=>{looks.push(args[4]);return args[4].endsWith(':probe')?scope:'RSLOOK3:ok';}}:{CopyToClipboard:()=>{},PasteFromClipboard:()=>body};
body='RSLOOK3\t?h=0?w=0?d=0?hr=1\nRSDEV1\n';context.pending=true;context.tick(null);assert.equal(looks.length,2);assert.ok(looks.at(-1).endsWith('?reset=1'));
looks=[];body='RSLOOK3\t?h=1?w=1?d=20?hr=.2\nRSDEV1\n';context.pending=true;context.tick(null);assert.equal(looks.length,2);assert.ok(looks[0].endsWith(':probe'));
context.pending=true;context.tick(null);assert.equal(looks.length,3);assert.ok(looks.at(-1).endsWith(':probe'));
scope='RSLOOK3:deferred';body='RSLOOK3\t?h=1?w=1?d=30?hr=.8\nRSDEV1\n';context.pending=true;context.tick(null);assert.equal(looks.length,4);assert.ok(!context.lastLook.includes('?d=30'));
scope='RSLOOK3:ready:mesh|body|wheel';context.pending=true;context.tick(null);assert.equal(looks.length,6);assert.ok(context.lastLook.includes('?d=30'));
body='RSLOOK3\t?h=0?w=0?d=0?hr=1\nRSDEV1\n';context.pending=true;context.tick(null);assert.ok(looks.at(-1).endsWith('?reset=1'));assert.ok(context.lastLook.includes('?h=0?w=0?d=0'));
let unchanged=looks.length;context.pending=true;context.tick(null);assert.equal(looks.length,unchanged);
body='RSLOOK3\t?h=0?w=0?d=0?f=1?ds=1?db=0\nRSDEV1\n';context.pending=true;context.tick(null);assert.ok(context.lastLook.includes('?f=1?ds=1?db=0'));
console.log('PASS v3: one-time disabled snapshot synchronization, probe before updates, unchanged-write suppression and match deferral');
