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

    // Presentation only. No inventory, title configuration or game authentication changes.
    public final class DeveloperTitle {
        private static var timer:Timer;
        private static var pending:Boolean = false;
        private static var pendingAt:int;
        private static var lastRequest:int = -10000;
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
            timer=new Timer(500);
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
            for (var item:Object in fields) paint(item as TextField,fields[item]);
            var now:int=getTimer();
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
                    if((body.indexOf("RSDEV1\n")==0 || body.indexOf("RSDEV2\n")==0)) {
                        roster=parse(body,now);pending=false;
                        var count:int=0;for(var member:String in roster)count++;
                        if(count!=lastRosterCount){lastRosterCount=count;log("roster-count-"+count);}
                        for(item in fields)paint(item as TextField,fields[item]);
                    } else if(now-pendingAt>10000) {
                        pending=false;roster={};lastRequest=now;log("native-request-timeout");
                    }
                    return;
                }
                if(now-lastRequest<5000)return;
                localId=normalize(getDefinitionByName("tagame.api::LocalPlayer")["PlayerID"]);
                shell["CopyToClipboard"](SEND+localId);
                pending=true;pendingAt=lastRequest=now;
            } catch(ignored:Error) {
                pending=false;roster={};lastRequest=now;
            }
        }
        private static function log(stage:String):void {
            try {getDefinitionByName("tagame.api::DevUtil")["Log"]("RocketSwapDeveloper",stage);}
            catch(ignored:Error) {}
        }
        private static function label(key:String):String {
            switch(key) {
                case "developer":return "RS DEVELOPER";
                case "admin":return "RS DISCORD ADMIN";
                case "qa":return "RS QA TESTER";
                case "senior_support":return "RS SENIOR SUPPORT";
                case "tier2_support":return "RS TIER 2 SUPPORT";
                case "tier1_support":return "RS TIER 1 SUPPORT";
                case "vip_supporter":return "RS VIP SUPPORTER";
                case "elite_supporter":return "RS ELITE SUPPORTER";
                case "supporter":return "RS SUPPORTER";
            }
            return "";
        }
        // The local bridge supplies remaining lifetimes, never permanent badges.
        private static function parse(body:String,now:int):Object {
            var result:Object={};
            if(body.length>32768)return result;
            var lines:Array=body.split("\n");
            var header:String=String(lines.shift());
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
