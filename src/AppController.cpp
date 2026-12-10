#include "AppController.hpp"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>

namespace vts_grad {
namespace {

namespace fs = std::filesystem;
using Json = nlohmann::json;

int64_t NowSteadyMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string CurrentTimeHms() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &tt);
#else
    localtime_r(&tt, &tmBuf);
#endif
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
    return buf;
}

fs::path PathFromUtf8(const std::string& utf8) {
    if (utf8.empty()) return {};
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

std::string Utf8FromPath(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

} // namespace

void AppController::Init(const std::string& exeDirUtf8,
                         const std::string& webDirUtf8,
                         const std::string& url) {
    webDir = webDirUtf8;
    uiUrl = url;
    tokenFilePath = Utf8FromPath(PathFromUtf8(exeDirUtf8) / ".vts_auth_token.json");
    {
        std::lock_guard<std::mutex> lk(engineMu);
        presets.SetAppConfigDir(exeDirUtf8);
        presets.LoadAppFiles();
    }
    vts.SetEventCallback([this](const std::string& msgType, const Json& data) {
        HandleVtsEvent(msgType, data);
    });
    AddLog("VTS Texture Gradient Studio 已启动，服务地址: " + uiUrl);
}

void AppController::SetCallbacks(std::function<void()> onStateChanged,
                                 std::function<void()> onHotkeysChanged) {
    std::lock_guard<std::mutex> lk(cbMu_);
    onStateChanged_ = std::move(onStateChanged);
    onHotkeysChanged_ = std::move(onHotkeysChanged);
}

void AppController::NotifyStateChanged() {
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lk(cbMu_);
        cb = onStateChanged_;
    }
    if (cb) cb();
}

void AppController::NotifyHotkeysChanged() {
    std::function<void()> cb;
    {
        std::lock_guard<std::mutex> lk(cbMu_);
        cb = onHotkeysChanged_;
    }
    if (cb) cb();
}

void AppController::AddLog(const std::string& message) {
    if (message.empty()) return;
    {
        std::lock_guard<std::mutex> lk(logMu_);
        logs_.push_back("[" + CurrentTimeHms() + "] " + message);
        while (logs_.size() > 80) logs_.pop_front();
    }
    NotifyStateChanged();
}

std::vector<std::string> AppController::GetRecentLogs() const {
    std::lock_guard<std::mutex> lk(logMu_);
    return {logs_.begin(), logs_.end()};
}

void AppController::SetHotkeyStatuses(std::vector<HotkeyStatus> statuses) {
    {
        std::lock_guard<std::mutex> lk(hkStatusMu_);
        hotkeyStatuses_ = std::move(statuses);
    }
    NotifyStateChanged();
}

std::vector<HotkeyStatus> AppController::GetHotkeyStatuses() const {
    std::lock_guard<std::mutex> lk(hkStatusMu_);
    return hotkeyStatuses_;
}

void AppController::GetHotkeySyncData(bool& outMasterEnabled,
                                      std::vector<std::pair<std::string, HotkeyBinding>>& outBindings) const {
    std::lock_guard<std::mutex> lk(engineMu);
    if (!engine.IsLoaded()) {
        outMasterEnabled = false;
        outBindings.clear();
        return;
    }
    outMasterEnabled = presets.GetHotkeySettings().globalHotkeysEnabled;
    outBindings = presets.CollectAllHotkeyBindings();
}

bool AppController::LoadModelFile(const std::string& model3Path, std::string& outError) {
    std::string modelName;
    int setCount = 0;
    {
        std::lock_guard<std::mutex> lk(engineMu);
        if (!engine.LoadModelFromModel3Json(model3Path, outError)) {
            return false;
        }
        vtsDiagnostic.clear();
        presets.LoadModelStore(engine.GetModelDir());
        if (presets.IsConsentRemembered()) {
            engine.GrantConsent();
        }
        modelName = engine.GetModelName();
        setCount = static_cast<int>(presets.GetTextureSets().size());
    }
    AddLog("已加载模型「" + modelName + "」（已保存纹理集: " + std::to_string(setCount) + " 个）");
    NotifyHotkeysChanged();
    NotifyStateChanged();
    return true;
}

