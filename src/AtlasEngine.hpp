#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace vts_grad {

struct GradientStop {
    float position = 0.0f;
    std::array<float, 3> color = {0.0f, 0.0f, 0.0f};
};

enum class GradientBlendMode {
    Normal = 0,
    Color,
    Overlay,
    SoftLight,
    Multiply,
    Screen,
    HardLight
};

struct GradientPreset {
    const char* id = "";
    const char* nameZh = "";
    const char* nameEn = "";
    std::vector<GradientStop> stops;
};

struct GradientMapLayer {
    std::string id;
    std::string name;
    bool enabled = true;
    std::vector<std::string> meshIds;
    std::vector<GradientStop> stops;
    GradientBlendMode blendMode = GradientBlendMode::Normal;
    float opacity = 1.0f;
    bool reverse = false;
    float shadowLevel = 0.0f;
    float highlightLevel = 1.0f;
    int edgeDilatePx = 2;
    int edgeFeatherPx = 0;
};

struct AtlasInfo {
    int index = 0;
    std::string filePath;
    std::string relativePath;
    int width = 0;
    int height = 0;
    bool touchedByLayers = false;
};

struct MeshUvGeometry {
    std::string artMeshId;
    std::string partId;
    std::string partName;
    int drawableIndex = -1;
    int textureIndex = -1;
    std::vector<std::array<float, 2>> uvs; // Live2D UV [0..1], V=0 bottom, V=1 top
    std::vector<uint16_t> indices;
    float uvMinU = 0.0f;
    float uvMaxU = 0.0f;
    float uvMinV = 0.0f;
    float uvMaxV = 0.0f;
};

struct PartGroup {
    std::string partId;
    std::string partName;
    std::vector<std::string> meshIds;
};

class AtlasEngine {
public:
    AtlasEngine() = default;

    bool LoadModelFromModel3Json(const std::string& model3JsonPath, std::string& outError);
    void Unload();

    bool IsLoaded() const { return !model3Path_.empty() && !atlases_.empty(); }
    const std::string& GetModel3Path() const { return model3Path_; }
    const std::string& GetModelDir() const { return modelDir_; }
    const std::string& GetModelName() const { return modelName_; }

    // Consent gate (reset whenever a different model is loaded)
    bool HasConsent() const { return consentAccepted_; }
    void GrantConsent() { consentAccepted_ = true; }

    // Backup & Restore (<modelDir>/piylive_texture_backup/)
    std::string GetBackupDirectory() const;
    bool HasOriginalBackup() const;
    bool IsUsingBackupAsBase() const { return usingBackupAsBase_; }
    bool CreateOriginalBackup(bool overwriteExisting, std::string& outError);
    bool RestoreOriginalBackup(std::string& outError);
    bool ReloadDiskAtlases(std::string& outError);

    // Layers & Compositing
    const std::vector<GradientMapLayer>& GetLayers() const { return layers_; }
    void SetLayers(std::vector<GradientMapLayer> layers);
    bool EnsureComposed(std::string& outError);
    uint64_t GetRevision() const { return revision_; }

    // Encode PNG for browser preview (downscaled to maxPreviewSide if > 0 for instant response)
    bool EncodeAtlasPreviewPng(int atlasIndex, bool edited, int maxPreviewSide,
                               std::vector<uint8_t>& outPng, std::string& outError);
    bool EncodeComposedThumbnailPng(int maxSide, std::vector<uint8_t>& outPng, std::string& outError);

    // Atomic full-resolution PNG overwrite save
    bool SaveAffectedAtlases(bool autoBackupIfMissing,
                             std::vector<std::string>& outSavedRelativePaths,
                             std::string& outError);

    // Save composed full-resolution PNGs into a texture set directory (non-destructive snapshot)
    bool SaveComposedAtlasesToDir(const std::string& targetRootDir,
                                  std::vector<std::string>& outSavedRelativePaths,
                                  std::string& outError);

    // Atomically apply pre-rendered texture set PNGs onto live model textures (restoring untouched atlases from backup)
    bool ApplyAtlasFilesFromDir(const std::string& presetAtlasesDir,
                                bool restoreUntouchedFromBackup,
                                std::vector<std::string>& outAppliedRelativePaths,
                                std::string& outError);

    // Hit-test exact UV triangles at normalized (u, v) where v=0 bottom, v=1 top
    std::vector<std::string> HitTestMeshesAtUv(int atlasIndex, float u, float v) const;

    const std::vector<AtlasInfo>& GetAtlases() const { return atlases_; }
    const std::vector<MeshUvGeometry>& GetMeshes() const { return meshes_; }
    const MeshUvGeometry* FindMesh(const std::string& meshId) const;
    const std::vector<PartGroup>& GetPartGroups() const { return partGroups_; }
    std::vector<int> GetAffectedAtlasIndices() const;

    static std::array<float, 3> SampleGradient(const std::vector<GradientStop>& stops, float t);
    static void SortStops(std::vector<GradientStop>& stops);
    static const std::vector<GradientPreset>& GetBuiltInPresets();

private:
    struct CachedAtlasMask {
        int atlasIndex = -1;
        int bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
        std::vector<uint8_t> weights;
    };

    struct LayerMaskCache {
        uint64_t signature = 0;
        std::vector<CachedAtlasMask> masks;
    };

    struct AtlasPixels {
        int width = 0;
        int height = 0;
        std::vector<uint8_t> originalRgba;
        std::vector<uint8_t> workingRgba;
        bool touched = false;
    };

    uint64_t ComputeMaskSignature(const GradientMapLayer& layer) const;
    const LayerMaskCache& GetOrBuildMask(const GradientMapLayer& layer);
    static void ApplyLayerToBuffer(int width, int height,
                                   const uint8_t* maskBbox,
                                   int bx0, int by0, int bx1, int by1,
                                   const GradientMapLayer& layer,
                                   uint8_t* inoutStraightRgba);

    std::string model3Path_;
    std::string modelDir_;
    std::string modelName_;
    bool consentAccepted_ = false;
    bool usingBackupAsBase_ = false;
    bool compositionDirty_ = true;
    uint64_t revision_ = 1;

    std::vector<AtlasInfo> atlases_;
    std::vector<AtlasPixels> atlasPixels_;
    std::vector<MeshUvGeometry> meshes_;
    std::unordered_map<std::string, std::size_t> meshById_;
    std::vector<PartGroup> partGroups_;

    std::vector<GradientMapLayer> layers_;
    std::unordered_map<std::string, LayerMaskCache> maskCache_;
};

} // namespace vts_grad
