package rocketswap.developer {
    import flash.events.Event;
    import flash.events.IOErrorEvent;
    import flash.events.TimerEvent;
    import flash.filters.GlowFilter;
    import flash.text.TextField;
    import flash.utils.Dictionary;
    import flash.utils.Timer;
    import flash.utils.getTimer;
    import flash.utils.getDefinitionByName;

    // Shared UI reader for title presentation and one-shot local lobby changes.
    public final class DeveloperTitle {
        private static var timer:Timer;
        private static var pending:Boolean = false;
        private static var pendingAt:int;
        private static var lastRequest:int = -10000;
        private static var lastLobby:String = "";
        private static var watching:Boolean=false;
        private static var lastPaint:int=-500;
        private static var lastLook:String = "";
        private static var lastPreview:String = "";
        private static var lastInviteNonce:String = "";
        private static var lastNameNonce:String = "";
        private static var lastFreeplayNonce:String = "";
        private static var localId:String = "";
        private static var roster:Object = {};
        private static var fields:Dictionary = new Dictionary(true);
        private static var bridgeReady:Boolean = false;
        private static var scoreboardSeen:Boolean = false;
        private static var identitySeen:Boolean = false;
        private static var unsupportedSeen:Boolean = false;
        private static var matchedSeen:Boolean = false;
        private static var lastRosterCount:int = -1;
        private static const SEND:String="RocketSwap.DeveloperTitles.v2:send:";
        private static const POLL:String="RocketSwap.DeveloperTitles.v2:poll";
        private static const ABI:String="RocketSwap.DeveloperTitles.v2";

        public static function start(id:String):void {
            if (timer != null) return;
            localId=normalize(id);
            timer=new Timer(100);
            timer.addEventListener(TimerEvent.TIMER,tick);
            timer.start();log("ui-start");tick(null);
        }
        private static function normalize(id:String):String {
            if (id == null || id.length > 96) return "";
            var match:Object=/^(?:Epic\|)?([a-f0-9]{32})(?:[\/|]0)?$/i.exec(id);
            if(match!=null)return "Epic|"+String(match[1]).toLowerCase();
            match=/^Steam\|(7656119[0-9]{10})(?:[\/|]0)?$/i.exec(id);
            return match==null?"":"Steam|"+String(match[1]);
        }
        public static function attach(field:TextField,id:String,hidden:Boolean):void {
            if (field == null) return;
            // A viewer need not use an avatar. Each scoreboard movie starts
            // its own reader even if PlayerAvatar.updateAvatar never executes.
            start("");
            if(!scoreboardSeen){scoreboardSeen=true;log("scoreboard-hook-active");}
            if(!hidden && normalize(id).length>0 && !identitySeen){identitySeen=true;log("scoreboard-id-supported");}
            if(!hidden && normalize(id).length==0 && !unsupportedSeen){unsupportedSeen=true;log("scoreboard-id-unsupported");}
            // Called after the stock renderer has set the actual equipped title.
            // Dictionary values never retain the weak display-object keys.
            fields[field]={id:hidden?"":normalize(id),html:field.htmlText,color:field.textColor,alpha:field.alpha,
                filters:field.filters,visible:field.visible,applied:false};
            paint(field,fields[field]);
        }
        private static function paint(field:TextField,state:Object):void {
            var badge:Object=roster[state.id];
            var active:Boolean=state.id.length>0 && badge!=null && Number(badge.expires)>getTimer();
            if(active && (!state.applied || field.text!=badge.title || field.textColor!=badge.color || state.glow!=badge.glow || !field.visible || field.alpha!=1)) {
                if(!matchedSeen){matchedSeen=true;log("scoreboard-developer-match");}
                field.text=badge.title;field.textColor=badge.color;state.glow=badge.glow;
                field.filters=[new GlowFilter(badge.glow,1,6,6,2,2)];field.visible=true;field.alpha=1;
            } else if(!active && state.applied) {
                field.htmlText=state.html;field.textColor=state.color;
                field.alpha=state.alpha;
                field.filters=state.filters;field.visible=state.visible;
            }
            state.applied=active;
        }
        private static function tick(event:TimerEvent):void {
            var now:int=getTimer();
            if(now-lastPaint>=500){lastPaint=now;for (var item:Object in fields) paint(item as TextField,fields[item]);}
            try {
                var shell:Object=getDefinitionByName("tagame.api::Shell");
                if(!bridgeReady) {
                    if(now-lastRequest<5000)return;
                    lastRequest=now;
                    var hooks:Object=getDefinitionByName("projectx.proxy::UIShellHooks");
                    // This read-only probe never accesses Windows' clipboard.
                    // Never send a reserved command to an unpatched game API.
                    if(String(hooks["SHELL_CallUnrealFunction"]("GFxShell_TA","Shell",0,"GetResponseString"))!=ABI)return;
                    bridgeReady=true;lastRequest=-10000;log("native-bridge-ready");
                }
                if(pending) {
                    // These two synchronous calls are intercepted by the native
                    // bridge and do not read or write the Windows clipboard.
                    shell["CopyToClipboard"](POLL);
                    var body:String=String(shell["PasteFromClipboard"]());
                    if(body.indexOf("RSINS1\t")==0) {
                        var insEnd:int=body.indexOf("\n");
                        body=insEnd>=0 ? body.substring(insEnd+1) : "";
                    }
                    if(body.indexOf("RSLOBBY1\t")==0) {
                        var end:int=body.indexOf("\n");
                        var arena:String=body.substring(9,end);
                        body=body.substring(end+1);
                        if(arena!=lastLobby && /^MMBG_[A-Za-z0-9_]+$/.test(arena)) {
                            var bridge:Object=getDefinitionByName("projectx.proxy::UIShellHooks");
                            var result:String=String(bridge["SHELL_CallUnrealFunction"](
                                "GFxShell_TA","Shell",0,"ReplaceHtmlEntities","RocketSwap.Lobby.v1:"+arena));
                            if(result=="RocketSwap.Lobby.v1:ok:"+arena) {
                                lastLobby=arena;log("lobby-applied: "+arena);
                            }
                        }
                    }
                    if(body.indexOf("RSLOOK3\t")==0) {
                        var lookEnd:int=body.indexOf("\n");
                        var look:String=body.substring(8,lookEnd);body=body.substring(lookEnd+1);
                        var active:Boolean=look.indexOf("?h=1")>=0 || look.indexOf("?w=1")>=0 || look.indexOf("?w=2")>=0 || look.indexOf("?ct=1")>=0 || look.indexOf("?ct=2")>=0 || look.indexOf("?ug=1")>=0 || look.indexOf("?bc=1")>=0 || look.indexOf("?bc=2")>=0 || look.indexOf("?a=1")>=0 || look.indexOf("?f=1")>=0 || look.indexOf("?ds=1")>=0 || look.indexOf("?db=1")>=0 || !/^.*\?d=0(?:\?|$)/.test(look) || (look.indexOf("?dr=")>=0 && !/^.*\?dr=0(?:\?|$)/.test(look)) || (look.indexOf("?dt=")>=0 && !/^.*\?dt=0(?:\?|$)/.test(look)) || (look.indexOf("?ws=")>=0 && !/^.*\?ws=1(?:\?|$)/.test(look)) || (look.indexOf("?ww=")>=0 && !/^.*\?ww=1(?:\?|$)/.test(look)) || (look.indexOf("?wo=")>=0 && !/^.*\?wo=0(?:\?|$)/.test(look));
                        if(active || lastLook!=look) {
                            var bridgeLook:Object=getDefinitionByName("projectx.proxy::UIShellHooks");
                            var probe:String=String(bridgeLook["SHELL_CallUnrealFunction"]("GFxShell_TA","Shell",0,"ReplaceHtmlEntities","RocketSwap.Look.v3:probe"));
                            if(probe.indexOf("RSLOOK3:ready:")==0) {
                                if(look!=lastLook || probe!=lastPreview) {
                                    // The launch snapshot may already have tinted this
                                    // preview before the first desktop reply arrives.
                                    var wModeLast:String=lastLook.indexOf("?w=2")>=0?"2":(lastLook.indexOf("?w=1")>=0?"1":"0");
                                    var wModeNow:String=look.indexOf("?w=2")>=0?"2":(look.indexOf("?w=1")>=0?"1":"0");
                                    var ctModeLast:String=lastLook.indexOf("?ct=2")>=0?"2":(lastLook.indexOf("?ct=1")>=0?"1":"0");
                                    var ctModeNow:String=look.indexOf("?ct=2")>=0?"2":(look.indexOf("?ct=1")>=0?"1":"0");
                                    var resetLook:Boolean=lastLook.length==0 || (lastLook.indexOf("?h=1")>=0 && look.indexOf("?h=0")>=0) || (wModeLast!=wModeNow && wModeLast!="0") || (wModeNow=="2" && lastLook!=look) || (ctModeLast!=ctModeNow && ctModeLast!="0") || (ctModeNow=="2" && lastLook!=look);
                                    var applied:String=String(bridgeLook["SHELL_CallUnrealFunction"]("GFxShell_TA","Shell",0,"ReplaceHtmlEntities","RocketSwap.Look.v3:"+look+"?reset="+(resetLook ? "1" : "0")));
                                    if(applied=="RSLOOK3:ok") {lastLook=look;lastPreview=probe;log("lobby-appearance-applied-v3");}
                                }
                            } else lastPreview="";
                        }
                    }
                    if(body.indexOf("RSINV1\t")==0) {
                        var invEnd:int=body.indexOf("\n");
                        var invLine:String=invEnd>=0 ? body.substring(7,invEnd) : body.substring(7);
                        body=invEnd>=0 ? body.substring(invEnd+1) : "";
                        var invParts:Array=invLine.split("\t");
                        if(invParts.length==3 && invParts[0].length>0 && invParts[0]!=lastInviteNonce) {
                            lastInviteNonce=invParts[0];
                            var invAction:String=invParts[1];
                            var invTarget:String=invParts[2];
                            var invHooks:Object=getDefinitionByName("projectx.proxy::UIShellHooks");
                            if(invAction=="party") {
                                invHooks["SHELL_CallUnrealFunction"]("GFxData_PartyInvite_TA","PartyInvite",0,"InviteToParty",invTarget);
                                log("party-invite-sent");
                            } else if(invAction=="friend_id") {
                                invHooks["SHELL_CallUnrealFunction"]("GFxData_Friends_TA","Personas",0,"InviteEpicFriend",invTarget);
                                log("friend-invite-id-sent");
                            } else if(invAction=="friend_name") {
                                invHooks["SHELL_CallUnrealFunction"]("GFxData_Friends_TA","Personas",0,"InviteToEpicFriendsByName",invTarget);
                                log("friend-invite-name-sent");
                            }
                        }
                    }
                    if(body.indexOf("RSNAME1\t")==0) {
                        var nameEnd:int=body.indexOf("\n");
                        var nameLine:String=nameEnd>=0 ? body.substring(8,nameEnd) : body.substring(8);
                        body=nameEnd>=0 ? body.substring(nameEnd+1) : "";
                        var nameParts:Array=nameLine.split("\t");
                        if(nameParts.length==2 && nameParts[0].length>0 && nameParts[0]!=lastNameNonce && nameParts[1].length>0) {
                            lastNameNonce=nameParts[0];
                            var nameHooks:Object=getDefinitionByName("projectx.proxy::UIShellHooks");
                            nameHooks["SHELL_CallUnrealFunction"]("GFxShell_TA","Shell",0,"ReplaceHtmlEntities","RocketSwap.Name.v1:"+nameParts[1]);
                            log("live-name-applied");
                        }
                    }
                    if(body.indexOf("RSFREEPLAY1\t")==0) {
                        var fpEnd:int=body.indexOf("\n");
                        var fpLine:String=fpEnd>=0 ? body.substring(12,fpEnd) : body.substring(12);
                        body=fpEnd>=0 ? body.substring(fpEnd+1) : "";
                        var fpParts:Array=fpLine.split("\t");
                        if(fpParts.length==2 && fpParts[0].length>0 && fpParts[0]!=lastFreeplayNonce && fpParts[1].length>0) {
                            lastFreeplayNonce=fpParts[0];
                            var fpHooks:Object=getDefinitionByName("projectx.proxy::UIShellHooks");
                            var fpResult:String=String(fpHooks["SHELL_CallUnrealFunction"]("GFxShell_TA","Shell",0,"ReplaceHtmlEntities","RocketSwap.Freeplay.v1:"+fpParts[1]));
                            if(fpResult=="RocketSwap.Freeplay.v1:ok:"+fpParts[1]) {
                                log("workshop-freeplay-applied:"+fpParts[1]);
                            } else {
                                log("workshop-freeplay-unhandled:"+fpResult);
                            }
                        }
                    }
                    if((body.indexOf("RSDEV1\n")==0 || body.indexOf("RSDEV2\n")==0 || body.indexOf("RSDEV3\n")==0)) {
                        roster=parse(body,now);pending=false;watching=true;
                        var count:int=0;for(var member:String in roster)count++;
                        if(count!=lastRosterCount){lastRosterCount=count;log("roster-count-"+count);}
                        for(item in fields)paint(item as TextField,fields[item]);
                    } else if(now-pendingAt>10000) {
                        pending=false;watching=false;roster={};lastRequest=now;log("native-request-timeout");
                    }
                    return;
                }
                if(!watching && now-lastRequest<5000)return;
                localId=normalize(getDefinitionByName("tagame.api::LocalPlayer")["PlayerID"]);
                shell["CopyToClipboard"](SEND+localId+(watching ? ":watch" : "")+";"+shown());
                pending=true;pendingAt=lastRequest=now;
            } catch(ignored:Error) {
                pending=false;watching=false;roster={};lastRequest=now;
            }
        }
        // The players on the scoreboard. The local helper lists them first, so a
        // long title list never has to be read here.
        private static function shown():String {
            var ids:String="";
            for(var item:Object in fields) {
                var id:String=fields[item].id;
                if(id.length>0 && ids.length<2400 && ids.indexOf(id)<0)ids+=(ids.length>0 ? "," : "")+id;
            }
            return ids;
        }
        private static function log(stage:String):void {
            try {getDefinitionByName("tagame.api::DevUtil")["Log"]("RocketSwapDeveloper",stage);}
            catch(ignored:Error) {}
        }
        private static function label(key:String):String {
            switch(key) {
                case "developer":return "RS DEVELOPER";
                case "admin":return "RS DISCORD ADMIN";
                case "community_manager":return "RS COMMUNITY MANAGER";
                case "core_contributor":return "RS CORE CONTRIBUTOR";
                case "qa":return "RS QA TESTER";
                case "senior_support":return "RS SENIOR SUPPORT";
                case "tier2_support":return "RS TIER 2 SUPPORT";
                case "tier1_support":return "RS TIER 1 SUPPORT";
                case "vip_supporter":return "RS VIP SUPPORTER";
                case "elite_supporter":return "RS ELITE SUPPORTER";
                case "supporter":return "RS SUPPORTER";
                case "holiday26_holiday_hero":return "RS HOLIDAY HERO '26";
                case "holiday26_head_toymaker":return "RS HEAD TOYMAKER '26";
                case "holiday26_santas_helper":return "RS SANTA'S HELPER '26";
                case "holiday26_rudolph":return "RS RUDOLPH '26";
                case "holiday26_blitzen":return "RS BLITZEN '26";
                case "holiday26_comet":return "RS COMET '26";
                case "holiday26_cupid":return "RS CUPID '26";
                case "holiday26_donner":return "RS DONNER '26";
                case "holiday26_vixen":return "RS VIXEN '26";
                case "holiday26_prancer":return "RS PRANCER '26";
                case "holiday26_dancer":return "RS DANCER '26";
                case "holiday26_dasher":return "RS DASHER '26";
            }
            return "";
        }
        private static function plain(text:String):Boolean {
            if(text.length<1 || text.length>32)return false;
            for(var i:int=0;i<text.length;i++)if(text.charCodeAt(i)<32 || text.charCodeAt(i)>126)return false;
            return true;
        }
        // RSDEV3 carries each title's text. A bad line leaves out only that player.
        private static function parseText(lines:Array,now:int):Object {
            var result:Object={};
            for(var i:int=0;i<lines.length && i<256;i++) {
                var parts:Array=String(lines[i]).split("\t");
                if(parts.length!=5)continue;
                var id:String=normalize(parts[1]);var ttl:Number=Number(parts[0]);
                if(id.length==0 || result[id]!=null || isNaN(ttl) || ttl<=0 || ttl>90)continue;
                if(!/^[a-f0-9]{6}$/i.test(parts[2]) || !/^[a-f0-9]{6}$/i.test(parts[3]) || !plain(parts[4]))continue;
                var color:uint=uint("0x"+parts[2]);var glow:uint=uint("0x"+parts[3]);
                result[id]={expires:now+ttl*1000,title:parts[4],color:color,glow:glow};
            }
            return result;
        }
        // The local bridge supplies remaining lifetimes, never permanent badges.
        private static function parse(body:String,now:int):Object {
            var result:Object={};
            if(body.length>32768)return result;
            var lines:Array=body.split("\n");
            var header:String=String(lines.shift());
            if(header=="RSDEV3")return parseText(lines,now);
            if((header!="RSDEV1" && header!="RSDEV2") || lines.length>(header=="RSDEV2"?257:65))return result;
            for each(var line:String in lines) {
                if(line.length==0)continue;
                var parts:Array=line.split("\t");
                if(parts.length!=(header=="RSDEV2"?5:2))return {};
                var id:String=normalize(parts[1]);var ttl:Number=Number(parts[0]);
                if(id.length==0 || isNaN(ttl) || ttl<=0 || ttl>90)return {};
                var title:String="RS DEVELOPER";var color:uint=0xFF00BE;var glow:uint=0xFF0070;
                if(header=="RSDEV2") {
                    title=label(parts[2]);
                    if(title.length==0 || !/^[a-f0-9]{6}$/i.test(parts[3]) || !/^[a-f0-9]{6}$/i.test(parts[4]))return {};
                    color=uint("0x"+parts[3]);glow=uint("0x"+parts[4]);
                }
                if(result[id]!=null)return {};
                result[id]={expires:now+ttl*1000,title:title,color:color,glow:glow};
            }
            return result;
        }
    }
}