bool AppController::ConnectVts(const std::string& host, int port, std::string& outError, std::string& outWarning) {
    outError.clear();
    outWarning.clear();
    if (!host.empty() && port >= 1 && port <= 65535) {
        std::lock_guard<std::mutex> lk(engineMu);
        StudioAppConfig cfg = presets.GetAppConfig();
        if (cfg.vtsHost != host || cfg.vtsPort != port) {
            cfg.vtsHost = host;
            cfg.vtsPort = port;
            presets.SetAppConfig(cfg);
            std::string ignored;
            presets.SaveAppConfigFile(ignored);
        }
    }
    if (!vts.ConnectAndAuthenticate(host, port, tokenFilePath, outError)) {
        AddLog("连接 VTS 失败: " + outError);
        NotifyStateChanged();
        return false;
    }
    AddLog("已连接并认证 VTube Studio (" + host + ":" + std::to_string(port) + ")");
    SyncVtsModelAndLoad(outWarning);
    return true;
}

void AppController::DisconnectVts() {
    vts.Disconnect();
    {
        std::lock_guard<std::mutex> lk(engineMu);
        vtsModel = {};
        vtsDiagnostic.clear();
    }
    AddLog("已断开与 VTube Studio 的连接");
    NotifyStateChanged();
}

bool AppController::RefreshVtsModelInfoOnly() {
    if (!vts.IsAuthenticated()) return false;
    VtsCurrentModelInfo info;
    std::string err;
    if (!vts.QueryCurrentModel(info, err)) return false;
    {
        std::lock_guard<std::mutex> lk(engineMu);
        vtsModel = std::move(info);
    }
    NotifyStateChanged();
    return true;
}

bool AppController::SyncVtsModelAndLoad(std::string& outErr) {
    outErr.clear();
    VtsCurrentModelInfo info;
    if (!vts.QueryCurrentModel(info, outErr)) {
        std::lock_guard<std::mutex> lk(engineMu);
        vtsDiagnostic = outErr;
        NotifyStateChanged();
        return false;
    }

    std::string model3Path;
    std::string diag;
    std::string customRoot;
    {
        std::lock_guard<std::mutex> lk(engineMu);
        customRoot = customModelsRoot;
    }
    const bool found = VtsWsClient::ResolveModel3PathOnDisk(info, customRoot, model3Path, diag);

    bool needHotkeySync = false;
    std::string loadedName;
    int setCount = 0;
    {
        std::lock_guard<std::mutex> lk(engineMu);
        vtsModel = info;
        if (!info.modelLoaded) {
            vtsDiagnostic = "VTube Studio 当前未加载模型，请先在 VTS 中加载一个 Live2D 模型。";
            NotifyStateChanged();
            return true;
        }
        if (!found) {
            vtsDiagnostic = diag;
            NotifyStateChanged();
            return true;
        }
        const bool alreadySame = (engine.IsLoaded() && engine.GetModel3Path() == model3Path);
        if (!alreadySame) {
            std::string loadErr;
            if (!engine.LoadModelFromModel3Json(model3Path, loadErr)) {
                vtsDiagnostic = "定位到模型文件但加载失败: " + loadErr;
                NotifyStateChanged();
                return false;
            }
            presets.LoadModelStore(engine.GetModelDir());
            if (presets.IsConsentRemembered()) {
                engine.GrantConsent();
            }
            loadedName = engine.GetModelName();
            setCount = static_cast<int>(presets.GetTextureSets().size());
            needHotkeySync = true;
        }
        vtsDiagnostic.clear();
    }
    if (needHotkeySync) {
        AddLog("已同步 VTS 模型「" + loadedName + "」（纹理集: " + std::to_string(setCount) + " 个）");
        NotifyHotkeysChanged();
    } else {
        NotifyStateChanged();
    }
    return true;
}

