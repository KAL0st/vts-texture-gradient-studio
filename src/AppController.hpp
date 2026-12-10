#pragma once

#include "AtlasEngine.hpp"
#include "HotkeyUtils.hpp"
#include "PresetManager.hpp"
#include "VtsWsClient.hpp"

#include <nlohmann/json.hpp>

#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace vts_grad {

struct GuiTextureSetRow {
    std::string id; // kTargetOriginal or saved set id
    std::string name;
    bool isOriginal = false;
    bool isActive = false;
    HotkeyBinding hotkey;
    bool hotkeyRegistered = false;
    std::string hotkeyError;
};

struct GuiSnapshot {
    bool vtsConnected = false;
    bool vtsAuthenticated = false;
    std::string vtsHost;
    int vtsPort = 8001;
    std::string vtsStatusText;
    std::string vtsModelName;
    bool vtsHasReloadHotkey = false;
    std::vector<VtsHotkeyInfo> vtsAvailableHotkeys;

    bool modelLoaded = false;
    std::string modelName;
    std::string modelDir;
    bool consentAccepted = false;
    bool hasOriginalBackup = false;
    bool usingBackupAsBase = false;
    int atlasCount = 0;

    std::string activeTextureSetId;
    std::string activeTextureSetName;
    ModelHotkeySettings hotkeySettings;
    HotkeyStatus cycleHotkeyStatus;
    StudioAppConfig appConfig;

    std::vector<GuiTextureSetRow> rows;
    std::vector<std::string> recentLogs;
};

class AppController {
public:
    AppController() = default;

    void Init(const std::string& exeDirUtf8,
              const std::string& webDirUtf8,
              const std::string& uiUrl);

    void SetCallbacks(std::function<void()> onStateChanged,
                      std::function<void()> onHotkeysChanged);

    // Logging
    void AddLog(const std::string& message);
    std::vector<std::string> GetRecentLogs() const;

    // Hotkey status mirror (updated by DesktopGui after RegisterHotKey sync)
    void SetHotkeyStatuses(std::vector<HotkeyStatus> statuses);
    std::vector<HotkeyStatus> GetHotkeyStatuses() const;
    void GetHotkeySyncData(bool& outMasterEnabled,
                           std::vector<std::pair<std::string, HotkeyBinding>>& outBindings) const;

    // Model & VTS operations
    bool LoadModelFile(const std::string& model3Path, std::string& outError);
    bool ConnectVts(const std::string& host, int port, std::string& outError, std::string& outWarning);
    void DisconnectVts();
    bool SyncVtsModelAndLoad(std::string& outError);
    bool RefreshVtsModelInfoOnly();

    void GrantConsent(bool rememberForModel);

    // Texture Set operations (thread-safe, serialized by switchMu_)
    bool SaveCurrentAsTextureSet(const std::string& existingId,
                                 const std::string& name,
                                 const std::string& note,
                                 bool updateHotkey,
                                 const HotkeyBinding& hotkey,
                                 bool applyNow,
                                 bool autoBackup,
                                 bool hotReloadVts,
                                 bool allowModelReloadFallback,
                                 TextureSetEntry& outSaved,
                                 std::vector<std::string>& outAppliedFiles,
                                 bool& outReloaded,
                                 std::string& outReloadMethod,
                                 std::string& outReloadError,
                                 std::string& outError);

    bool SwitchToTextureSet(const std::string& targetId,
                            const std::string& sourceLabel,
                            bool hotReloadVts,
                            bool allowModelReloadFallback,
                            std::string& outTargetName,
                            bool& outReloaded,
                            std::string& outReloadMethod,
                            std::string& outReloadError,
                            std::string& outError);

    bool CycleNextTextureSet(const std::string& sourceLabel,
                             std::string& outTargetId,
                             std::string& outTargetName,
                             bool& outReloaded,
                             std::string& outReloadMethod,
                             std::string& outReloadError,
                             std::string& outError);

    bool LoadTextureSetIntoEditor(const std::string& setId, std::string& outError);

    bool UpdateSingleHotkeyBinding(const std::string& targetKey,
                                   const HotkeyBinding& hb,
                                   std::string& outError);

    bool UpdateHotkeySettingsFull(const ModelHotkeySettings& settings,
                                  const std::unordered_map<std::string, HotkeyBinding>& setBindings,
                                  std::string& outError);

    // State JSON for Web UI & Snapshot for Desktop GUI
    nlohmann::json BuildFullStateJson();
    GuiSnapshot GetGuiSnapshot() const;

    void NotifyStateChanged();
    void NotifyHotkeysChanged();

    // Direct accessors for existing HTTP handlers (acquire engineMu before accessing engine/presets/vtsModel)
    mutable std::mutex engineMu;
    mutable std::mutex switchMu;
    AtlasEngine engine;
    VtsWsClient vts;
    PresetManager presets;
    VtsCurrentModelInfo vtsModel;
    std::string vtsDiagnostic;
    std::string customModelsRoot;
    std::string tokenFilePath;
    std::string webDir;
    std::string uiUrl;

private:
    void HandleVtsEvent(const std::string& messageType, const nlohmann::json& data);

    mutable std::mutex cbMu_;
    std::function<void()> onStateChanged_;
    std::function<void()> onHotkeysChanged_;

    mutable std::mutex logMu_;
    std::deque<std::string> logs_;

    mutable std::mutex hkStatusMu_;
    std::vector<HotkeyStatus> hotkeyStatuses_;

    std::atomic<int64_t> lastSwitchTimeMs_{0};
};

} // namespace vts_grad
