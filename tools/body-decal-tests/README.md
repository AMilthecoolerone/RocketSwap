# SkinID 0 custom material route

The current Apply path delegates to no_decal_slot.py. SkinID remains 0.
It changes default skeletal-mesh material slots while preserving every original
texture/material object and ProductAsset_Body_TA.SkinParameters. The canonical
BodyMasks and Diffuse bindings inherited by universal decals stay original.
Preserving TFC bytes alone was insufficient: changing those canonical objects
still changed the inherited body template.

Diffuse packs get private textures and copies of the stock material instances.
Their private paint mask is neutral; the canonical mask is untouched. Named
shader packs such as Cloud9/Shinjuku retain their mask RGBA channels and original
cooked shader/material exports in a private package. The body imports that
material using existing empty table slots, without embedding a foreign shader
graph or shifting existing mesh bulk data. A scoped startup preload entry is
added and removed with hash-checked recovery. Original named decals and shared
cache files are never edited.

Unknown field mappings, incompatible cars and unsupported serialized layouts
fail instead of interpreting a shader mask as diffuse color artwork.

tools/custom-texture-runtime/test_no_decal_slot.py tests Ken, Marlboro and
Cloud9 on copies. With --helper=<RocketSwap.Textures.exe> it also runs the
protected bridge and frozen Python helper. Checks cover canonical object bytes,
inherited SkinParameters, default mesh binding, compatible shader bytes, exact
mask RGB/alpha, private file cleanup, preload removal and exact body restoration.
Installed packages are read-only; fixtures stay under workspace/build.

Program.cs/release-check.ps1 document the obsolete direct body texture route.
ApplyDecal now rejects BodyTextureMode for that route. Those tests cannot prove
that changing the shared body template is safe. inspect-shared-textures.py is
a read-only cache-alias diagnostic.

In-game rendering remains a separate verification step. Structural tests do
not confirm the renderer or external material loading.