void AppController::GrantConsent(bool rememberForModel) {
    {
        std::lock_guard<std::mutex> lk(engineMu);
        engine.GrantConsent();
        if (rememberForModel && presets.HasModelStore()) {
            std::string ignored;
            presets.SetConsentRemembered(true, ignored);
        }
    }
    AddLog("已确认使用前须知并解锁模型编辑与快捷键切换");
    NotifyStateChanged();
}

bool AppController::SaveCurrentAsTextureSet(const std::string& existingId,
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
                                            std::string& outError) {
    std::lock_guard<std::mutex> swLk(switchMu);
    outSaved = {};
    outAppliedFiles.clear();
    outReloaded = false;
    outReloadMethod.clear();
    outReloadError.clear();
    outError.clear();

    std::string modelId;
    bool didHotkeysChange = false;
    {
        std::lock_guard<std::mutex> lk(engineMu);
        if (!engine.IsLoaded()) {
            outError = "当前未加载模型";
            return false;
        }
        if (!engine.HasConsent()) {
            outError = "请先阅读并确认使用前风险、原画师授权及备份须知";
            return false;
        }
        if (autoBackup && !engine.HasOriginalBackup()) {
            if (!engine.CreateOriginalBackup(false, outError)) {
                return false;
            }
        }

        std::string targetId = PresetManager::IsSafeId(existingId) ? existingId : presets.GenerateNewTextureSetId();
        const TextureSetEntry* prev = presets.FindTextureSet(targetId);

        const std::string atlasesDir = presets.GetTextureSetAtlasesDir(targetId);
        std::vector<std::string> savedRelPaths;
        if (!engine.SaveComposedAtlasesToDir(atlasesDir, savedRelPaths, outError)) {
            return false;
        }

        // Write 256px thumbnail for fast preview in Web UI
        bool hasThumb = false;
        std::vector<uint8_t> thumbPng;
        std::string thumbErr;
        if (engine.EncodeComposedThumbnailPng(256, thumbPng, thumbErr) && !thumbPng.empty()) {
            hasThumb = PresetManager::WriteBytesAtomic(
                presets.GetTextureSetThumbPath(targetId), thumbPng.data(), thumbPng.size(), thumbErr);
        }

        TextureSetEntry entry;
        entry.id = targetId;
        entry.name = name;
        entry.note = note;
        entry.layers = engine.GetLayers();
        entry.affectedRelativePaths = std::move(savedRelPaths);
        entry.hasThumbnail = hasThumb;
        if (updateHotkey) {
            entry.hotkey = hotkey;
            didHotkeysChange = true;
        } else if (prev) {
            entry.hotkey = prev->hotkey;
        }

        if (!presets.UpsertTextureSet(std::move(entry), outSaved, outError)) {
            return false;
        }

        if (applyNow) {
            if (!engine.ApplyAtlasFilesFromDir(atlasesDir, true, outAppliedFiles, outError)) {
                return false;
            }
            std::string actErr;
            presets.SetActiveTextureSetId(outSaved.id, actErr);
            modelId = vtsModel.modelID;
        }
    }

    if (applyNow && hotReloadVts && vts.IsAuthenticated()) {
        outReloaded = vts.HotReloadTexturesInVts(modelId, allowModelReloadFallback, outReloadMethod, outReloadError);
    }

    std::string logMsg = "已保存纹理集「" + outSaved.name + "」";
    if (applyNow) {
        logMsg += outReloaded ? "并热重载到 VTS" : "并写入模型目录";
    }
    AddLog(logMsg);
    if (didHotkeysChange) NotifyHotkeysChanged();
    NotifyStateChanged();
    return true;
}

