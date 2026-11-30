package rocketswap.underglow {
    import flash.display.DisplayObject;
    import flash.display.DisplayObjectContainer;
    import flash.display.Shape;
    import flash.events.Event;
    import flash.events.KeyboardEvent;
    import flash.events.MouseEvent;
    import flash.geom.Rectangle;
    import flash.utils.Dictionary;
    import flash.utils.getDefinitionByName;

    public final class NativeUnderGlowStock {
        private static var panels:Dictionary = new Dictionary(true);
        private static var views:Dictionary = new Dictionary(true);
        private static var icons:Dictionary = new Dictionary(true);
        private static const OFF:int = -16777217;
        private var garage:Object;
        private var view:Object;
        private var colors:Array = [0x00e5a8,0xff0000];
        private var enabled:Array = [false,false];
        private var selectors:Array = [];
        private var modeRows:Array = [];
        private var modeChecks:Array = [];
        private var modePanel:Object;
        private var modeTeam:int = -1;
        private var filterView:Object;
        private var listeners:Array = [];
        private var hidden:Array = [];
        private var details:DisplayObject;
        private var detailsVisible:Boolean;
        private var saved:Object;
        private const storagePrefix:String="RocketSwap.Underglow.v1.";
        private var configuring:Boolean = false;
        private var initialized:Boolean = false;
        private var registered:Boolean = false;
        private var blueHeight:Number;
        private var orangeY:Number;
        private var originalOrangePositions:Object = {};

        public static function sync(menu:Object,slot:String,container:DisplayObjectContainer,
                                    filters:Object,productDetails:DisplayObject):Object {
            try {
                decorateTree(filters as DisplayObjectContainer);
                var panel:NativeUnderGlowStock=panels[menu];
                if(panel) panel.restore();
                if(slot.toUpperCase()!="UNDERGLOW") return null;
                if(!panel) { panel=new NativeUnderGlowStock();panels[menu]=panel; }
                panel.show(container,filters,productDetails);
                return int(panel.garage.PreviewTeam)==1 ? panel.view.orangePrimaryColorPicker : panel.view.bluePrimaryColorPicker;
            } catch(error:Error) { trace("RSUG: stock editor error "+error.message); }
            return null;
        }

        public static function paintAdded(nativeView:Object):Boolean {
            var panel:NativeUnderGlowStock=views[nativeView];
            if(!panel) return false;
            panel.configure();
            return true;
        }

        public static function paintRemoved(nativeView:Object):Boolean {
            return views[nativeView]!=null;
        }

        public static function paintConfig(nativeView:Object):void {
            var panel:NativeUnderGlowStock=views[nativeView];
            if(panel) panel.configure();
        }

        public function NativeUnderGlowStock() {
            garage=getDefinitionByName("tagame.api.Garage");
            try {
                saved=getDefinitionByName("tagame.api.SaveData");
                for(var team:int=0;team<2;team++) {
                    if(saved.HasGlobalValue(storagePrefix+"color"+team))
                        colors[team]=uint(saved.GetGlobalValue(storagePrefix+"color"+team)) & 0xffffff;
                    enabled[team]=saved.GetGlobalValue(storagePrefix+"enabled"+team)=="1";
                }
            } catch(error:Error) { saved=null; }
            var viewClass:Class=getDefinitionByName("PaintListViewMovie") as Class;
            view=new viewClass();
            views[view]=this;
        }

        private function show(container:DisplayObjectContainer,filters:Object,productDetails:DisplayObject):void {
            for(var i:int=0;i<container.numChildren;i++) {
                var child:DisplayObject=container.getChildAt(i);
                hidden.push({child:child,visible:child.visible});child.visible=false;
            }
            details=productDetails;detailsVisible=details.visible;details.visible=false;
            filterView=filters;
            filters.setFiltersDisabled();filters.setProductListView(null);
            filters.tfCollectionProgress.htmlText="2 <font color='#7BFCFF'>COLLECTED</font>";
            container.addChild(view as DisplayObject);
            view.addEventListener(Event.ENTER_FRAME,updateCount);
            configure();
            if(!registered) { garage.registerOnPreviewTeamChanged(teamChanged);registered=true; }
            var previous:int=int(garage.PreviewTeam)==1 ? 1 : 0;
            configuring=true;
            for(i=0;i<2;i++) { garage.SetPreviewTeam(i);apply(i); }
            garage.SetPreviewTeam(previous);apply(previous);
            configuring=false;
        }

        private function configure():void {
            if(configuring) return;
            configuring=true;
            if(!initialized) {
                blueHeight=view.blueBg.height;
                orangeY=view.orangeBg.y;
                for each(var name:String in ["orangeBg","orangeTeamLabelTextField","orangePrimaryLabelTextField",
                    "orangePrimaryColorPicker","orangePrimaryFinishButton"])
                    originalOrangePositions[name]=Number(view[name].y);
                makePicker(0,view.bluePrimaryColorPicker);
                makePicker(1,view.orangePrimaryColorPicker);
                makeSelector(0,view.bluePrimaryFinishButton);
                makeSelector(1,view.orangePrimaryFinishButton);
                makeModePanel();
                initialized=true;
            }
            // Retain the shipped backgrounds, fonts, masks and control skins.
            // Remove only the paint-specific accent/finish inventory controls.
            for each(name in ["blueAccentColorPicker","orangeAccentColorPicker","blueAccentFinishButton",
                "orangeAccentFinishButton","blueAccentLabelTextField","orangeAccentLabelTextField",
                "newPaintIcon0","newPaintIcon1","newPaintIcon2","newPaintIcon3",
                "paintFinishSelectionMask"])
                if(view[name]) view[name].visible=false;
            view.bluePrimaryLabelTextField.text="PRIMARY";
            view.orangePrimaryLabelTextField.text="PRIMARY";
            var shrink:Number=Number(view.blueAccentColorPicker.y)-Number(view.bluePrimaryColorPicker.y);
            if(shrink<20 || shrink>90) shrink=40;
            view.blueBg.height=blueHeight-shrink;
            view.orangeBg.height=blueHeight-shrink;
            for(name in originalOrangePositions) view[name].y=Number(originalOrangePositions[name])-shrink;
            selectors[0].x=view.bluePrimaryFinishButton.x;selectors[0].y=view.bluePrimaryFinishButton.y;
            selectors[1].x=view.orangePrimaryFinishButton.x;selectors[1].y=view.orangePrimaryFinishButton.y;
            selectors[0].visible=selectors[1].visible=true;
            configuring=false;
        }

        private function makePicker(team:int,picker:Object):void {
            var api:Object=getDefinitionByName("tagame.api.CarColorsTeam"+team);
            var provider:Class=getDefinitionByName("scaleform.clik.data.DataProvider") as Class;
            var palette:Array=[];var columns:int=1;var selected:int=0;var best:Number=Number.MAX_VALUE;
            for(var i:int=0;i<int(api.getRowCount());i++) {
                var color:uint=uint(api.GetValue(i)) & 0xffffff;palette.push(color);
                columns=Math.max(columns,int(api.GetX(i))+1);
                var dr:int=int(color>>16)-int(uint(colors[team])>>16);
                var dg:int=int((color>>8)&255)-int((uint(colors[team])>>8)&255);
                var db:int=int(color&255)-int(uint(colors[team])&255);
                var distance:Number=dr*dr+dg*dg+db*db;
                if(distance<best) { best=distance;selected=i; }
            }
            colors[team]=palette[selected];
            picker.dataProvider=new provider(palette);
            picker.menuColumnCount=columns;
            picker.selectedIndex=selected;
            var changed:Function=function(event:Event):void {
                if(configuring) return;
                colors[team]=uint(picker.getSelectedColor()) & 0xffffff;
                garage.SetPreviewTeam(team);apply(team);save();
            };
            var preview:Function=function(event:Event):void {
                if(configuring) return;
                var item:Object=event;
                if(int(item.index)<0 || item.itemData==null) return;
                garage.SetPreviewTeam(team);
                garage.SetPreviewCustomColor(enabled[team] ? -int((uint(item.itemData)&0xffffff)+1) : OFF);
            };
            var reset:Function=function(event:Event):void {
                if(!configuring) { garage.SetPreviewTeam(team);apply(team); }
            };
            picker.addEventListener("itemClick",changed);
            picker.addEventListener("itemRollOver",preview);
            picker.addEventListener("listIndexChange",preview);
            picker.addEventListener("itemRollOut",reset);
            picker.addEventListener(Event.CLOSE,reset);
            listeners.push({control:picker,event:"itemClick",listener:changed});
        }

        private function makeSelector(team:int,button:Object):void {
            selectors[team]=button;
            button.label=enabled[team] ? "POINT LIGHT" : "OFF";
            button.addEventListener("buttonClick",function(event:Event):void {
                openModes(team);
            });
        }

        private function makeModePanel():void {
            modePanel=view.paintFinishSelectionView;
            // Keep the game's full-height panel artwork, mask and fonts. Its
            // product list is replaced by two native finish-button instances.
            modePanel.finishList.visible=false;
            modePanel.mcScrollBar.visible=false;
            modePanel.collectedCountTextField.htmlText="2 / 2 <font color='#7BFCFF'>COLLECTED</font>";
            var itemClass:Class=getDefinitionByName("PaintFinishItemRendererMovie") as Class;
            for(var i:int=0;i<2;i++) {
                // Reuse the timeline's initialized native accent buttons;
                // constructing their imported class loses authored sizing.
                var row:Object=i==0 ? view.blueAccentFinishButton : view.orangeAccentFinishButton;
                row.x=modePanel.finishList.x;
                row.y=modePanel.finishList.y+i*38;
                row.autoSize="none";
                row.label=i==0 ? "OFF" : "POINT LIGHT";
                row.toggle=true;row.allowDeselect=false;
                modePanel.addChild(row as DisplayObject);modeRows.push(row);
                row.validateNow();
                row.validateNow();
                var donor:Object=new itemClass();
                var check:Object=donor.equippedIcon;
                check.width=36;check.height=36;
                var checkBounds:Rectangle=check.getBounds(check);
                check.x=row.x+Number(view.bluePrimaryFinishButton.width)-42-checkBounds.x*check.scaleX;
                check.y=row.y+(Number(view.bluePrimaryFinishButton.height)-36)/2-checkBounds.y*check.scaleY;
                check.mouseEnabled=false;
                modePanel.addChild(check);modeChecks.push(check);
                bindMode(i,row);
            }
            modePanel.visible=false;modePanel.alpha=1;
        }

        private function bindMode(index:int,row:Object):void {
            row.addEventListener("buttonClick",function(event:Event):void {
                if(modeTeam<0) return;
                enabled[modeTeam]=index==1;
                selectors[modeTeam].label=index==1 ? "POINT LIGHT" : "OFF";
                garage.SetPreviewTeam(modeTeam);apply(modeTeam);save();closeModes();
            });
        }

        private function openModes(team:int):void {
            modeTeam=team;
            garage.SetPreviewTeam(team);apply(team);
            modePanel.x=view.paintFinishSelectionMask.x;
            modePanel.visible=true;modePanel.alpha=1;
            modePanel.mouseEnabled=modePanel.mouseChildren=true;
            modePanel.finishList.visible=false;modePanel.mcScrollBar.visible=false;
            for(var i:int=0;i<2;i++) {
                modeRows[i].visible=true;
                modeRows[i].selected=(enabled[team] ? 1 : 0)==i;
                modeChecks[i].visible=(enabled[team] ? 1 : 0)==i;
            }
            view.setChildIndex(modePanel,view.numChildren-1);
            view.stage.addEventListener(KeyboardEvent.KEY_DOWN,modeKey,true,100);
            view.stage.addEventListener(KeyboardEvent.KEY_UP,modeKey,true,100);
        }

        private function modeKey(event:KeyboardEvent):void {
            if(modeTeam>=0 && event.keyCode==27) {
                if(event.type==KeyboardEvent.KEY_UP) closeModes();
                event.stopImmediatePropagation();event.preventDefault();
            }
        }

        private function closeModes():void {
            if(view.stage) view.stage.removeEventListener(KeyboardEvent.KEY_DOWN,modeKey,true);
            if(view.stage) view.stage.removeEventListener(KeyboardEvent.KEY_UP,modeKey,true);
            if(modePanel) modePanel.visible=false;
            modeTeam=-1;
        }

        public static function decorateSlot(button:Object):void {
            var row:Object=button.getData();
            var loader:Object=button.imageLoader;
            var record:Object=icons[button];
            if(!record && (!row || String(row.SlotName).toUpperCase()!="UNDERGLOW")) return;
            if(!record) {
                record={ring:new Shape(),scaleY:1,scaleX:1,imageX:0,slot:null,active:false};
                icons[button]=record;loader.addChild(record.ring);
                loader.addEventListener(Event.COMPLETE,function(event:Event):void { drawSlotIcon(button); });
                button.addEventListener(Event.ENTER_FRAME,function(event:Event):void {
                    var data:Object=button.getData();
                    if(String(data ? data.SlotName : "")!=record.slot) drawSlotIcon(button);
                });
            }
            drawSlotIcon(button);
        }

        private static function drawSlotIcon(button:Object):void {
            var row:Object=button.getData();
            var record:Object=icons[button];var loader:Object=button.imageLoader;
            record.slot=String(row ? row.SlotName : "");
            var ring:Shape=record.ring;
            ring.visible=row && String(row.SlotName).toUpperCase()=="UNDERGLOW";
            if(!ring.visible) {
                if(record.active) {
                    loader.imageContainer.scaleY=record.scaleY;
                    loader.imageContainer.scaleX=record.scaleX;
                    loader.imageContainer.x=record.imageX;
                }
                record.active=false;
                return;
            }
            if(record.active) {
                    loader.imageContainer.scaleY=record.scaleY;
                    loader.imageContainer.scaleX=record.scaleX;
                    loader.imageContainer.x=record.imageX;
                }
            // ImageLoader sizes its bitmap asynchronously; use the completed
            // image bounds and inherit the native selected/hover icon tint.
            var bounds:Rectangle=loader.imageContainer.getBounds(loader);
            var w:Number=bounds.width;var h:Number=bounds.height;
            if(w<8 || h<8) return;
            if(!record.active) {
                record.scaleY=loader.imageContainer.scaleY;
                record.scaleX=loader.imageContainer.scaleX;
                record.imageX=loader.imageContainer.x;
            }
            ring.graphics.clear();
            ring.graphics.lineStyle(Math.max(1,w*0.025),0xffffff,1);
            ring.graphics.drawEllipse(bounds.x+w*0.14,bounds.y+h*0.82,w*0.72,h*0.12);
            ring.graphics.drawEllipse(bounds.x+w*0.25,bounds.y+h*0.85,w*0.50,h*0.06);
            loader.imageContainer.scaleY=Number(record.scaleY)*0.80;
            loader.imageContainer.scaleX=Number(record.scaleX)*0.80;
            loader.imageContainer.x=Number(record.imageX)+(bounds.x-Number(record.imageX))*0.20+w*0.10;
            record.active=true;
        }

        private static function decorateTree(container:DisplayObjectContainer):void {
            if(!container) return;
            for(var i:int=0;i<container.numChildren;i++) {
                var child:Object=container.getChildAt(i);
                if("getData" in child && "imageLoader" in child && child.imageLoader)
                    decorateSlot(child);
                else if(child is DisplayObjectContainer)
                    decorateTree(child as DisplayObjectContainer);
            }
        }

        private function updateCount(event:Event):void {
            if(filterView && filterView.tfCollectionProgress.text!="2 COLLECTED")
                filterView.tfCollectionProgress.htmlText="2 <font color='#7BFCFF'>COLLECTED</font>";
        }

        private function apply(team:int):void {
            garage.SetPreviewCustomColor(enabled[team] ? -int(uint(colors[team])+1) : OFF);
        }

        private function teamChanged():void {
            if(!configuring) apply(int(garage.PreviewTeam)==1 ? 1 : 0);
        }

        private function save():void {
            if(!saved) return;
            try {
                for(var i:int=0;i<2;i++) {
                    saved.SaveGlobalValue(storagePrefix+"color"+i,String(uint(colors[i])));
                    saved.SaveGlobalValue(storagePrefix+"enabled"+i,enabled[i] ? "1" : "0");
                }
            } catch(error:Error) { }
        }

        private function restore():void {
            if(registered) apply(int(garage.PreviewTeam)==1 ? 1 : 0);
            closeModes();
            view.removeEventListener(Event.ENTER_FRAME,updateCount);
            filterView=null;
            if(registered) { garage.unregisterCallback(teamChanged);registered=false; }
            if(view.parent) view.parent.removeChild(view as DisplayObject);
            for each(var item:Object in hidden) item.child.visible=item.visible;
            hidden=[];
            if(details) details.visible=detailsVisible;
        }
    }
}
