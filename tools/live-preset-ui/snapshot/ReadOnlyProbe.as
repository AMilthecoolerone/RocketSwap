package rocketswap.preset {
    import flash.events.TimerEvent;
    import flash.utils.Timer;
    import flash.utils.getDefinitionByName;

    // Native UI data plus a fixed, reversible palette control check. No item,
    // inventory or save setters and no arbitrary native action dispatch.
    public class ReadOnlyProbe {
        private static var timer:Timer;
        private static var started:Boolean = false;
        private static var notify:Function;
        private static var status:String = "RSUI: garage data test ready";
        private static var phase:String = "";
        private static var originalBlue:int;
        private static var originalOrange:int;
        private static var testBlue:int;
        private static var changed:Boolean;
        private static var restoreAttempts:int;
        private static var inspectPhase:int = 0;
        private static var inspectUid:String;
        private static var originalViewHash:int;
        private static var inspectParts:Array;
        private static var inspectCandidates:Array;
        private static var inspectIndex:int;
        private static var verifiedVariantHash:int;
        private static var equipPhase:int = 0;
        private static var equipSlots:Array;
        private static var equipTeams:Array;
        private static var equipView:int;
        private static var equipChanged:Boolean;
        private static var equipError:String = "";
        private static var equipRetries:int;
        private static var originalBodyDetail:String;

        public static function start(update:Function):String {
            notify = update;
            if (started) return status;
            started = true;
            timer = new Timer(1000, 1200);
            timer.addEventListener(TimerEvent.TIMER, tick);
            timer.start();
            return status;
        }

        private static function api(name:String):Object {
            return getDefinitionByName("tagame.api::" + name);
        }

        private static function quote(value:String):String {
            return '"' + value.replace(/\\/g, "\\\\").replace(/"/g, '\\"').replace(/[\x00-\x1f]/g, " ") + '"';
        }

        private static function scalar(value:Object):String {
            if (value == null) return "null";
            if (value is Number || value is int || value is uint) return isFinite(Number(value)) ? String(value) : "null";
            if (value is Boolean) return value ? "true" : "false";
            if (value is String) return quote(String(value).substr(0, 100));
            return quote("unsupported:" + typeof value);
        }

        private static function rows(name:String, fields:Array):String {
            try {
                var list:Array = api(name)["getAllRows"]();
                var entries:Array = [];
                if (list == null) return "[]";
                if (list.length > 2000) return '{"error":"too many rows"}';
                for each (var row:Object in list) {
                    var pairs:Array = [];
                    for each (var field:String in fields) pairs.push(quote(field) + ":" + scalar(row[field]));
                    entries.push("{" + pairs.join(",") + "}");
                }
                return "[" + entries.join(",") + "]";
            } catch (error:Error) { return '{"error":' + quote(error.name + " #" + error.errorID) + '}'; }
            return "[]";
        }

        private static function numberList(values:Object):String {
            if (!(values is Array)) return '{"type":' + quote(typeof values) + '}';
            var out:Array = [];
            var list:Array = values as Array;
            var count:uint = Math.min(list.length, 2000);
            for (var i:uint = 0; i < count; i++) out.push(scalar(list[i]));
            return "[" + out.join(",") + "]";
        }

        private static function inventory():String {
            var productApi:Object = api("Products");
            var slots:Array = [0,1,2,3,4,5,7,12,13,14,15,18];
            var parts:Array = [];
            for each (var slot:int in slots) {
                try { parts.push(quote(String(slot)) + ":" + numberList(productApi["GetUnlockedProductIDs"](slot))); }
                catch (error:Error) { parts.push(quote(String(slot)) + ':{"error":' + quote(error.name + " #" + error.errorID) + '}'); }
            }
            return "{" + parts.join(",") + "}";
        }

        private static function snapshot():String {
            var out:Array = [];
            out.push('"slots":' + rows("GarageProductSlots", ["SlotIndex","EquippedHashID0","EquippedHashID1","bEnabled"]));
            out.push('"teams":' + rows("GarageTeams", ["TeamColorID","CustomColorID","TeamFinishHashID","CustomFinishHashID"]));
            out.push('"blue":' + rows("CarColorsTeam0", ["ColorID","Value","X","Y"]));
            out.push('"orange":' + rows("CarColorsTeam1", ["ColorID","Value","X","Y"]));
            out.push('"secondary":' + rows("CarColorsCarCustom", ["ColorID","Value","X","Y"]));
            out.push('"unlocked":' + inventory());
            var products:Object = api("Products");
            out.push('"fennecHash":' + scalar(products["GetHashIDFromProductID"](4284)));
            out.push('"fennecInstances":' + numberList(products["GetMatchingInstancesByProductID"](4284)));
            out.push('"liveProducts":' + liveProducts());
            out.push('"garageHashes":' + numberList(api("ProductFilter")["FilterProducts"](2)));
            return "{" + out.join(",") + "}";
        }

        private static function liveProducts():String {
            try {
                var store:Object = getDefinitionByName("projectx.api::DataAPI");
                var count:int = int(store["getRowCount"]("Products"));
                if (count < 0 || count > 2000) return '{"error":"row count out of range"}';
                var list:Array = store["getAllRows"]("Products", ProductSnapshotRow);
                var entries:Array = [];
                for each (var row:ProductSnapshotRow in list) {
                    var pairs:Array = [];
                    for each (var field:String in ProductSnapshotRow.FIELDS) pairs.push(quote(field) + ":" + scalar(row.values[field]));
                    entries.push("{" + pairs.join(",") + "}");
                }
                return "[" + entries.join(",") + "]";
            } catch (error:Error) { return '{"error":' + quote(error.name + " #" + error.errorID) + '}'; }
            return "[]";
        }

        private static function tick(event:TimerEvent):void {
            try {
                var shell:Object = api("Shell");
                if (equipPhase != 0) {
                    continueEquipCheck(shell);
                    refreshStatus();
                    return;
                }
                if (inspectPhase != 0) {
                    continueInspection(shell);
                    refreshStatus();
                    return;
                }
                if (phase != "") {
                    continueColorCheck(shell);
                    refreshStatus();
                    return;
                }
                var command:String = String(shell["PasteFromClipboard"]());
                if (command == "RSUI-EQUIPCHECK-20261012") {
                    beginEquipCheck(shell);
                    refreshStatus();
                    return;
                }
                if (command == "RSUI-INSPECT-20261012") {
                    beginInspection(shell);
                    refreshStatus();
                    return;
                }
                if (command == "RSUI-COLORCHECK-20261012") {
                    beginColorCheck(shell);
                    refreshStatus();
                    return;
                }
                if (command != "RSUI-SNAPSHOT-20261012") return;
                command = null;
                var data:String = snapshot();
                if (data.length > 128000) throw new Error("snapshot too large");
                shell["CopyToClipboard"]("RSUI-SNAPSHOT-RESULT-20261012:" + data);
                data = null;
                status = "RSUI: garage data response sent";
            } catch (error:Error) {
                status = "RSUI: garage data error " + error.name + " #" + error.errorID;
                if (equipPhase != 0) {
                    equipError = error.name + " #" + error.errorID;
                    equipPhase = 3;
                }
                if (inspectPhase != 0 && inspectParts != null) {
                    inspectParts.push('"error":' + quote(error.name + " #" + error.errorID));
                    inspectPhase = 3;
                    try {
                        if (originalViewHash != 0) api("Products")["LoadProduct"](originalViewHash, 1, 0, true);
                    } catch (ignoredRestore:Error) {}
                }
            }
            refreshStatus();
        }

        private static function refreshStatus():void {
            if (notify != null) {
                try { notify(); } catch (ignored:Error) {}
            }
        }

        private static function productDetail():String {
            var store:Object = getDefinitionByName("projectx.api::DataAPI");
            var fields:Array = [];
            for each (var key:String in ProductSnapshotRow.FIELDS)
                fields.push(quote(key) + ":" + scalar(store["getValue"]("Products", 0, key)));
            return "{" + fields.join(",") + "}";
        }

        private static function beginInspection(shell:Object):void {
            var products:Object = api("Products");
            var instances:Array = products["GetMatchingInstancesByProductID"](4284);
            if (instances == null || instances.length == 0) throw new Error("no owned Fennec variant");
            inspectUid = String(instances[0]);
            if (!/^[0-9a-fA-F]{32}$/.test(inspectUid)) throw new Error("unexpected instance identifier");
            originalViewHash = int(products["HashID"]);
            inspectParts = ['"kind":"inspect"', '"expectedInstance":' + quote(inspectUid)];
            inspectCandidates = api("ProductFilter")["FilterProducts"](2);
            if (inspectCandidates == null || inspectCandidates.length == 0 || inspectCandidates.length > 1000)
                throw new Error("garage product list unavailable");
            inspectIndex = 0;
            inspectParts.push('"candidateCount":' + inspectCandidates.length);
            shell["CopyToClipboard"]("RSUI-INSPECT-BUSY-20261012");
            inspectPhase = 1;
            timer.delay = 250;
            // Loads the stock product detail card; never changes equipment.
            products["LoadProduct"](int(products["GetHashIDFromProductID"](4284)), 1, 0, true);
            status = "RSUI: checking template product details";
        }

        private static function continueInspection(shell:Object):void {
            var products:Object = api("Products");
            if (inspectPhase == 1) {
                inspectParts.push('"template":' + productDetail());
                inspectPhase = 2;
                loadCandidate(products);
                status = "RSUI: checking owned variant product details";
                return;
            }
            if (inspectPhase == 2) {
                var currentUid:String = String(products["ProductID"]);
                if (currentUid.toLowerCase() != inspectUid.toLowerCase() && inspectIndex < inspectCandidates.length) {
                    loadCandidate(products);
                    return;
                }
                inspectParts.push('"instance":' + productDetail());
                if (currentUid.toLowerCase() == inspectUid.toLowerCase() && Boolean(products["bProductUnlocked"]))
                    verifiedVariantHash = int(products["HashID"]);
                inspectParts.push('"candidatesRead":' + inspectIndex);
                inspectPhase = 3;
                if (originalViewHash != 0) products["LoadProduct"](originalViewHash, 1, 0, true);
                status = "RSUI: restoring original product detail view";
                return;
            }
            inspectParts.push('"originalViewHash":' + originalViewHash);
            inspectParts.push('"restoredViewHash":' + int(products["HashID"]));
            shell["CopyToClipboard"]("RSUI-SNAPSHOT-RESULT-20261012:{" + inspectParts.join(",") + "}");
            inspectUid = null;
            inspectParts = null;
            inspectCandidates = null;
            inspectPhase = 0;
            timer.delay = 1000;
            status = "RSUI: product lookup test response sent";
        }

        private static function loadCandidate(products:Object):void {
            var entry:Object = inspectCandidates[inspectIndex++];
            var value:Number = entry is Number || entry is String ? Number(entry) : Number(entry["Id"]);
            if (!isFinite(value) || value != Math.floor(value) || value < -2147483648 || value > 4294967295)
                throw new Error("invalid garage hash");
            products["LoadProduct"](int(value), 1, 0, true);
        }

        private static function beginEquipCheck(shell:Object):void {
            if (verifiedVariantHash == 0) throw new Error("resolve owned variant first");
            equipSlots = [];
            for each (var row:Object in api("GarageProductSlots")["getAllRows"]())
                equipSlots.push([int(row["SlotIndex"]), int(row["EquippedHashID0"]), int(row["EquippedHashID1"])]);
            equipTeams = [];
            for (var t:int = 0; t < 2; t++) {
                var teams:Object = api("GarageTeams");
                equipTeams.push([int(teams["GetTeamColorID"](t)), int(teams["GetCustomColorID"](t)),
                    int(teams["GetTeamFinishHashID"](t)), int(teams["GetCustomFinishHashID"](t))]);
            }
            var body:int = savedBody();
            if (body == 0 || body == verifiedVariantHash) throw new Error("a different original body is required");
            equipView = int(api("Products")["HashID"]);
            equipChanged = false;
            equipError = "";
            originalBodyDetail = "null";
            equipRetries = 0;
            equipPhase = 1;
            shell["CopyToClipboard"]("RSUI-EQUIPCHECK-BUSY-20261012");
            api("Products")["LoadProduct"](body, 1, 0, true);
            status = "RSUI: checking original body can be restored";
        }

        private static function savedBody():int {
            for each (var entry:Array in equipSlots) if (entry[0] == 0) return int(entry[1]);
            return 0;
        }

        private static function restoreEquip():void {
            var garage:Object = api("Garage");
            for each (var entry:Array in equipSlots) {
                var slot:int = int(entry[0]);
                if (slot == 7) continue;
                for (var t:int = 0; t < 2; t++) {
                    if (currentHash(slot, t) != int(entry[t + 1])) garage["EquipProduct"](slot, int(entry[t + 1]), t + 1);
                }
            }
            var teams:Object = api("GarageTeams");
            for (t = 0; t < 2; t++) {
                var saved:Array = equipTeams[t];
                if (int(teams["GetTeamColorID"](t)) != saved[0]) garage["SetTeamColor"](t, saved[0]);
                if (int(teams["GetCustomColorID"](t)) != saved[1]) garage["SetCustomColor"](t, saved[1]);
                if (int(teams["GetTeamFinishHashID"](t)) != saved[2]) garage["SetTeamFinish"](t, saved[2]);
                if (int(teams["GetCustomFinishHashID"](t)) != saved[3]) garage["SetCustomFinish"](t, saved[3]);
            }
        }

        private static function currentHash(slot:int, team:int):int {
            for each (var row:Object in api("GarageProductSlots")["getAllRows"]())
                if (int(row["SlotIndex"]) == slot) return int(row[team == 0 ? "EquippedHashID0" : "EquippedHashID1"]);
            return 0;
        }

        private static function equipRestored():Boolean {
            for each (var entry:Array in equipSlots)
                for (var t:int = 0; t < 2; t++) if (currentHash(int(entry[0]), t) != int(entry[t + 1])) return false;
            var teams:Object = api("GarageTeams");
            for (t = 0; t < 2; t++) {
                var saved:Array = equipTeams[t];
                if (int(teams["GetTeamColorID"](t)) != saved[0] || int(teams["GetCustomColorID"](t)) != saved[1] ||
                    int(teams["GetTeamFinishHashID"](t)) != saved[2] || int(teams["GetCustomFinishHashID"](t)) != saved[3]) return false;
            }
            return true;
        }

        private static function continueEquipCheck(shell:Object):void {
            if (equipPhase == 1) {
                var products:Object = api("Products");
                originalBodyDetail = productDetail();
                if (!Boolean(products["bProductUnlocked"]) || int(products["ProductSlot"]) != 0 ||
                    int(products["HashID"]) != savedBody()) {
                    equipError = "original body must be unlocked and resolve to its saved hash";
                    equipPhase = 4;
                    if (equipView != 0) products["LoadProduct"](equipView, 1, 0, true);
                    return;
                }
                equipPhase = 2;
                api("Garage")["EquipProduct"](0, verifiedVariantHash, 1);
                status = "RSUI: checking native body equip";
                return;
            }
            if (equipPhase == 2) {
                equipChanged = currentHash(0, 0) == verifiedVariantHash;
                equipPhase = 3;
                api("Garage")["EquipProduct"](0, savedBody(), 1);
                status = "RSUI: restoring original loadout";
                return;
            }
            if (equipPhase == 3) {
                restoreEquip();
                equipPhase = 4;
                return;
            }
            var restored:Boolean = equipRestored();
            if (!restored && equipRetries++ < 5) { equipPhase = 3; return; }
            if (equipView != 0) api("Products")["LoadProduct"](equipView, 1, 0, true);
            shell["CopyToClipboard"]('RSUI-SNAPSHOT-RESULT-20261012:{"kind":"equipcheck","changed":' +
                (equipChanged ? "true" : "false") + ',"restored":' + (restored ? "true" : "false") +
                ',"originalBody":' + savedBody() + ',"targetBody":' + verifiedVariantHash +
                ',"originalDetail":' + originalBodyDetail + ',"error":' + quote(equipError) + '}');
            equipPhase = 0;
            status = equipChanged && restored ? "RSUI: native equip confirmed; original loadout restored" : "RSUI: equip check response sent";
        }

        private static function beginColorCheck(shell:Object):void {
            originalBlue = int(api("GarageTeams")["GetTeamColorID"](0));
            originalOrange = int(api("GarageTeams")["GetTeamColorID"](1));
            var colors:Array = api("CarColorsTeam0")["getAllRows"]();
            if (colors == null || colors.length < 2) throw new Error("palette unavailable");
            var found:Boolean = false;
            for each (var row:Object in colors) {
                if (int(row["ColorID"]) != originalBlue) {
                    testBlue = int(row["ColorID"]);
                    found = true;
                    break;
                }
            }
            if (!found) throw new Error("no alternate palette color");
            changed = false;
            restoreAttempts = 0;
            // Establish restoration state before the native setter is invoked.
            phase = "verify";
            shell["CopyToClipboard"]("RSUI-COLORCHECK-BUSY-20261012");
            api("Garage")["SetTeamColor"](0, testBlue);
            status = "RSUI: checking blue palette control";
        }

        private static function continueColorCheck(shell:Object):void {
            var teams:Object = api("GarageTeams");
            if (phase == "verify") {
                changed = int(teams["GetTeamColorID"](0)) == testBlue;
                phase = "restore";
                api("Garage")["SetTeamColor"](0, originalBlue);
                status = "RSUI: restoring original blue color";
                return;
            }
            var restored:Boolean = int(teams["GetTeamColorID"](0)) == originalBlue;
            var orangeUnchanged:Boolean = int(teams["GetTeamColorID"](1)) == originalOrange;
            if ((!restored || !orangeUnchanged) && restoreAttempts++ < 5) {
                if (!restored) api("Garage")["SetTeamColor"](0, originalBlue);
                if (!orangeUnchanged) api("Garage")["SetTeamColor"](1, originalOrange);
                return;
            }
            shell["CopyToClipboard"]('RSUI-SNAPSHOT-RESULT-20261012:{"kind":"colorcheck","changed":' +
                (changed ? "true" : "false") + ',"restored":' + (restored ? "true" : "false") +
                ',"orangeUnchanged":' + (orangeUnchanged ? "true" : "false") +
                ',"originalBlue":' + originalBlue + ',"testBlue":' + testBlue + '}');
            phase = "";
            status = changed && restored && orangeUnchanged ?
                "RSUI: palette control confirmed; original color restored" : "RSUI: palette control check incomplete";
        }
    }

    internal class ProductSnapshotRow {
        public static const FIELDS:Array = ["ProductID","BaseProductID","HashID","ProductSlot","ProductPaintColor","ProductPaintColorName","bProductUnlocked"];
        public var values:Object = {};
        public function ProductSnapshotRow(index:int) {
            var store:Object = getDefinitionByName("projectx.api::DataAPI");
            for each (var field:String in FIELDS) values[field] = store["getValue"]("Products", index, field);
        }
    }
}