bool AppController::SwitchToTextureSet(const std::string& targetId,
                                       const std::string& sourceLabel,
                                       bool hotReloadVts,
                                       bool allowModelReloadFallback,
                                       std::string& outTargetName,
                                       bool& outReloaded,
                                       std::string& outReloadMethod,
                                       std::string& outReloadError,
                                       std::string& outError) {
    std::lock_guard<std::mutex> swLk(switchMu);
    const int64_t tStart = NowSteadyMs();
    outTargetName.clear();
    outReloaded = false;
    outReloadMethod.clear();
    outReloadError.clear();
    outError.clear();

    std::string modelId;
    {
        std::lock_guard<std::mutex> lk(engineMu);
        if (!engine.IsLoaded()) {
            outError = "当前未加载模型";
            return false;
        }
        if (!engine.HasConsent()) {
            outError = "请先在界面中确认使用前须知后再切换纹理集";
            return false;
        }

        if (targetId == kTargetOriginal) {
            outTargetName = "原始纹理";
            if (!engine.RestoreOriginalBackup(outError)) {
                return false;
            }
            std::string actErr;
            presets.SetActiveTextureSetId(kTargetOriginal, actErr);
        } else {
            const TextureSetEntry* ts = presets.FindTextureSet(targetId);
            if (!ts) {
                outError = "未找到目标纹理集 (" + targetId + ")";
                return false;
            }
            outTargetName = ts->name;
            std::vector<std::string> applied;
            if (!engine.ApplyAtlasFilesFromDir(presets.GetTextureSetAtlasesDir(ts->id), true, applied, outError)) {
                return false;
            }
            std::string actErr;
            presets.SetActiveTextureSetId(ts->id, actErr);
        }
        modelId = vtsModel.modelID;
    }

    if (hotReloadVts && vts.IsAuthenticated()) {
        outReloaded = vts.HotReloadTexturesInVts(modelId, allowModelReloadFallback, outReloadMethod, outReloadError);
    }

    const int64_t elapsedMs = std::max<int64_t>(1, NowSteadyMs() - tStart);
    lastSwitchTimeMs_.store(NowSteadyMs());

    std::string msg = "[" + sourceLabel + "] 已切换纹理集「" + outTargetName + "」";
    if (outReloaded) {
        msg += (outReloadMethod == "hotkey") ? " · VTS 无缝热重载" : " · VTS 模型重载";
    } else if (!outReloadError.empty()) {
        msg += " · (VTS 未刷新: " + outReloadError + ")";
    }
    msg += " (" + std::to_string(elapsedMs) + "ms)";
    AddLog(msg);
    NotifyStateChanged();
    return true;
}

bool AppController::CycleNextTextureSet(const std::string& sourceLabel,
                                        std::string& outTargetId,
                                        std::string& outTargetName,
                                        bool& outReloaded,
                                        std::string& outReloadMethod,
                                        std::string& outReloadError,
                                        std::string& outError) {
    bool hotReload = true;
    bool allowFallback = true;
    {
        std::lock_guard<std::mutex> lk(engineMu);
        if (!engine.IsLoaded()) {
            outError = "当前未加载模型";
            return false;
        }
        outTargetId = presets.ComputeCycleNextTargetId();
        hotReload = presets.GetHotkeySettings().autoHotReloadVts;
        allowFallback = presets.GetHotkeySettings().allowModelReloadFallback;
    }
    return SwitchToTextureSet(outTargetId, sourceLabel, hotReload, allowFallback,
                              outTargetName, outReloaded, outReloadMethod, outReloadError, outError);
}

bool AppController::LoadTextureSetIntoEditor(const std::string& setId, std::string& outError) {
    outError.clear();
    std::string setName;
    {
        std::lock_guard<std::mutex> lk(engineMu);
        if (!engine.IsLoaded()) {
            outError = "当前未加载模型";
            return false;
        }
        const TextureSetEntry* ts = presets.FindTextureSet(setId);
        if (!ts) {
            outError = "未找到指定的纹理集";
            return false;
        }
        setName = ts->name;
        engine.SetLayers(ts->layers);
        engine.EnsureComposed(outError);
    }
    AddLog("已将纹理集「" + setName + "」的图层配方载入编辑器");
    NotifyStateChanged();
    return true;
}

