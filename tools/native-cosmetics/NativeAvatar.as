package rocketswap.avatar {
    import flash.utils.Dictionary;
    public class NativeAvatar {
        // Values contain only primitive state, never display objects retaining their keys.
        private static var states:Dictionary = new Dictionary(true);
        public static function apply(avatar:Object, playerId:String, localId:String):void {
            if (avatar == null || avatar.avatarIconLoader == null) return;
            // PlayerVanityLoader inherits ImageLoader but its own timeline has
            // no imageContainer. The static layer owns the actual image loader.
            var loader:Object = avatar.avatarIconLoader;
            if (loader.mcLayerStatic == null) return;
            try {
                var container:Object=loader.mcLayerStatic.imageContainer;
                if (container == null) return;
                var mine:Boolean = playerId != null && playerId.length > 0 &&
                    localId != null && localId.length > 0 && playerId === localId;
                var state:Object = states[avatar];
                if (!mine) {
                    if (state != null) {
                        delete states[avatar];
                        if (loader.mcLayerStatic.image == "gfx_shared.Underglow")
                            loader.mcLayerStatic.image=state.image;
                        loader.mcLayerStatic.visible=state.staticVisible;
                        loader.mcLayerPaint.visible=state.paint;
                        loader.mcLayerCustomTint.visible=state.tint;
                        loader.mcContainer.visible=state.container;
                        if(loader.mcDefault != null) loader.mcDefault.visible=state.defaultVisible;
                        loader.visible=state.loader;
                        if(avatar.tintedAvatarIcons != null)
                            avatar.tintedAvatarIcons.visible=!loader.visible || !loader.getbShowingVanityObject();
                    }
                    return;
                }
                if (state == null) {
                    states[avatar]={image:loader.mcLayerStatic.image,staticVisible:loader.mcLayerStatic.visible,
                        paint:loader.mcLayerPaint.visible,tint:loader.mcLayerCustomTint.visible,
                        container:loader.mcContainer.visible,loader:loader.visible,
                        defaultVisible:loader.mcDefault != null && loader.mcDefault.visible};
                }
                // Use the game's own cached GPU texture path. This loader
                // ignores unchanged image URLs and owns sizing/completion.
                if (loader.mcLayerStatic.image != "gfx_shared.Underglow")
                    loader.mcLayerStatic.image = "gfx_shared.Underglow";
                loader.mcLayerStatic.visible = true;
                loader.mcLayerPaint.visible = false;
                loader.mcLayerCustomTint.visible = false;
                loader.mcContainer.visible = false;
                if (loader.mcDefault != null) loader.mcDefault.visible = false;
                loader.visible = true;
                if (avatar.tintedAvatarIcons != null) avatar.tintedAvatarIcons.visible = false;
                if (avatar.loadingIcon != null) avatar.loadingIcon.visible = false;
            } catch (error:Error) {
                trace("RocketSwap native avatar: " + error.message);
            }
        }
    }
}
