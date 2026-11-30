package rocketswap.underglow {
    import flash.display.DisplayObject;
    import flash.display.DisplayObjectContainer;
    import flash.display.Sprite;
    import flash.events.Event;
    import flash.events.MouseEvent;
    import flash.net.SharedObject;
    import flash.text.TextField;
    import flash.text.TextFormat;
    import flash.utils.Dictionary;
    import flash.utils.getDefinitionByName;

    public final class NativeUnderGlow extends Sprite {
        private static var panels:Dictionary = new Dictionary(true);
        private static const OFF:int = -16777217;
        private var garage:Object;
        private var colors:Array = [0x00e5a8, 0xff0000];
        private var enabled:Array = [false, false];
        private var pickers:Array = [];
        private var teamBoxes:Array = [];
        private var modeButtons:Array = [];
        private var hidden:Array = [];
        private var details:DisplayObject;
        private var detailsVisible:Boolean;
        private var saved:SharedObject;
        private var selectedTeam:int = 0;
        private var updating:Boolean = false;
        private var registered:Boolean = false;

        public static function sync(menu:Object, slot:String, container:DisplayObjectContainer,
                                    filters:Object, productDetails:DisplayObject):void {
            try {
                var panel:NativeUnderGlow = panels[menu];
                if(panel) panel.restore();
                if(slot.toUpperCase() != "UNDERGLOW") return;
                if(!panel) {
                    panel = new NativeUnderGlow();
                    panels[menu] = panel;
                }
                panel.hideContents(container,productDetails);
                filters.setFiltersDisabled();
                filters.setProductListView(null);
                container.addChild(panel);
                panel.enter();
                trace("RSUG: native team editor shown");
            } catch(error:Error) {
                trace("RSUG: editor error " + error.message);
            }
        }

        public function NativeUnderGlow() {
            garage = getDefinitionByName("tagame.api.Garage") as Class;
            try {
                saved = SharedObject.getLocal("RocketSwapUnderglow");
                for(var team:int=0;team<2;team++) {
                    if(saved.data["color"+team] !== undefined) colors[team] = uint(saved.data["color"+team]) & 0xffffff;
                    enabled[team] = saved.data["enabled"+team] === true;
                }
            } catch(error:Error) { trace("RSUG: settings use current-session storage"); }
            graphics.beginFill(0x102139,0.8);
            graphics.drawRect(211,0,209,490);
            graphics.endFill();
            makeTeam(0,0,"BLUE TEAM",0x4cbaff);
            makeTeam(1,105,"ORANGE TEAM",0xffb36e);
            makeMode(0,6,"OFF");
            makeMode(1,40,"POINT LIGHT");
        }

        private function label(parent:DisplayObjectContainer,text:String,x:Number,y:Number,
                               width:Number,size:Number,color:uint):TextField {
            var field:TextField = new TextField();
            field.defaultTextFormat = new TextFormat("$NormalFont",size,color);
            field.text = text;
            field.x=x;field.y=y;field.width=width;field.height=size+10;
            field.selectable=false;field.mouseEnabled=false;
            parent.addChild(field);
            return field;
        }

        private function makeTeam(team:int,yPos:Number,title:String,tint:uint):void {
            var box:Sprite = new Sprite();
            box.y=yPos;
            addChild(box);teamBoxes[team]=box;
            label(box,title,8,6,195,17,tint);
            label(box,"PRIMARY",20,46,72,12,0x8893a8);
            var pickerClass:Class = getDefinitionByName("ColorPickerMovie") as Class;
            var providerClass:Class = getDefinitionByName("scaleform.clik.data.DataProvider") as Class;
            var paletteAPI:Object = getDefinitionByName("tagame.api.CarColorsCarCustom");
            var palette:Array = [colors[team]];
            for(var i:int=0;i<int(paletteAPI.getRowCount());i++) palette.push(uint(paletteAPI.GetValue(i)));
            var picker:Object = new pickerClass();
            picker.x=94;picker.y=45;picker.width=101;picker.height=28;
            picker.dataProvider = new providerClass(palette);
            picker.menuColumnCount=10;
            picker.selectedIndex=0;
            box.addChild(picker as DisplayObject);pickers[team]=picker;
            var changed:Function = function(event:Event):void {
                if(updating) return;
                colors[team]=uint(picker.getSelectedColor()) & 0xffffff;
                selectTeam(team);
                apply();save();
            };
            picker.addEventListener("indexChange",changed);
            picker.addEventListener("itemClick",changed);
            box.addEventListener(MouseEvent.MOUSE_DOWN,function(event:MouseEvent):void { selectTeam(team); });
        }

        private function makeMode(mode:int,yPos:Number,title:String):void {
            var button:Sprite = new Sprite();
            button.x=219;button.y=yPos;button.buttonMode=true;
            addChild(button);modeButtons[mode]=button;
            label(button,title,9,3,166,15,0xffffff);
            button.addEventListener(MouseEvent.CLICK,function(event:MouseEvent):void {
                enabled[selectedTeam]=mode==1;
                apply();save();draw();
            });
        }

        private function draw():void {
            for(var i:int=0;i<2;i++) {
                var box:Sprite=teamBoxes[i];
                box.graphics.clear();
                box.graphics.lineStyle(1,i==selectedTeam ? 0x7bbed5 : 0x3a5476,0.8);
                box.graphics.beginFill(0x142b4b,0.85);
                box.graphics.drawRoundRect(0,0,204,94,5,5);box.graphics.endFill();
                var button:Sprite=modeButtons[i];
                var chosen:Boolean=Boolean(enabled[selectedTeam]) == (i==1);
                button.graphics.clear();
                button.graphics.lineStyle(1,0x7fbed4,0.8);
                button.graphics.beginFill(chosen ? 0x336886 : 0x21435c,0.95);
                button.graphics.moveTo(4,0);button.graphics.lineTo(192,0);
                button.graphics.lineTo(188,29);button.graphics.lineTo(0,29);
                button.graphics.lineTo(4,0);button.graphics.endFill();
                if(chosen) {
                    button.graphics.lineStyle(3,0xd7ffff,1);
                    button.graphics.moveTo(174,14);button.graphics.lineTo(179,19);button.graphics.lineTo(187,9);
                }
            }
        }

        private function selectTeam(team:int):void {
            if(updating) return;
            selectedTeam=team;
            if(int(garage.PreviewTeam)!=team) garage.SetPreviewTeam(team);
            draw();
        }

        private function apply():void {
            var command:int = enabled[selectedTeam] ? -int(uint(colors[selectedTeam])+1) : OFF;
            garage.SetPreviewCustomColor(command);
            trace("RSUG: team="+selectedTeam+" mode="+(enabled[selectedTeam] ? "point" : "off"));
        }

        private function enter():void {
            selectedTeam=int(garage.PreviewTeam)==1 ? 1 : 0;
            var previous:int=selectedTeam;
            updating=true;
            for(var i:int=0;i<2;i++) {
                selectedTeam=i;garage.SetPreviewTeam(i);apply();
            }
            selectedTeam=previous;garage.SetPreviewTeam(previous);apply();
            updating=false;
            if(!registered) {
                garage.registerOnPreviewTeamChanged(teamChanged);
                registered=true;
            }
            draw();
        }

        private function teamChanged():void {
            if(updating) return;
            selectedTeam=int(garage.PreviewTeam)==1 ? 1 : 0;
            apply();draw();
        }

        private function save():void {
            if(!saved) return;
            try {
                for(var i:int=0;i<2;i++) {
                    saved.data["color"+i]=colors[i];
                    saved.data["enabled"+i]=enabled[i];
                }
                saved.flush();
            } catch(error:Error) { trace("RSUG: settings flush failed"); }
        }

        private function hideContents(container:DisplayObjectContainer,productDetails:DisplayObject):void {
            hidden=[];
            for(var i:int=0;i<container.numChildren;i++) {
                var child:DisplayObject=container.getChildAt(i);
                if(child==this) continue;
                hidden.push({child:child,visible:child.visible});child.visible=false;
            }
            details=productDetails;detailsVisible=details.visible;details.visible=false;
        }

        private function restore():void {
            if(registered) { garage.unregisterCallback(teamChanged);registered=false; }
            for each(var item:Object in hidden) item.child.visible=item.visible;
            hidden=[];
            if(details) details.visible=detailsVisible;
            if(parent) parent.removeChild(this);
        }
    }
}
