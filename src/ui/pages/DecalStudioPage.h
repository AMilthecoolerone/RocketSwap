// Native 3D Decal Studio page for RocketSwap.
//
// Lets creators paint and stamp decals directly on extracted Rocket League
// glTF vehicle meshes via an offscreen Direct3D 11 viewport or on the synced
// 2D UV map, then save packs into Custom Textures or export ZIP/PNG files.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "backend/DecalStudio.h"
#include "backend/GltfMesh.h"
#include "ui/decal/D3D11CarViewport.h"
#include "ui/pages/Page.h"

namespace rs::ui {

class DecalStudioPage final : public IPage {
public:
    ~DecalStudioPage() override;
    void Draw(const ImRect& content, PageContext& context) override;

private:
    enum class Tool {
        Camera = 0,
        Brush = 1,
        Eraser = 2,
        Fill = 3,
        Sticker = 4,
        Eyedropper = 5,
    };

    // An imported picture. Image layers keep the source and its transform, so
    // they stay movable and restylable; their pixels are re-rendered from this.
    struct ImageSource {
        std::shared_ptr<const backend::RgbaImage> image;
        std::string file;
        float u = 0.5f;
        float v = 0.5f;
        float scale = 0.25f;  // longer side as a fraction of the texture
        float angleDeg = 0.0f;
        bool flipX = false;
        bool flipY = false;
        float tint[3]{1.0f, 1.0f, 1.0f};
        float tintAmount = 0.0f;
    };

    struct PaintLayer {
        bool isImage = false;
        ImageSource image;
        std::string name;
        bool visible = true;
        float opacity = 1.0f;
        int blendMode = 0;  // 0=Normal, 1=Multiply, 2=Screen, 3=Overlay
        std::vector<uint8_t> pixels;  // RGBA, texSize_ * texSize_ * 4
    };

    struct UndoEntry {
        enum class Kind { Pixels, AddLayer, RemoveLayer, ImageEdit };
        Kind kind = Kind::Pixels;
        int layerIndex = 0;
        int minX = 0;
        int minY = 0;
        int maxX = 0;
        int maxY = 0;
        std::vector<uint8_t> beforePixels;
        std::vector<uint8_t> afterPixels;
        PaintLayer removedLayer;
        int prevActiveLayer = 0;
        int nextActiveLayer = 0;
        ImageSource imageBefore;
        ImageSource imageAfter;
        double time = 0.0;
    };

    struct LoadedCarBundle {
        bool success = false;
        bool invalidTargetSkin = false;
        bool hasValidSkins = false;
        int filteredBodyId = 0;
        std::vector<int> validSkinIds;
        std::string error;
        backend::PreparedCarAssets assets;
        backend::GltfModel bodyModel;
        backend::GltfModel wheelModel;
        bool hasWheelModel = false;
        backend::RgbaImage bodyTex;
        backend::RgbaImage chassisTex;
        backend::RgbaImage maskTex;
        backend::RgbaImage wheelTex;
        backend::RgbaImage decalTex;
    };

    struct ActionResult {
        bool success = false;
        bool isExportZip = false;
        bool isExportPng = false;
        bool isSaveLibrary = false;
        std::string title;
        std::string detail;
    };

    void EnsureInitialized(const PageContext& context);
    void PollAsyncTasks(const PageContext& context);
    void HandleKeyboardShortcuts();

    void RefreshCatalog(const PageContext& context);
    void RebuildCarDropdownLists();
    void SelectCarByName(const std::string& name, const PageContext& context);
    void StartLoadCar(const PageContext& context);
    void StartDownloadUModel(const PageContext& context);
    void ApplyLoadedBundle(LoadedCarBundle&& bundle, const PageContext& context);

    void InitDefaultLayers(int newSize);
    void ResizeCanvas(int newSize, const PageContext& context);
    void RebuildBaseAndComposite(const PageContext& context);
    void RebuildBaseBuffer();
    void CompositeRect(int minX, int minY, int maxX, int maxY);
    void UploadDirtyComposite(const PageContext& context, int minX, int minY, int maxX, int maxY);

    void AddLayer();
    void ClearActiveLayer(const PageContext& context);
    void DeleteActiveLayer(const PageContext& context);
    void StampUvGuideLayer(const PageContext& context);
    void Undo(const PageContext& context);
    void Redo(const PageContext& context);
    void PushUndo(UndoEntry&& entry);

    void BeginStroke();
    void CommitStroke();
    void StampBrushAtUv(float u, float v, int& ioDirtyMinX, int& ioDirtyMinY,
                        int& ioDirtyMaxX, int& ioDirtyMaxY);
    void DabCircle(int layerIdx, float cx, float cy, float radiusPx,
                   uint8_t cr, uint8_t cg, uint8_t cb, float hardness, float opacity, bool erase);
    void FloodFillAtUv(float u, float v, const PageContext& context);
    void PickColorAtUv(float u, float v);

    // Image layers
    void ImportImage();
    void ReplaceActiveImage(const PageContext& context);
    void CreateImageLayer(float u, float v, const PageContext& context);
    void DuplicateActiveLayer(const PageContext& context);
    void RenderImageLayer(int index);
    void RefreshImageLayer(int index, const PageContext& context);
    void EditImageLayer(int index, const std::function<void(ImageSource&)>& edit, const PageContext& context);
    int HitImageLayer(float u, float v) const;
    bool ActiveIsImage() const;
    void ImagePress(float u, float v, const PageContext& context);
    void ImageDrag(float u, float v, const PageContext& context);
    bool PrepareLayerForPaint(bool erase);

