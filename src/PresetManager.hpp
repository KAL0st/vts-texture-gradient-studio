#pragma once

#include "AtlasEngine.hpp"
#include "HotkeyUtils.hpp"

#include <nlohmann/json.hpp>

#include <string>
#include <utility>
#include <vector>

namespace vts_grad {

constexpr const char* kTargetOriginal = "__original__";
constexpr const char* kTargetCycle    = "__cycle__";

struct UserColorPreset {
    std::string id;
    std::string name;
    std::vector<GradientStop> stops;
    bool hasBlendMode = false;
    int blendMode = 0;
    bool reverse = false;
    float shadowLevel = 0.0f;
    float highlightLevel = 1.0f;
    std::string createdAt;
};

struct TextureSetEntry {
    std::string id;
    std::string name;
    std::string note;
    std::string createdAt;
    std::string updatedAt;
    std::vector<GradientMapLayer> layers;
    std::vector<std::string> affectedRelativePaths;
    bool hasThumbnail = false;
    HotkeyBinding hotkey;
};

struct ModelHotkeySettings {
    bool globalHotkeysEnabled = true;
    bool vtsEventHotkeysEnabled = true;
    bool autoHotReloadVts = true;
    bool allowModelReloadFallback = true;
    HotkeyBinding restoreOriginalHotkey;
    HotkeyBinding cycleNextHotkey;
};

struct StudioAppConfig {
    std::string vtsHost = "127.0.0.1";
    int vtsPort = 8001;
    bool minimizeToTray = true;
    bool autoOpenBrowser = false;
};

nlohmann::json LayerToJson(const GradientMapLayer& l);
GradientMapLayer JsonToLayer(const nlohmann::json& j, int fallbackIdx);

nlohmann::json UserColorPresetToJson(const UserColorPreset& p);
UserColorPreset JsonToUserColorPreset(const nlohmann::json& j);

nlohmann::json TextureSetToJson(const TextureSetEntry& ts);
nlohmann::json ModelHotkeySettingsToJson(const ModelHotkeySettings& s);
nlohmann::json StudioAppConfigToJson(const StudioAppConfig& cfg);

class PresetManager {
public:
    PresetManager() = default;

    // App-wide storage (color presets + app preferences)
    void SetAppConfigDir(const std::string& dirUtf8);
    bool LoadAppFiles();
    bool SaveColorPresetsFile(std::string& outError) const;
    bool SaveAppConfigFile(std::string& outError) const;

    const StudioAppConfig& GetAppConfig() const { return appConfig_; }
    void SetAppConfig(const StudioAppConfig& cfg) { appConfig_ = cfg; }

    // Custom Color Presets
    const std::vector<UserColorPreset>& GetColorPresets() const { return colorPresets_; }
    bool SaveColorPreset(UserColorPreset preset, UserColorPreset& outSaved, std::string& outError);
    bool DeleteColorPreset(const std::string& id, std::string& outError);
    bool ImportColorPresets(const std::vector<UserColorPreset>& incoming, int& outAddedOrUpdated, std::string& outError);

    // Per-model Texture Sets & Hotkeys (<modelDir>/piylive_texture_presets/)
    void LoadModelStore(const std::string& modelDirUtf8);
    void ClearModelStore();
    bool HasModelStore() const { return !modelDir_.empty(); }
    std::string GetModelPresetsDir() const;
    std::string GetTextureSetDir(const std::string& setId) const;
    std::string GetTextureSetAtlasesDir(const std::string& setId) const;
    std::string GetTextureSetThumbPath(const std::string& setId) const;

    bool IsConsentRemembered() const { return consentAcknowledged_; }
    bool SetConsentRemembered(bool acknowledged, std::string& outError);

    const std::string& GetActiveTextureSetId() const { return activeTextureSetId_; }
    bool SetActiveTextureSetId(const std::string& id, std::string& outError);

    const ModelHotkeySettings& GetHotkeySettings() const { return hotkeySettings_; }
    bool SetHotkeySettings(const ModelHotkeySettings& settings, std::string& outError);

    const std::vector<TextureSetEntry>& GetTextureSets() const { return textureSets_; }
    const TextureSetEntry* FindTextureSet(const std::string& id) const;

    std::string GenerateNewTextureSetId() const;
    bool UpsertTextureSet(TextureSetEntry entry, TextureSetEntry& outSaved, std::string& outError);
    bool RenameTextureSet(const std::string& id, const std::string& name, const std::string& note, std::string& outError);
    bool UpdateTextureSetHotkey(const std::string& id, const HotkeyBinding& hb, std::string& outError);
    bool DeleteTextureSet(const std::string& id, std::string& outError);

    // Returns all global hotkey bindings (Original, Cycle Next, and all Texture Sets)
    std::vector<std::pair<std::string, HotkeyBinding>> CollectAllHotkeyBindings() const;

    // Resolves a VTS HotkeyTriggeredEvent hotkeyID to kTargetOriginal / kTargetCycle / textureSetId (or empty)
    std::string FindTargetForVtsHotkey(const std::string& vtsHotkeyId) const;

    // Computes next target ID in cycle: Original -> Set 0 -> Set 1 -> ... -> Original
    std::string ComputeCycleNextTargetId() const;

    static bool IsSafeId(const std::string& id);
    static std::string CurrentTimestampIso();
    static bool WriteBytesAtomic(const std::string& filePathUtf8, const void* data, std::size_t size, std::string& outError);

private:
    bool SaveModelIndexFile(std::string& outError) const;

    std::string appConfigDir_;
    StudioAppConfig appConfig_;
    std::vector<UserColorPreset> colorPresets_;

    std::string modelDir_;
    bool consentAcknowledged_ = false;
    std::string activeTextureSetId_;
    ModelHotkeySettings hotkeySettings_;
    std::vector<TextureSetEntry> textureSets_;
};

} // namespace vts_grad
