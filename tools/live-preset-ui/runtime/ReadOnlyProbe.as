package rocketswap.preset {
    import flash.events.TimerEvent;
    import flash.utils.Timer;
    import flash.utils.getTimer;
    import flash.utils.getDefinitionByName;

    // Only the two bounded preset operations are exposed. No arbitrary API calls.
    // The historical class name is retained for the validated startup hook.
    public class ReadOnlyProbe {
        private static const SLOTS:Array = [0,1,2,3,4,5,7,12,13,14,15,18];
        private static var clock:Timer;
        private static var nonce:String = "";
        private static var lastNonce:String = "";
        private static var action:String;
        private static var phase:String = "";
        private static var deadline:int;
        private static var saved:Object;
        private static var target:Object;
        private static var view:int;
        private static var descriptors:Array;
        private static var hashes:Array;
        private static var index:int;
        private static var loaded:int;
        private static var pending:Array;
        private static var requested:Object;
        private static var candidates:Array;
        private static var candidateIndex:int;
        private static var candidateFallback:Boolean;
        private static var filters:Array;
        private static var filterLabel:String;
        private static var filterIgnore:Boolean;
        private static var mutated:Boolean;
        private static var failure:String;
        private static var retries:int;
        private static var bodyState:Object;
        private static var bodiesDone:Boolean;
        private static var missing:Array;
        private static var missingVerified:Boolean;
        private static var settleUntil:int;
        private static var known:Object = {};
        private static var instances:Object;
        private static var seenInstances:Object;
        private static var filterStackChanged:Boolean;
        private static var loadUntil:int;

        public static function start(update:Function):String {
            if (clock == null) {
                clock = new Timer(250);
                clock.addEventListener(TimerEvent.TIMER, tick);
                clock.start();
            }
            return "";
        }
        private static function api(name:String):Object { return getDefinitionByName("tagame.api::" + name); }
        private static function quote(s:String):String {
            return '"' + s.replace(/\\/g,"\\\\").replace(/"/g,'\\"').replace(/[\x00-\x1f]/g," ") + '"';
        }
        private static function field(name:String):Object {
            return getDefinitionByName("projectx.api::DataAPI")["getValue"]("Products",0,name);
        }
        private static function capture():Object {
            var state:Object = {slots:[],teams:[]};
            for each (var row:Object in api("GarageProductSlots")["getAllRows"]())
                state.slots.push([int(row.SlotIndex),int(row.EquippedHashID0),int(row.EquippedHashID1)]);
            if (hashAt(state,0,0)==0 || hashAt(state,0,1)==0) throw new Error("Open Garage > Customize Car before using a preset code.");
            var teams:Object = api("GarageTeams");
            for (var t:int=0;t<2;t++) state.teams.push([int(teams["GetTeamColorID"](t)),int(teams["GetCustomColorID"](t)),
                int(teams["GetTeamFinishHashID"](t)),int(teams["GetCustomFinishHashID"](t))]);
            return state;
        }
        private static function palette(team:int, secondary:Boolean):Array {
            return api(secondary ? "CarColorsCarCustom" : team==0 ? "CarColorsTeam0" : "CarColorsTeam1")["getAllRows"]();
        }
        private static function rgb(team:int, secondary:Boolean, id:int):uint {
            for each(var row:Object in palette(team,secondary)) if(int(row.ColorID)==id) return uint(row.Value);
            throw new Error("The current car color could not be read.");
        }
        private static function colorId(team:int, secondary:Boolean, hex:String):int {
            if(!/^[0-9A-Fa-f]{6}$/.test(hex)) throw new Error("Invalid preset color.");
            var value:uint=uint(parseInt(hex,16));
            for each(var row:Object in palette(team,secondary)) if((uint(row.Value)&0xffffff)==value) return int(row.ColorID);
            throw new Error("This preset uses a color outside your current game palette. Add that color in Custom Car Colors, then restart the game.");
        }
        private static function parse(payload:String):Object {
            var parts:Array=payload.split(";"); if(parts.length!=2) throw new Error("Invalid preset teams.");
            var out:Object={slots:[],teams:[]};
            for each(var slot:int in SLOTS) out.slots.push([slot,0,0]);
            pending=[];
            for(var t:int=0;t<2;t++) {
                var values:Array=String(parts[t]).split(","); if(values.length!=38) throw new Error("Incomplete preset.");
                out.teams.push([colorId(t,false,values[0]),colorId(t,true,values[1]),0,0]);
                var seen:Object={};
                for(var i:int=2;i<values.length;i+=3) {
                    if(!/^\d{1,2}$/.test(values[i])||!/^\d{1,7}$/.test(values[i+1])) throw new Error("Invalid preset item.");
                    slot=int(values[i]); var id:int=int(values[i+1]); var paint:String=String(values[i+2]);
                    if(SLOTS.indexOf(slot)<0||seen[slot]||id>1000000||paint.length>40||/[|;\x00-\x1f]/.test(paint)) throw new Error("Invalid preset item.");
                    seen[slot]=true;
                    if(id==0) { if(slot==0||slot==2||slot==3||slot==7||slot==12||paint!="") throw new Error("A required preset item is missing."); continue; }
                    pending.push({team:t,slot:slot,id:id,paint:paint});
                }
            }
            pending.sort(function(a:Object,b:Object):Number {return (a.slot==0?0:1)-(b.slot==0?0:1);});
            return out;
        }
        private static function hashAt(state:Object, slot:int, team:int):int {
            if(slot==7||slot==12) return int(state.teams[team][slot==7?2:3]);
            for each(var row:Array in state.slots) if(row[0]==slot) return int(row[team+1]);
            return 0;
        }
        private static function setHash(state:Object, slot:int, team:int, hash:int):void {
            if(slot==7||slot==12) state.teams[team][slot==7?2:3]=hash;
            for each(var row:Array in state.slots) if(row[0]==slot) row[team+1]=hash;
        }
        private static function instanceKey(value:*):String {
            return String(value).toLowerCase().replace(/[{}-]/g, "");
        }
        private static function ownedInstances(id:int):Array {
            if(instances[id]==null){var result:Array=[];for each(var uid:* in api("Products")["GetMatchingInstancesByProductID"](id) || [])result.push(instanceKey(uid));instances[id]=result;}
            return instances[id];
        }
        private static function isOwned(item:Object):Boolean {
            return item.owned || ownedInstances(item.id).indexOf(instanceKey(item.instance))>=0;
        }
        private static function load(hash:int):void { loaded=hash;loadUntil=getTimer()+2500;api("Products")["LoadProduct"](hash,1,0,false); }
        private static function detail():Object {
            if(int(field("HashID"))!=loaded) throw new Error("The game did not resolve an item. No incomplete preset was accepted.");
            var item:Object={hash:loaded,id:int(field("BaseProductID")),slot:int(field("ProductSlot")),instance:instanceKey(field("ProductID")),
                paint:String(field("ProductPaintColorName")),owned:Boolean(field("bProductUnlocked"))};
            item.owned=isOwned(item);if(item.owned)known[loaded]=item;
            return item;
        }
        private static function rememberFilters():void {
            var filter:Object=api("ProductFilter");filterLabel=String(filter["Label"]);filterIgnore=Boolean(filter["bIgnoreEquipped"]);filters=[];filterStackChanged=false;
            var before:Array=filter["FilterProducts"](2);
            filter["SetStackProducts"](false,2);
            var after:Array=filter["FilterProducts"](2);
            filterStackChanged=before!=null && after!=null && before.join(",")!=after.join(",");
            var tables:Array=[["Slots","SlotIndex","SetSlotSelected"],["Paints","PaintID","SetPaintSelected"],
                ["Qualities","Quality","SetQualitySelected"],["SeriesIDs","SeriesID","SetSeriesIDSelected"],["Attributes","Label","SetAttributeSelected"]];
            for each(var table:Array in tables) for each(var row:Object in api("ProductFilter"+table[0])["getAllRows"]())
                filters.push([String(table[2]),row[table[1]],Boolean(row.bSelected)]);
        }
        private static function restoreFilters():void {
            if(filters==null)return; var filter:Object=api("ProductFilter");
            for each(var entry:Array in filters) filter[entry[0]](entry[1],entry[2],2);
            filter["SetLabel"](filterLabel,2);filter["SetIgnoreEquipped"](filterIgnore,2);
            if(filterStackChanged)filter["SetStackProducts"](true,2);filters=null;
        }
        private static function findCandidates():void {
            // This native list is independent of the player's garage search,
            // selected paints/qualities, stacks and current decal/body list.
            candidates=api("Products")["GetUnlockedProductIDs"](requested.slot==12?7:requested.slot);
            candidateIndex=0;seenInstances={};candidateFallback=false;
            if(candidates==null||candidates.length==0){findFilteredCandidates();return;}
            if(candidates.length>20000)throw new Error("The game inventory list is too large to verify safely.");
            phase="candidate";nextCandidate();
        }
        private static function findFilteredCandidates():void {
            if(filters==null)rememberFilters();
            var filter:Object=api("ProductFilter");
            for each(var entry:Array in filters) {
                var selected:Boolean=entry[0]=="SetSlotSelected" && int(entry[1])==(requested.slot==12?7:requested.slot);
                filter[entry[0]](entry[1],selected,2);
            }
            filter["SetLabel"]("",2);filter["SetIgnoreEquipped"](false,2);
            candidates=filter["FilterProducts"](2);candidateIndex=0;candidateFallback=true;
            if(candidates==null||candidates.length>20000) throw new Error("The game inventory list is unavailable.");
            phase="candidate";nextCandidate();
        }
        private static function nextCandidate():void {
            if(candidateIndex>=candidates.length) {
                if(!candidateFallback){findFilteredCandidates();return;}
                for each(var uid:String in ownedInstances(requested.id))if(!seenInstances[uid])
                    throw new Error("An owned item was hidden from the garage lookup. No duplicate was spawned. Item "+requested.id+" ("+(requested.paint==""?"unpainted":requested.paint)+") could not be fully inspected.");
                missing.push(requested);index++;phase="resolve";
                if(requested.slot==0) {missingVerified=true;throw new Error("The preset body must be added to your live inventory first.");}
                return;
            }
            load(int(candidates[candidateIndex++]));
        }
        private static function matches(item:Object):Boolean {
            // The app validates each item's catalogue slot before the request.
            // Resolve the exact owned catalogue item and paint, never a donor.
            return isOwned(item) && item.id==requested.id && item.paint==requested.paint;
        }
        private static function resolveNext():void {
            while(index<pending.length && pending[index].resolved)index++;
            if(!bodiesDone && (index>=pending.length || pending[index].slot!=0)) {
                if(!equal(saved,capture()))throw new Error("Your car changed during import. Please import again.");
                bodyState=capture();
                for(var t:int=0;t<2;t++)setHash(bodyState,0,t,hashAt(target,0,t));
                var a:int=hashAt(target,0,0),b:int=hashAt(target,0,1);
                if(a!=b && !Boolean(api("Garage")["AllowTeamSpecificEquip"](0,a)))throw new Error("Rocket League uses one body for both teams. This code requests different bodies.");
                mutated=true;
                for(t=0;t<2;t++)if(hashAt(saved,0,t)!=hashAt(target,0,t))api("Garage")["EquipProduct"](0,hashAt(target,0,t),t+1);
                settleUntil=getTimer()+4000;
                phase="bodyVerify";return;
            }
            if(index>=pending.length) { restoreFilters();phase="apply";return; }
            requested=pending[index];
            for each(var item:Object in descriptors) if(matches(item)){accept(item);return;}
            for each(item in known)if(item.id==requested.id && item.paint==requested.paint && ownedInstances(item.id).indexOf(instanceKey(item.instance))>=0){
                phase="stock";load(item.hash);return;
            }
            // Stock product details can resolve unpainted owned products quickly.
            if(requested.paint=="") { phase="stock";load(int(api("Products")["GetHashIDFromProductID"](requested.id))); }
            else findCandidates();
        }
        private static function accept(item:Object):void {
            for each(var entry:Object in pending)if(entry.id==item.id && entry.paint==item.paint){
                setHash(target,entry.slot,entry.team,item.hash);entry.resolved=true;
            }
            descriptors.push(item);index++;phase="resolve";
        }
        private static function apply(state:Object):void {
            var current:Object=capture();var garage:Object=api("Garage");
            // Body first, before body-dependent decals and finishes.
            for each(var slot:int in SLOTS) for(var t:int=0;t<2;t++) {
                var desired:int=hashAt(state,slot,t);
                if(hashAt(current,slot,t)==desired)continue;
                if(slot==7) garage["SetTeamFinish"](t,desired);
                else if(slot==12)garage["SetCustomFinish"](t,desired);
                else garage["EquipProduct"](slot,desired,t+1);
            }
            for(t=0;t<2;t++) {
                if(current.teams[t][0]!=state.teams[t][0])garage["SetTeamColor"](t,state.teams[t][0]);
                if(current.teams[t][1]!=state.teams[t][1])garage["SetCustomColor"](t,state.teams[t][1]);
            }
        }
        private static function equal(a:Object,b:Object):Boolean {
            for each(var slot:int in SLOTS)for(var t:int=0;t<2;t++)if(hashAt(a,slot,t)!=hashAt(b,slot,t))return false;
            for(t=0;t<2;t++)for(var i:int=0;i<4;i++)if(a.teams[t][i]!=b.teams[t][i])return false;
            return true;
        }
        private static function exportResult():String {
            if(!equal(saved,capture()))throw new Error("Your car changed while exporting. Please export again.");
            var rows:Array=[];for each(var row:Array in saved.slots)rows.push("["+row.join(",")+"]");
            var teams:Array=[];for(var t:int=0;t<2;t++)teams.push('{"primary":'+rgb(t,false,saved.teams[t][0])+',"secondary":'+rgb(t,true,saved.teams[t][1])+',"finish":'+saved.teams[t][2]+',"customFinish":'+saved.teams[t][3]+'}');
            var products:Array=[];for each(var item:Object in descriptors)products.push('{"hash":'+item.hash+',"id":'+item.id+',"slot":'+item.slot+',"paint":'+quote(item.paint)+',"instance":'+quote(item.instance)+'}');
            return '{"success":true,"slots":['+rows.join(",")+'],"teams":['+teams.join(",")+'],"products":['+products.join(",")+']}';
        }
        private static function finish(result:String):void {
            restoreFilters();if(view!=0)api("Products")["LoadProduct"](view,1,0,false);
            if(missingVerified && missing!=null && missing.length>0) {
                var entries:Array=[];
                for each(var entry:Object in missing)entries.push('{"id":'+entry.id+',"paint":'+quote(entry.paint)+'}');
                result=result.substr(0,result.length-1)+',"missingVerified":true,"missing":['+entries.join(",")+']}';
            }
            var response:String="RSPR1|"+nonce+"|"+result;var shell:Object=api("Shell");
            // Do not replace a new clipboard entry that the player copied meanwhile.
            if(String(shell["PasteFromClipboard"]()).indexOf("RSP1|"+nonce+"|")==0) shell["CopyToClipboard"](response);
            lastNonce=nonce;nonce="";phase="";clock.delay=250;saved=target=null;pending=hashes=descriptors=candidates=null;
        }
        private static function tick(event:TimerEvent):void {
            try {
                if(phase=="") {
                    var command:String=String(api("Shell")["PasteFromClipboard"]());
                    if(command.length>12000||command.indexOf("RSP1|")!=0)return;
                    var parts:Array=command.split("|");if(parts.length!=4||!/^[0-9a-f]{32}$/.test(parts[1])||parts[1]==lastNonce)return;
                    nonce=parts[1];action=parts[2];mutated=false;failure="";retries=0;filters=null;view=0;bodiesDone=false;bodyState=null;missing=[];missingVerified=false;
                    if(action!="EXPORT"&&action!="IMPORT")throw new Error("Unknown preset operation.");
                    saved=capture();view=int(field("HashID"));descriptors=[];index=0;instances={};deadline=getTimer()+80000;clock.delay=40;
                    if(action=="IMPORT") {target=parse(parts[3]);}
                    hashes=[];for each(var slot:int in SLOTS)for(var t:int=0;t<2;t++) {var h:int=hashAt(saved,slot,t);if(h!=0&&hashes.indexOf(h)<0)hashes.push(h);}
                    phase="exportLoad";
                    return;
                }
                if(getTimer()>deadline && phase!="rollback")throw new Error("Preset processing timed out.");
                if(phase=="exportLoad") {
                    while(index<hashes.length && known[int(hashes[index])]!=null && ownedInstances(known[int(hashes[index])].id).indexOf(instanceKey(known[int(hashes[index])].instance))>=0){descriptors.push(known[int(hashes[index])]);index++;}
                    if(index>=hashes.length){if(action=="EXPORT")finish(exportResult());else{index=0;phase="resolve";}return;}
                    load(int(hashes[index]));phase="exportRead";return;
                }
                if((phase=="exportRead"||phase=="stock"||phase=="candidate") && int(field("HashID"))!=loaded && getTimer()<loadUntil)return;
                if(phase=="exportRead") {var item:Object=detail();if(!item.owned||item.id<=0)throw new Error("An equipped item is unavailable for sharing.");descriptors.push(item);index++;phase="exportLoad";return;}
                if(phase=="resolve") {resolveNext();return;}
                if(phase=="bodyVerify") {
                    var current:Object=capture();
                    for(t=0;t<2;t++)if(hashAt(current,0,t)!=hashAt(target,0,t)){if(getTimer()<settleUntil)return;throw new Error("The game could not equip the preset body.");}
                    // Body changes can clear incompatible decals and finishes.
                    bodyState=current;bodiesDone=true;phase="resolve";return;
                }
                if(phase=="stock") {item=detail();if(matches(item))accept(item);else findCandidates();return;}
                if(phase=="candidate") {item=detail();if(item.id==requested.id)seenInstances[instanceKey(item.instance)]=true;if(matches(item))accept(item);else nextCandidate();return;}
                if(phase=="apply") {
                    if(missing.length>0){missingVerified=true;throw new Error("Some preset items must be added to your live inventory first.");}
                    if(!equal(bodyState==null?saved:bodyState,capture()))throw new Error("Your car changed during import. Please import again.");
                    mutated=true;apply(target);phase="verify";return;
                }
                if(phase=="verify") {if(equal(target,capture())){finish('{"success":true,"verified":true}');return;}if(retries++<20){if(retries%5==0)apply(target);return;}throw new Error("The game did not equip the entire preset.");}
                if(phase=="rollback") {
                    if(equal(saved,capture())){finish('{"success":false,"restored":true,"error":'+quote(failure+" Your original car was restored.")+'}');return;}
                    if(retries++>=5){finish('{"success":false,"restored":false,"error":'+quote(failure+" The game could not verify restoration; check your car in the garage.")+'}');return;}
                    apply(saved);return;
                }
            } catch(error:Error) {
                if(nonce=="")return;
                if(phase=="rollback") {finish('{"success":false,"restored":false,"error":'+quote(failure+" Restoration could not be verified; check your car in the garage.")+'}');return;}
                if(mutated) {failure=error.message;phase="rollback";retries=0;try{apply(saved);}catch(ignored:Error){retries=5;}}
                else finish('{"success":false,"error":'+quote(error.message)+'}');
            }
        }
    }
}