    // Shared pointer routing for the 3D view and the UV map.
    void ToolPress(float u, float v, bool fromUv, const PageContext& context);
    void StartSaveToLibrary(const PageContext& context);
    void StartExportZip(const PageContext& context);
    void StartExportPng();

    void DrawHeader(ImRect& area, const PageContext& context);
    void DrawToolRail(const ImRect& bounds, const PageContext& context);
    void DrawViewportPanel(const ImRect& bounds, const PageContext& context);
    void Draw3DView(const ImRect& bounds, const PageContext& context);
    void DrawUvView(const ImRect& bounds, const PageContext& context);
    void DrawInspector(const ImRect& bounds, const PageContext& context);
    void DrawToolSection(ImRect& area, float width, const PageContext& context);
    void DrawImageSection(ImRect& area, float width, const PageContext& context);
    void DrawLayersSection(ImRect& area, float width, const PageContext& context);
    void DrawPaintSection(ImRect& area, float width, const PageContext& context);
    void DrawExportSection(ImRect& area, float width, const PageContext& context);

    // Catalog & extraction state
    bool initialized_ = false;
    std::string cachedInstallPath_;
    std::filesystem::path umodelExe_;
    std::vector<backend::StudioCar> allCars_;
    std::vector<int> orderedCarIndices_;
    std::vector<std::string> carDropdownLabels_;
    int selectedCarOrderIdx_ = 0;
    std::vector<std::string> skinDropdownLabels_;
    int selectedSkinIdx_ = 0;
    std::vector<int> filteredCarBodyIds_;
    std::string catalogError_;

    // Loaded car textures (resized to texSize_ x texSize_)
    bool hasLoadedCar_ = false;
    int activeBodyId_ = 0;
    std::string activeCarName_;
    std::string loadWarning_;
    std::string lastLoadError_;
    backend::RgbaImage bodyTex_;
    backend::RgbaImage chassisTex_;
    backend::RgbaImage maskTex_;
    backend::RgbaImage wheelTex_;
    backend::RgbaImage decalTex_;
    bool decalIsDiffuse_ = false;

    // Composited paint buffer
    int texSize_ = 1024;
    int resolutionIndex_ = 0;  // 0=1024, 1=2048
    backend::RgbaImage baseBuffer_;
    backend::RgbaImage compositeBuffer_;
    std::vector<PaintLayer> layers_;
    int activeLayer_ = 0;
    std::vector<UndoEntry> undoStack_;
    std::vector<UndoEntry> redoStack_;

    // Active stroke state
    bool strokeActive_ = false;
    int strokeLayer_ = 0;
    std::vector<uint8_t> strokeBeforeFull_;
    std::vector<uint8_t> strokeCoverage_;
    int strokeMinX_ = 0;
    int strokeMinY_ = 0;
    int strokeMaxX_ = 0;
    int strokeMaxY_ = 0;
    bool hasLastStrokeUv_ = false;
    float lastStrokeU_ = 0.0f;
    float lastStrokeV_ = 0.0f;
    bool painting3D_ = false;
    bool painting2D_ = false;
    bool orbiting_ = false;
    int orbitButton_ = -1;

    // Viewport camera & display toggles
    D3D11CarViewport viewport_;
    float yaw_ = 0.65f;
    float pitch_ = 0.28f;
    float distance_ = 3.15f;
    bool showWheels_ = true;
    bool showGrid_ = true;
    bool autoRotate_ = false;
    bool showUvWireframe_ = true;

    // Hover feedback
    bool hoveredUvValid_ = false;
    float hoveredU_ = 0.5f;
    float hoveredV_ = 0.5f;

    // Tools & material settings
    Tool tool_ = Tool::Brush;
    int colorTarget_ = 0;  // 0=Primary, 1=Secondary, 2=Brush
    float primaryColor_[3]{0.16f, 0.44f, 0.94f};
    float secondaryColor_[3]{0.95f, 0.96f, 0.98f};
    float brushColor_[3]{0.98f, 0.28f, 0.36f};
    int finishPreset_ = 0;  // 0=Glossy, 1=Matte, 2=Metallic, 3=Anodized, 4=Carbon, 5=Custom
    float roughness_ = 0.22f;
    float metalness_ = 0.12f;
    float brushSizePx_ = 34.0f;
    float brushHardness_ = 0.72f;
    float brushOpacity_ = 1.0f;
    bool maskToBody_ = true;

    // Image tool
    std::shared_ptr<const backend::RgbaImage> pendingImage_;  // imported, waiting for a click
    std::string pendingImageName_;
    bool imageDragging_ = false;
    float dragOffU_ = 0.0f;
    float dragOffV_ = 0.0f;

    // Layout
    int viewMode_ = 0;  // 0 = 3D, 1 = UV map, 2 = split
    float uvZoom_ = 1.0f;
    float uvPanX_ = 0.0f;  // in units of the fitted map size
    float uvPanY_ = 0.0f;
    bool uvPanning_ = false;
    bool secTool_ = true;
    bool secLayers_ = true;
    bool secPaint_ = false;
    bool secExport_ = false;
    int paintColorEdit_ = -1;  // 0 = primary, 1 = accent

    // Metadata
    std::string decalName_ = "Custom Decal";

    // Background jobs
    bool loadingCar_ = false;
    std::string loadingCarName_;
    std::future<LoadedCarBundle> loadCarTask_;
    bool downloadingUModel_ = false;
    std::future<std::pair<bool, std::filesystem::path>> umodelTask_;
    std::string umodelTaskError_;
    bool actionBusy_ = false;
    std::future<ActionResult> actionTask_;
};

}  // namespace rs::ui
