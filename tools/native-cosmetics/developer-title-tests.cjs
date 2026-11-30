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
vm.runInContext(['normalize','label','parse','paint'].map(method).join('\n'),context);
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
context.lastRosterCount=-1;
context.log=()=>{};
context.getDefinitionByName=name=> name.includes('UIShellHooks')?{SHELL_CallUnrealFunction:()=>cap}:
 name.includes('LocalPlayer')?{PlayerID:id+'|0'}:{CopyToClipboard:command=>copies.push(command),PasteFromClipboard:()=>{pastes++;return body;}};
vm.runInContext(method('tick'),context);
context.tick(null);assert.equal(copies.length,0);assert.equal(pastes,0); // Missing ABI must never touch clipboard APIs.
now=7000;cap=context.ABI;context.tick(null);assert.equal(copies.pop(),context.SEND+id);assert.equal(context.pending,true);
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

for(const [key,title] of Object.entries({developer:'RS DEVELOPER',admin:'RS DISCORD ADMIN',qa:'RS QA TESTER',senior_support:'RS SENIOR SUPPORT',tier2_support:'RS TIER 2 SUPPORT',tier1_support:'RS TIER 1 SUPPORT',vip_supporter:'RS VIP SUPPORTER',elite_supporter:'RS ELITE SUPPORTER',supporter:'RS SUPPORTER'})){
 const parsed=context.parse('RSDEV2\n30\t'+id+'\t'+key+'\t123456\tABCDEF\n',now);
 assert.equal(parsed[id].title,title);context.roster=parsed;state.id=id;state.applied=false;context.paint(field,state);
 assert.equal(field.text,title);assert.equal(field.textColor,0x123456);assert.equal(field.filters[0].args[0],0xABCDEF);
}
for(const suffix of ['forged\t123456\tABCDEF','qa\t<script>\tABCDEF','qa\t123456\tNaN'])assert.equal(Object.keys(context.parse('RSDEV2\n30\t'+id+'\t'+suffix+'\n',now)).length,0);
console.log('PASS: all nine role titles, per-role colors/glow and invalid metadata rejection');

const steam='Steam|76561198000000001';
assert.equal(context.normalize(steam+'|0'),steam);
const mixed=context.parse('RSDEV2\n30\t'+id+'\tdeveloper\tFF00BE\tFF0070\n30\t'+steam+'\tqa\tFFD56C\tB3954C\n',now);
assert.equal(Object.keys(mixed).length,2);assert.equal(mixed[steam].title,'RS QA TESTER');
state.id=id;state.applied=false;state.alpha=.4;context.roster={[id]:{expires:now+5000,title:'RS DEVELOPER',color:0xFF00BE,glow:0xFF0070}};
field.alpha=.4;field.visible=false;context.paint(field,state);assert.equal(field.alpha,1);
field.visible=false;field.alpha=.6;context.paint(field,state);assert.equal(field.visible,true);assert.equal(field.alpha,1);
context.roster={};context.paint(field,state);assert.equal(field.alpha,.4);
console.log('PASS: mixed Steam/Epic roster, inherited opacity/visibility and original-alpha restoration');