bool AppController::UpdateSingleHotkeyBinding(const std::string& targetKey,
                                              const HotkeyBinding& hb,
                                              std::string& outError) {
    outError.clear();
    {
        std::lock_guard<std::mutex> lk(engineMu);
        if (!presets.HasModelStore()) {
            outError = "当前未加载模型";
            return false;
        }
        if (targetKey == kTargetOriginal) {
            auto hs = presets.GetHotkeySettings();
            hs.restoreOriginalHotkey = hb;
            if (!presets.SetHotkeySettings(hs, outError)) return false;
        } else if (targetKey == kTargetCycle) {
            auto hs = presets.GetHotkeySettings();
            hs.cycleNextHotkey = hb;
            if (!presets.SetHotkeySettings(hs, outError)) return false;
        } else {
            if (!presets.UpdateTextureSetHotkey(targetKey, hb, outError)) return false;
        }
    }
    NotifyHotkeysChanged();
    NotifyStateChanged();
    return true;
}

bool AppController::UpdateHotkeySettingsFull(const ModelHotkeySettings& settings,
                                             const std::unordered_map<std::string, HotkeyBinding>& setBindings,
                                             std::string& outError) {
    outError.clear();
    {
        std::lock_guard<std::mutex> lk(engineMu);
        if (!presets.HasModelStore()) {
            outError = "当前未加载模型";
            return false;
        }
        if (!presets.SetHotkeySettings(settings, outError)) return false;
        for (const auto& [setId, hb] : setBindings) {
            if (presets.FindTextureSet(setId)) {
                if (!presets.UpdateTextureSetHotkey(setId, hb, outError)) return false;
            }
        }
    }
    NotifyHotkeysChanged();
    NotifyStateChanged();
    return true;
}

void AppController::HandleVtsEvent(const std::string& messageType, const Json& data) {
    if (messageType == "HotkeyTriggeredEvent") {
        if (data.value("hotkeyTriggeredByAPI", false)) return;
        const std::string hkId = data.value("hotkeyID", "");
        const std::string hkName = data.value("hotkeyName", "VTS 热键");
        const std::string hkAction = data.value("hotkeyAction", "");
        if (hkId.empty() || hkAction == "ReloadTextures") return;

        // Simple debounce to avoid duplicate bursts
        const int64_t nowMs = NowSteadyMs();
        if (nowMs - lastSwitchTimeMs_.load() < 150) return;

        std::string targetKey;
        bool hotReload = true;
        bool allowFallback = true;
        {
            std::lock_guard<std::mutex> lk(engineMu);
            if (!engine.IsLoaded() || !presets.GetHotkeySettings().vtsEventHotkeysEnabled) return;
            targetKey = presets.FindTargetForVtsHotkey(hkId);
            hotReload = presets.GetHotkeySettings().autoHotReloadVts;
            allowFallback = presets.GetHotkeySettings().allowModelReloadFallback;
        }
        if (targetKey.empty()) return;

        std::string targetName, reloadMethod, reloadErr, err;
        bool reloaded = false;
        if (targetKey == kTargetCycle) {
            std::string nextId;
            if (!CycleNextTextureSet("VTS热键 " + hkName, nextId, targetName, reloaded, reloadMethod, reloadErr, err)) {
                AddLog("[VTS热键 " + hkName + "] 切换失败: " + err);
            }
        } else {
            if (!SwitchToTextureSet(targetKey, "VTS热键 " + hkName, hotReload, allowFallback,
                                    targetName, reloaded, reloadMethod, reloadErr, err)) {
                AddLog("[VTS热键 " + hkName + "] 切换失败: " + err);
            }
        }
    } else if (messageType == "ModelLoadedEvent") {
        const bool loaded = data.value("modelLoaded", false);
        if (loaded) {
            std::string syncErr;
            SyncVtsModelAndLoad(syncErr);
        } else {
            RefreshVtsModelInfoOnly();
        }
    } else if (messageType == "ModelConfigChangedEvent") {
        if (data.value("hotkeyConfigChanged", false)) {
            RefreshVtsModelInfoOnly();
        }
    }
}

