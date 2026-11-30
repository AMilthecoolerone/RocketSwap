package rocketswap.preset {
    import flash.events.Event;
    import flash.events.IOErrorEvent;
    import flash.events.HTTPStatusEvent;
    import flash.events.SecurityErrorEvent;
    import flash.events.TimerEvent;
    import flash.net.URLLoader;
    import flash.net.URLRequest;
    import flash.utils.Timer;
    import flash.utils.getDefinitionByName;

    // Diagnostic only: checks the game's UI connection. Never calls an equip
    // action, writes a save, or changes any game state.
    public class ReadOnlyProbe {
        private static var timer:Timer;
        private static var pending:URLLoader;
        private static var started:Boolean = false;
        private static var attempts:uint = 0;
        private static var ticks:uint = 0;
        private static var waitingSince:uint = 0;
        private static var notify:Function;
        private static var status:String = "RSUI: definitions loaded";

        public static function start(update:Function):String {
            notify = update;
            if (started) return status;
            started = true;
            trace("RocketSwapReadOnlyPresetProbe: started");
            try {
                timer = new Timer(1000, 60);
                timer.addEventListener(TimerEvent.TIMER, tick);
                timer.start();
                status = "RSUI: timer started";
                tick(null);
            } catch (error:Error) {
                status = "RSUI: timer startup error: " + error.toString();
            }
            return status;
        }

        private static function tick(event:TimerEvent):void {
            if (event != null) ticks++;
            if (pending != null) {
                publish("RSUI: HTTP pending; timer ticks=" + ticks + "; attempts=" + attempts);
                if (ticks - waitingSince >= 8) {
                    try { pending.close(); } catch (ignoredClose:Error) {}
                    pending = null;
                    publish("RSUI: HTTP timeout; timer ticks=" + ticks);
                    timer.stop();
                }
                return;
            }
            var hooksAvailable:Boolean = false;
            var garageAvailable:Boolean = false;
            var definitions:String = "";
            try {
                var hooks:Object = getDefinitionByName("projectx.proxy::UIShellHooks");
                hooksAvailable = hooks["SHELL_CallUnrealFunction"] is Function;
            } catch (ignored:Error) { definitions += "; hooks error=" + ignored.toString(); }
            try {
                var garage:Object = getDefinitionByName("tagame.api::Garage");
                garageAvailable = garage["EquipProduct"] is Function;
            } catch (ignoredGarage:Error) { definitions += "; garage error=" + ignoredGarage.toString(); }
            attempts++;
            try {
                pending = new URLLoader();
                waitingSince = ticks;
                pending.addEventListener(Event.COMPLETE, finish);
                pending.addEventListener(IOErrorEvent.IO_ERROR, finish);
                pending.addEventListener(SecurityErrorEvent.SECURITY_ERROR, finish);
                pending.addEventListener(HTTPStatusEvent.HTTP_STATUS, httpStatus);
                status = "RSUI: HTTP requested; hooks=" + hooksAvailable + "; garage=" + garageAvailable + definitions;
                pending.load(new URLRequest("http://127.0.0.1:49371/probe?protocol=1&token=RSUI-20261012-readonly&hooks=" +
                    (hooksAvailable ? "1" : "0") + "&garage=" + (garageAvailable ? "1" : "0") + "&attempt=" + attempts));
            } catch (ignoredLoad:Error) {
                pending = null;
                status = "RSUI: HTTP startup error: " + ignoredLoad.toString() + "; hooks=" + hooksAvailable + "; garage=" + garageAvailable + definitions;
                timer.stop();
            }
            if (event != null) publish(status);
        }

        private static function publish(value:String):void {
            status = value;
            if (notify != null) {
                try { notify(); } catch (ignoredNotify:Error) {}
            }
        }

        private static function httpStatus(event:HTTPStatusEvent):void {
            publish("RSUI: HTTP status=" + event.status + "; timer ticks=" + ticks);
        }

        private static function finish(event:Event):void {
            var confirmed:Boolean = false;
            try { confirmed = event.type == Event.COMPLETE && pending.data == "probe-confirmed"; }
            catch (ignored:Error) {}
            var result:String = "RSUI: " + event.type;
            if (event is IOErrorEvent) result += ": " + IOErrorEvent(event).text;
            else if (event is SecurityErrorEvent) result += ": " + SecurityErrorEvent(event).text;
            else if (confirmed) result = "RSUI: native UI connection confirmed";
            else if (event.type == Event.COMPLETE) {
                try { result += ": " + String(pending.data).substr(0, 100); } catch (ignoredData:Error) {}
            }
            pending = null;
            timer.stop();
            publish(result);
        }
    }
}

