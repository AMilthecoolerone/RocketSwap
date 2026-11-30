const fs=require('fs'),vm=require('vm'),assert=require('assert');
const source=fs.readFileSync('tools/live-preset-ui/runtime/ReadOnlyProbe.as','utf8');
function method(name){const start=source.indexOf('private static function '+name+'(');assert(start>=0);let end=source.indexOf('\n        private static function ',start+1);assert(end>start);let text=source.slice(start,end).replace('private static function ','function ').replace(/:\s*(int|uint|String|Boolean|Array|Object|void|\*)(?=[,)\s=;{])/g,'');
 while(text.includes('for each(')){const a=text.indexOf('for each('),b=a+9;let count=1,c=b;while(count){if(text[c]=='(')count++;if(text[c]==')')count--;c++;}const header=text.slice(b,c-1),split=header.indexOf(' in ');assert(split>0);text=text.slice(0,a)+'for('+header.slice(0,split)+' of Object.values('+header.slice(split+4)+'))'+text.slice(c);}
 return text;}
const names=['instanceKey','ownedInstances','isOwned','load','detail','rememberFilters','restoreFilters','findCandidates','findFilteredCandidates','nextCandidate','matches','accept','setHash','finish','quote'];
const context={getTimer:()=>0,int:v=>v|0,String,Boolean,Error,Array,Object,console};vm.createContext(context);vm.runInContext(names.map(method).join('\n'),context);
const upper='{ABCD1234-ABCD-1234-ABCD-1234ABCD1234}',lower='abcd1234abcd1234abcd1234abcd1234',other='bbbb1234abcd1234abcd1234abcd1234';
function reset(unlocked,filtered,owned){Object.assign(context,{instances:{},known:{},requested:{slot:3,id:63,paint:'Crimson'},pending:[{slot:3,id:63,paint:'Crimson',team:0},{slot:3,id:63,paint:'Crimson',team:1}],target:{slots:[[3,0,0]],teams:[]},descriptors:[],missing:[],index:0,phase:'',filters:null,filterCalls:0});
 const products={101:{hash:101,id:63,slot:3,instance:other,paint:'Cobalt',owned:false},102:{hash:102,id:63,slot:3,instance:lower,paint:'Crimson',owned:false}};
 const filter={Label:'Sparkles',bIgnoreEquipped:true,FilterProducts:()=>{context.filterCalls++;return filtered;},SetStackProducts:()=>{},SetLabel:()=>{},SetIgnoreEquipped:()=>{}};
 context.api=name=>name=='Products'?{GetUnlockedProductIDs:()=>unlocked,GetMatchingInstancesByProductID:()=>owned,LoadProduct:h=>context.product=products[h]}:name=='ProductFilter'?filter:{getAllRows:()=>[]};
 context.field=name=>({HashID:context.product.hash,BaseProductID:context.product.id,ProductSlot:context.product.slot,ProductID:context.product.instance,ProductPaintColorName:context.product.paint,bProductUnlocked:context.product.owned})[name];}
function drive(){context.findCandidates();let steps=0;while(context.phase=='candidate'){assert(++steps<20);const item=context.detail();if(item.id==context.requested.id)context.seenInstances[context.instanceKey(item.instance)]=true;if(context.matches(item))context.accept(item);else context.nextCandidate();}}
reset([101,102],[101],[upper,other]);drive();assert.equal(context.target.slots[0][1],102);assert.equal(context.target.slots[0][2],102);assert(context.pending.every(p=>p.resolved));assert.equal(context.filterCalls,0,'Owned direct lookup must leave garage filters untouched');
reset([],[101,102],[upper,other]);drive();assert.equal(context.target.slots[0][1],102,'Filtered fallback resolves the same painted variant');context.restoreFilters();assert.equal(context.filters,null);
reset([101],[101],[other]);drive();assert.equal(context.missing.length,1,'Confirmed absent paint may be delivered');
reset([101],[101],[upper,other]);assert.throws(drive,/hidden from the garage lookup/);assert.equal(context.missing.length,0,'Unseen ownership must never request a duplicate');
assert.equal(context.instanceKey(upper),lower);assert(context.ownedInstances(63).includes(lower));
console.log('Actual native lookup functions passed: filtered/stacked painted inventory, GUID normalization, shared team resolution, fallback, confirmed missing variants and unseen-owner duplicate prevention.');

context.filters=null;context.view=0;context.clock={delay:0};context.nonce='abc';context.missing=[{id:63,paint:'Crimson'}];let wire='';context.api=()=>({CopyToClipboard:value=>wire=value,PasteFromClipboard:()=> 'RSP1|'+context.nonce+'|IMPORT|'});
context.missingVerified=false;context.finish('{"success":false,"error":"unresolved owner"}');assert(!JSON.parse(wire.split('|').slice(2).join('|')).missing,'Partial lookup must not request any spawning');
context.nonce='def';context.missingVerified=true;context.finish('{"success":false,"error":"missing variant"}');assert(JSON.parse(wire.split('|').slice(2).join('|')).missingVerified,'Only complete absence classification may request delivery');
console.log('Partial-error replies suppress delivery; verified absence replies explicitly authorize matching missing variants.');