Json AppController::BuildFullStateJson() {
    std::vector<HotkeyStatus> hkStatuses = GetHotkeyStatuses();
    std::vector<std::string> logs = GetRecentLogs();

    std::lock_guard<std::mutex> lk(engineMu);
    Json atlases = Json::array();
    for (const auto& a : engine.GetAtlases()) {
        atlases.push_back({
            {"index", a.index},
            {"filePath", a.filePath},
            {"relativePath", a.relativePath},
            {"width", a.width},
            {"height", a.height},
            {"touchedByLayers", a.touchedByLayers}
        });
    }
    Json meshes = Json::array();
    for (const auto& m : engine.GetMeshes()) {
        meshes.push_back({
            {"id", m.artMeshId},
            {"partId", m.partId},
            {"partName", m.partName},
            {"textureIndex", m.textureIndex}
        });
    }
    Json parts = Json::array();
    for (const auto& p : engine.GetPartGroups()) {
        parts.push_back({
            {"partId", p.partId},
            {"partName", p.partName},
            {"meshIds", p.meshIds}
        });
    }
    Json layers = Json::array();
    for (const auto& l : engine.GetLayers()) {
        layers.push_back(LayerToJson(l));
    }
    Json builtInPresets = Json::array();
    for (const auto& p : AtlasEngine::GetBuiltInPresets()) {
        Json stops = Json::array();
        for (const auto& s : p.stops) {
            stops.push_back({{"position", s.position}, {"color", {s.color[0], s.color[1], s.color[2]}}});
        }
        builtInPresets.push_back({{"id", p.id}, {"nameZh", p.nameZh}, {"nameEn", p.nameEn}, {"stops", stops}});
    }
    Json customColorPresets = Json::array();
    for (const auto& cp : presets.GetColorPresets()) {
        customColorPresets.push_back(UserColorPresetToJson(cp));
    }
    Json textureSets = Json::array();
    for (const auto& ts : presets.GetTextureSets()) {
        textureSets.push_back(TextureSetToJson(ts));
    }
    Json vtsHotkeys = Json::array();
    for (const auto& hk : vtsModel.availableHotkeys) {
        vtsHotkeys.push_back({
            {"hotkeyId", hk.hotkeyId},
            {"name", hk.name},
            {"type", hk.type},
            {"file", hk.file}
        });
    }
    Json hkStatusArr = Json::array();
    for (const auto& st : hkStatuses) {
        hkStatusArr.push_back(HotkeyStatusToJson(st));
    }

    return {
        {"vts", {
            {"connected", vts.IsConnected()},
            {"authenticated", vts.IsAuthenticated()},
            {"host", vts.GetHost()},
            {"port", vts.GetPort()},
            {"status", vts.GetStatusText()},
            {"diagnostic", vtsDiagnostic},
            {"modelLoaded", vtsModel.modelLoaded},
            {"modelName", vtsModel.modelName},
            {"modelID", vtsModel.modelID},
            {"vtsModelName", vtsModel.vtsModelName},
            {"live2DModelName", vtsModel.live2DModelName},
            {"hasReloadTexturesHotkey", vtsModel.hasReloadTexturesHotkey},
            {"reloadTexturesHotkeyName", vtsModel.reloadTexturesHotkeyName},
            {"availableHotkeys", vtsHotkeys}
        }},
        {"model", {
            {"loaded", engine.IsLoaded()},
            {"name", engine.GetModelName()},
            {"dir", engine.GetModelDir()},
            {"model3Path", engine.GetModel3Path()},
            {"consentAccepted", engine.HasConsent()},
            {"hasOriginalBackup", engine.HasOriginalBackup()},
            {"usingBackupAsBase", engine.IsUsingBackupAsBase()},
            {"backupDir", engine.GetBackupDirectory()},
            {"presetsDir", presets.GetModelPresetsDir()},
            {"revision", engine.GetRevision()},
            {"atlases", atlases},
            {"affectedAtlases", engine.GetAffectedAtlasIndices()},
            {"meshes", meshes},
            {"partGroups", parts}
        }},
        {"layers", layers},
        {"presets", builtInPresets},
        {"customColorPresets", customColorPresets},
        {"textureSets", textureSets},
        {"activeTextureSetId", presets.GetActiveTextureSetId()},
        {"hotkeySettings", ModelHotkeySettingsToJson(presets.GetHotkeySettings())},
        {"hotkeyStatuses", hkStatusArr},
        {"appConfig", StudioAppConfigToJson(presets.GetAppConfig())},
        {"recentLogs", logs}
    };
}

