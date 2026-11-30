package rocketswap.preset {
    import flash.events.TimerEvent;
    import flash.utils.Timer;
    import flash.utils.getDefinitionByName;

    // Compare only the user-copied diagnostic marker. Never display or export
    // clipboard contents, invoke an equip action, or modify a save.
    public class ReadOnlyProbe {
        private static var started:Boolean = false;
        private static var timer:Timer;
        private static var notify:Function;
        private static var status:String = "RSUI: clipboard test ready";
        private static var ticks:uint = 0;

        public static function start(update:Function):String {
            notify = update;
            if (started) return status;
            started = true;
            timer = new Timer(1000, 600);
            timer.addEventListener(TimerEvent.TIMER, tick);
            timer.start();
            tick(null);
            return status;
        }

        private static function tick(event:TimerEvent):void {
            if (event != null) ticks++;
            try {
                var shell:Object = getDefinitionByName("tagame.api::Shell");
                if (!(shell["PasteFromClipboard"] is Function)) {
                    status = "RSUI: native clipboard function unavailable";
                    timer.stop();
                } else {
                    var raw:Object = shell["PasteFromClipboard"]();
                    var empty:Boolean = raw == null || String(raw).length == 0;
                    var marker:String = raw == null ? "" : String(raw);
                    marker = marker.replace(/^\s+|\s+$/g, "");
                    var matched:Boolean = marker == "RSUI-READONLY-20261012";
                    marker = null;
                    raw = null;
                    status = matched ? "RSUI: native clipboard marker confirmed" :
                        (empty ? "RSUI: native paste returned empty text; timer ticks=" :
                        "RSUI: native paste returned other text; timer ticks=") + ticks;
                    if (matched) timer.stop();
                }
            } catch (error:Error) {
                // Error names/IDs reveal runtime capability without reporting
                // clipboard values, which could contain unrelated private data.
                status = "RSUI: native clipboard error " + error.name + " #" + error.errorID;
                timer.stop();
            }
            if (event != null && notify != null && (ticks % 5 == 0 || !timer.running)) {
                try { notify(); } catch (ignoredNotify:Error) {}
            }
        }
    }
}