GuiSnapshot AppController::GetGuiSnapshot() const {
    GuiSnapshot snap;
    const auto statuses = GetHotkeyStatuses();
    auto findStatus = [&](const std::string& key) -> const HotkeyStatus* {
        for (const auto& s : statuses) {
            if (s.targetKey == key) return &s;
        }
        return nullptr;
    };

    snap.vtsConnected = vts.IsConnected();
    snap.vtsAuthenticated = vts.IsAuthenticated();
    snap.vtsHost = vts.GetHost();
    snap.vtsPort = vts.GetPort();
    snap.vtsStatusText = vts.GetStatusText();
    snap.recentLogs = GetRecentLogs();

    std::lock_guard<std::mutex> lk(engineMu);
    snap.vtsModelName = vtsModel.modelName;
    snap.vtsHasReloadHotkey = vtsModel.hasReloadTexturesHotkey;
    snap.vtsAvailableHotkeys = vtsModel.availableHotkeys;

    snap.modelLoaded = engine.IsLoaded();
    snap.modelName = engine.GetModelName();
    snap.modelDir = engine.GetModelDir();
    snap.consentAccepted = engine.HasConsent();
    snap.hasOriginalBackup = engine.HasOriginalBackup();
    snap.usingBackupAsBase = engine.IsUsingBackupAsBase();
    snap.atlasCount = static_cast<int>(engine.GetAtlases().size());

    snap.activeTextureSetId = presets.GetActiveTextureSetId();
    snap.hotkeySettings = presets.GetHotkeySettings();
    snap.appConfig = presets.GetAppConfig();

    if (const auto* st = findStatus(kTargetCycle)) {
        snap.cycleHotkeyStatus = *st;
    }

    if (snap.modelLoaded) {
        // Row 0: built-in Original texture
        GuiTextureSetRow orig;
        orig.id = kTargetOriginal;
        orig.name = "[原始纹理] 模型初始贴图";
        orig.isOriginal = true;
        orig.isActive = (snap.activeTextureSetId == kTargetOriginal);
        orig.hotkey = snap.hotkeySettings.restoreOriginalHotkey;
        if (const auto* st = findStatus(kTargetOriginal)) {
            orig.hotkeyRegistered = st->registered;
            orig.hotkeyError = st->error;
        }
        if (orig.isActive) snap.activeTextureSetName = "原始纹理";
        snap.rows.push_back(std::move(orig));

        for (const auto& ts : presets.GetTextureSets()) {
            GuiTextureSetRow row;
            row.id = ts.id;
            row.name = ts.name;
            row.isOriginal = false;
            row.isActive = (snap.activeTextureSetId == ts.id);
            row.hotkey = ts.hotkey;
            if (const auto* st = findStatus(ts.id)) {
                row.hotkeyRegistered = st->registered;
                row.hotkeyError = st->error;
            }
            if (row.isActive) snap.activeTextureSetName = ts.name;
            snap.rows.push_back(std::move(row));
        }
    }
    return snap;
}

} // namespace vts_grad
