#include "PresetManager.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace vts_grad {
namespace {

namespace fs = std::filesystem;
using Json = nlohmann::json;

std::atomic<uint64_t> gIdSeq{1};

fs::path PathFromUtf8(const std::string& utf8) {
    if (utf8.empty()) return {};
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

std::string Utf8FromPath(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string MakeUniqueId(const char* prefix) {
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    const uint64_t seq = gIdSeq.fetch_add(1);
    return std::string(prefix) + "_" + std::to_string(nowMs) + "_" + std::to_string(seq);
}

std::string TrimCopy(const std::string& s) {
    std::size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    std::size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

} // namespace

bool PresetManager::IsSafeId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (unsigned char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

std::string PresetManager::CurrentTimestampIso() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &tt);
#else
    localtime_r(&tt, &tmBuf);
#endif
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
                  tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
                  tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
    return buf;
}

bool PresetManager::WriteBytesAtomic(const std::string& filePathUtf8, const void* data, std::size_t size, std::string& outError) {
    outError.clear();
    const fs::path targetPath = PathFromUtf8(filePathUtf8);
    if (targetPath.empty()) {
        outError = "Empty target path";
        return false;
    }
    std::error_code ec;
    if (targetPath.has_parent_path()) {
        fs::create_directories(targetPath.parent_path(), ec);
        if (ec) {
            outError = "无法创建目录: " + ec.message();
            return false;
        }
    }
    fs::path tmpPath = targetPath;
    tmpPath += ".vtsgrad_tmp";
    {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            outError = "无法写入临时文件: " + Utf8FromPath(tmpPath);
            return false;
        }
        if (size > 0 && data) {
            ofs.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        }
        ofs.flush();
        if (!ofs.good()) {
            fs::remove(tmpPath, ec);
            outError = "写入文件失败: " + Utf8FromPath(tmpPath);
            return false;
        }
    }
#ifdef _WIN32
    if (!MoveFileExW(tmpPath.c_str(), targetPath.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD code = GetLastError();
        fs::remove(tmpPath, ec);
        outError = "无法替换文件 (Win32 error " + std::to_string(code) + "): " + filePathUtf8;
        return false;
    }
#else
    fs::rename(tmpPath, targetPath, ec);
    if (ec) {
        std::error_code rmEc;
        fs::remove(tmpPath, rmEc);
        outError = "无法替换文件: " + ec.message();
        return false;
    }
#endif
    return true;
}

Json LayerToJson(const GradientMapLayer& l) {
    Json stops = Json::array();
    for (const auto& s : l.stops) {
        stops.push_back({{"position", s.position}, {"color", {s.color[0], s.color[1], s.color[2]}}});
    }
    return {
        {"id", l.id},
        {"name", l.name},
        {"enabled", l.enabled},
        {"meshIds", l.meshIds},
        {"stops", stops},
        {"blendMode", static_cast<int>(l.blendMode)},
        {"opacity", l.opacity},
        {"reverse", l.reverse},
        {"shadowLevel", l.shadowLevel},
        {"highlightLevel", l.highlightLevel},
        {"edgeDilatePx", l.edgeDilatePx},
        {"edgeFeatherPx", l.edgeFeatherPx}
    };
}

GradientMapLayer JsonToLayer(const Json& j, int fallbackIdx) {
    GradientMapLayer l;
    l.id = j.value("id", "gml_" + std::to_string(fallbackIdx + 1));
    l.name = j.value("name", "渐变映射图层 " + std::to_string(fallbackIdx + 1));
    l.enabled = j.value("enabled", true);
    if (j.contains("meshIds") && j["meshIds"].is_array()) {
        for (const auto& m : j["meshIds"]) {
            if (m.is_string()) l.meshIds.push_back(m.get<std::string>());
        }
    }
    if (j.contains("stops") && j["stops"].is_array()) {
        for (const auto& s : j["stops"]) {
            if (!s.is_object()) continue;
            GradientStop st;
            st.position = s.value("position", 0.0f);
            if (s.contains("color") && s["color"].is_array() && s["color"].size() >= 3) {
                st.color[0] = s["color"][0].get<float>();
                st.color[1] = s["color"][1].get<float>();
                st.color[2] = s["color"][2].get<float>();
            }
            l.stops.push_back(st);
        }
    }
    if (l.stops.size() < 2) {
        l.stops = {{0.0f, {0.1f, 0.1f, 0.1f}}, {1.0f, {0.95f, 0.95f, 0.95f}}};
    }
    l.blendMode = static_cast<GradientBlendMode>(std::clamp(j.value("blendMode", 0), 0, 6));
    l.opacity = std::clamp(j.value("opacity", 1.0f), 0.0f, 1.0f);
    l.reverse = j.value("reverse", false);
    l.shadowLevel = std::clamp(j.value("shadowLevel", 0.0f), 0.0f, 0.95f);
    l.highlightLevel = std::clamp(j.value("highlightLevel", 1.0f), 0.05f, 1.0f);
    l.edgeDilatePx = std::clamp(j.value("edgeDilatePx", 2), 0, 8);
    l.edgeFeatherPx = std::clamp(j.value("edgeFeatherPx", 0), 0, 8);
    return l;
}

Json UserColorPresetToJson(const UserColorPreset& p) {
    Json stops = Json::array();
    for (const auto& s : p.stops) {
        stops.push_back({{"position", s.position}, {"color", {s.color[0], s.color[1], s.color[2]}}});
    }
    return {
        {"id", p.id},
        {"name", p.name},
        {"stops", stops},
        {"hasBlendMode", p.hasBlendMode},
        {"blendMode", p.blendMode},
        {"reverse", p.reverse},
        {"shadowLevel", p.shadowLevel},
        {"highlightLevel", p.highlightLevel},
        {"createdAt", p.createdAt}
    };
}

UserColorPreset JsonToUserColorPreset(const Json& j) {
    UserColorPreset p;
    if (!j.is_object()) return p;
    p.id = j.value("id", "");
    p.name = TrimCopy(j.value("name", ""));
    if (j.contains("stops") && j["stops"].is_array()) {
        for (const auto& s : j["stops"]) {
            if (!s.is_object()) continue;
            GradientStop st;
            st.position = std::clamp(s.value("position", 0.0f), 0.0f, 1.0f);
            if (s.contains("color") && s["color"].is_array() && s["color"].size() >= 3) {
                st.color[0] = std::clamp(s["color"][0].get<float>(), 0.0f, 1.0f);
                st.color[1] = std::clamp(s["color"][1].get<float>(), 0.0f, 1.0f);
                st.color[2] = std::clamp(s["color"][2].get<float>(), 0.0f, 1.0f);
            }
            p.stops.push_back(st);
        }
    }
    p.hasBlendMode = j.value("hasBlendMode", false);
    p.blendMode = std::clamp(j.value("blendMode", 0), 0, 6);
    p.reverse = j.value("reverse", false);
    p.shadowLevel = std::clamp(j.value("shadowLevel", 0.0f), 0.0f, 0.95f);
    p.highlightLevel = std::clamp(j.value("highlightLevel", 1.0f), 0.05f, 1.0f);
    p.createdAt = j.value("createdAt", "");
    return p;
}

Json TextureSetToJson(const TextureSetEntry& ts) {
    Json layers = Json::array();
    for (const auto& l : ts.layers) {
        layers.push_back(LayerToJson(l));
    }
    return {
        {"id", ts.id},
        {"name", ts.name},
        {"note", ts.note},
        {"createdAt", ts.createdAt},
        {"updatedAt", ts.updatedAt},
        {"layerCount", static_cast<int>(ts.layers.size())},
        {"layers", layers},
        {"affectedRelativePaths", ts.affectedRelativePaths},
        {"hasThumbnail", ts.hasThumbnail},
        {"hotkey", HotkeyBindingToJson(ts.hotkey)}
    };
}

Json ModelHotkeySettingsToJson(const ModelHotkeySettings& s) {
    return {
        {"globalHotkeysEnabled", s.globalHotkeysEnabled},
        {"vtsEventHotkeysEnabled", s.vtsEventHotkeysEnabled},
        {"autoHotReloadVts", s.autoHotReloadVts},
        {"allowModelReloadFallback", s.allowModelReloadFallback},
        {"restoreOriginalHotkey", HotkeyBindingToJson(s.restoreOriginalHotkey)},
        {"cycleNextHotkey", HotkeyBindingToJson(s.cycleNextHotkey)}
    };
}

Json StudioAppConfigToJson(const StudioAppConfig& cfg) {
    return {
        {"vtsHost", cfg.vtsHost},
        {"vtsPort", cfg.vtsPort},
        {"minimizeToTray", cfg.minimizeToTray},
        {"autoOpenBrowser", cfg.autoOpenBrowser}
    };
}

void PresetManager::SetAppConfigDir(const std::string& dirUtf8) {
    appConfigDir_ = dirUtf8;
}

bool PresetManager::LoadAppFiles() {
    if (appConfigDir_.empty()) return false;
    const fs::path dir = PathFromUtf8(appConfigDir_);

    // 1. Load studio config
    {
        std::ifstream ifs(dir / "vts_grad_config.json");
        if (ifs) {
            try {
                const Json j = Json::parse(ifs);
                appConfig_.vtsHost = j.value("vtsHost", appConfig_.vtsHost);
                appConfig_.vtsPort = std::clamp(j.value("vtsPort", appConfig_.vtsPort), 1, 65535);
                appConfig_.minimizeToTray = j.value("minimizeToTray", true);
                appConfig_.autoOpenBrowser = j.value("autoOpenBrowser", false);
            } catch (...) {}
        }
    }

    // 2. Load custom color presets
    colorPresets_.clear();
    {
        std::ifstream ifs(dir / "vts_grad_color_presets.json");
        if (ifs) {
            try {
                const Json j = Json::parse(ifs);
                const Json& arr = (j.is_object() && j.contains("presets") && j["presets"].is_array())
                    ? j["presets"]
                    : j;
                if (arr.is_array()) {
                    for (const auto& item : arr) {
                        UserColorPreset p = JsonToUserColorPreset(item);
                        if (p.stops.size() < 2 || p.name.empty()) continue;
                        if (!IsSafeId(p.id)) p.id = MakeUniqueId("cp");
                        AtlasEngine::SortStops(p.stops);
                        colorPresets_.push_back(std::move(p));
                    }
                }
            } catch (...) {}
        }
    }
    return true;
}

bool PresetManager::SaveAppConfigFile(std::string& outError) const {
    if (appConfigDir_.empty()) {
        outError = "未配置应用数据目录";
        return false;
    }
    const std::string content = StudioAppConfigToJson(appConfig_).dump(2);
    const fs::path p = PathFromUtf8(appConfigDir_) / "vts_grad_config.json";
    return WriteBytesAtomic(Utf8FromPath(p), content.data(), content.size(), outError);
}

bool PresetManager::SaveColorPresetsFile(std::string& outError) const {
    if (appConfigDir_.empty()) {
        outError = "未配置应用数据目录";
        return false;
    }
    Json arr = Json::array();
    for (const auto& p : colorPresets_) {
        arr.push_back(UserColorPresetToJson(p));
    }
    const Json root = {
        {"version", 1},
        {"presets", arr}
    };
    const std::string content = root.dump(2);
    const fs::path p = PathFromUtf8(appConfigDir_) / "vts_grad_color_presets.json";
    return WriteBytesAtomic(Utf8FromPath(p), content.data(), content.size(), outError);
}

bool PresetManager::SaveColorPreset(UserColorPreset preset, UserColorPreset& outSaved, std::string& outError) {
    outError.clear();
    preset.name = TrimCopy(preset.name);
    if (preset.name.empty()) {
        outError = "颜色预设名称不能为空";
        return false;
    }
    if (preset.stops.size() < 2) {
        outError = "颜色预设至少需要 2 个色标";
        return false;
    }
    AtlasEngine::SortStops(preset.stops);
    if (!IsSafeId(preset.id)) {
        preset.id = MakeUniqueId("cp");
    }
    if (preset.createdAt.empty()) {
        preset.createdAt = CurrentTimestampIso();
    }

    bool updated = false;
    for (auto& existing : colorPresets_) {
        if (existing.id == preset.id) {
            existing = preset;
            updated = true;
            break;
        }
    }
    if (!updated) {
        colorPresets_.push_back(preset);
    }
    outSaved = preset;
    return SaveColorPresetsFile(outError);
}

bool PresetManager::DeleteColorPreset(const std::string& id, std::string& outError) {
    outError.clear();
    const auto oldSize = colorPresets_.size();
    colorPresets_.erase(std::remove_if(colorPresets_.begin(), colorPresets_.end(),
                                       [&](const UserColorPreset& p) { return p.id == id; }),
                        colorPresets_.end());
    if (colorPresets_.size() == oldSize) {
        outError = "未找到指定的自定义颜色预设";
        return false;
    }
    return SaveColorPresetsFile(outError);
}

bool PresetManager::ImportColorPresets(const std::vector<UserColorPreset>& incoming,
                                       int& outAddedOrUpdated,
                                       std::string& outError) {
    outError.clear();
    outAddedOrUpdated = 0;
    for (auto p : incoming) {
        p.name = TrimCopy(p.name);
        if (p.name.empty() || p.stops.size() < 2) continue;
        AtlasEngine::SortStops(p.stops);
        if (!IsSafeId(p.id)) p.id = MakeUniqueId("cp");
        if (p.createdAt.empty()) p.createdAt = CurrentTimestampIso();

        bool found = false;
        for (auto& ex : colorPresets_) {
            if (ex.id == p.id) {
                ex = p;
                found = true;
                break;
            }
        }
        if (!found) colorPresets_.push_back(std::move(p));
        ++outAddedOrUpdated;
    }
    if (outAddedOrUpdated == 0) {
        outError = "未解析到有效的颜色预设条目";
        return false;
    }
    return SaveColorPresetsFile(outError);
}

void PresetManager::ClearModelStore() {
    modelDir_.clear();
    consentAcknowledged_ = false;
    activeTextureSetId_.clear();
    hotkeySettings_ = {};
    textureSets_.clear();
}

std::string PresetManager::GetModelPresetsDir() const {
    if (modelDir_.empty()) return {};
    return Utf8FromPath(PathFromUtf8(modelDir_) / "piylive_texture_presets");
}

std::string PresetManager::GetTextureSetDir(const std::string& setId) const {
    if (modelDir_.empty() || !IsSafeId(setId)) return {};
    return Utf8FromPath(PathFromUtf8(GetModelPresetsDir()) / setId);
}

std::string PresetManager::GetTextureSetAtlasesDir(const std::string& setId) const {
    const std::string dir = GetTextureSetDir(setId);
    if (dir.empty()) return {};
    return Utf8FromPath(PathFromUtf8(dir) / "atlases");
}

std::string PresetManager::GetTextureSetThumbPath(const std::string& setId) const {
    const std::string dir = GetTextureSetDir(setId);
    if (dir.empty()) return {};
    return Utf8FromPath(PathFromUtf8(dir) / "thumb.png");
}

std::string PresetManager::GenerateNewTextureSetId() const {
    return MakeUniqueId("ts");
}

void PresetManager::LoadModelStore(const std::string& modelDirUtf8) {
    ClearModelStore();
    if (modelDirUtf8.empty()) return;
    modelDir_ = modelDirUtf8;

    const fs::path indexPath = PathFromUtf8(GetModelPresetsDir()) / "presets_index.json";
    std::ifstream ifs(indexPath);
    if (!ifs) return;

    try {
        const Json j = Json::parse(ifs);
        consentAcknowledged_ = j.value("consentAcknowledged", false);
        activeTextureSetId_ = j.value("activeTextureSetId", "");

        if (j.contains("hotkeySettings") && j["hotkeySettings"].is_object()) {
            const auto& hs = j["hotkeySettings"];
            hotkeySettings_.globalHotkeysEnabled = hs.value("globalHotkeysEnabled", true);
            hotkeySettings_.vtsEventHotkeysEnabled = hs.value("vtsEventHotkeysEnabled", true);
            hotkeySettings_.autoHotReloadVts = hs.value("autoHotReloadVts", true);
            hotkeySettings_.allowModelReloadFallback = hs.value("allowModelReloadFallback", true);
            if (hs.contains("restoreOriginalHotkey")) {
                hotkeySettings_.restoreOriginalHotkey = JsonToHotkeyBinding(hs["restoreOriginalHotkey"]);
            }
            if (hs.contains("cycleNextHotkey")) {
                hotkeySettings_.cycleNextHotkey = JsonToHotkeyBinding(hs["cycleNextHotkey"]);
            }
        }

        if (j.contains("textureSets") && j["textureSets"].is_array()) {
            std::error_code ec;
            for (const auto& item : j["textureSets"]) {
                if (!item.is_object()) continue;
                TextureSetEntry ts;
                ts.id = item.value("id", "");
                if (!IsSafeId(ts.id)) continue;
                ts.name = TrimCopy(item.value("name", ""));
                if (ts.name.empty()) ts.name = ts.id;
                ts.note = item.value("note", "");
                ts.createdAt = item.value("createdAt", "");
                ts.updatedAt = item.value("updatedAt", ts.createdAt);

                if (item.contains("layers") && item["layers"].is_array()) {
                    int idx = 0;
                    for (const auto& lItem : item["layers"]) {
                        if (lItem.is_object()) ts.layers.push_back(JsonToLayer(lItem, idx++));
                    }
                }
                if (item.contains("affectedRelativePaths") && item["affectedRelativePaths"].is_array()) {
                    for (const auto& rp : item["affectedRelativePaths"]) {
                        if (rp.is_string()) ts.affectedRelativePaths.push_back(rp.get<std::string>());
                    }
                }
                if (item.contains("hotkey")) {
                    ts.hotkey = JsonToHotkeyBinding(item["hotkey"]);
                }
                ts.hasThumbnail = fs::is_regular_file(PathFromUtf8(GetTextureSetThumbPath(ts.id)), ec);
                textureSets_.push_back(std::move(ts));
            }
        }
    } catch (...) {}
}

bool PresetManager::SaveModelIndexFile(std::string& outError) const {
    outError.clear();
    if (modelDir_.empty()) {
        outError = "当前未加载模型";
        return false;
    }
    Json sets = Json::array();
    for (const auto& ts : textureSets_) {
        sets.push_back(TextureSetToJson(ts));
    }
    const Json root = {
        {"version", 1},
        {"consentAcknowledged", consentAcknowledged_},
        {"activeTextureSetId", activeTextureSetId_},
        {"hotkeySettings", ModelHotkeySettingsToJson(hotkeySettings_)},
        {"textureSets", sets}
    };
    const std::string content = root.dump(2);
    const fs::path indexPath = PathFromUtf8(GetModelPresetsDir()) / "presets_index.json";
    return WriteBytesAtomic(Utf8FromPath(indexPath), content.data(), content.size(), outError);
}

bool PresetManager::SetConsentRemembered(bool acknowledged, std::string& outError) {
    consentAcknowledged_ = acknowledged;
    if (modelDir_.empty()) return true;
    return SaveModelIndexFile(outError);
}

bool PresetManager::SetActiveTextureSetId(const std::string& id, std::string& outError) {
    activeTextureSetId_ = id;
    if (modelDir_.empty()) return true;
    return SaveModelIndexFile(outError);
}

bool PresetManager::SetHotkeySettings(const ModelHotkeySettings& settings, std::string& outError) {
    hotkeySettings_ = settings;
    if (modelDir_.empty()) return true;
    return SaveModelIndexFile(outError);
}

const TextureSetEntry* PresetManager::FindTextureSet(const std::string& id) const {
    for (const auto& ts : textureSets_) {
        if (ts.id == id) return &ts;
    }
    return nullptr;
}

bool PresetManager::UpsertTextureSet(TextureSetEntry entry, TextureSetEntry& outSaved, std::string& outError) {
    outError.clear();
    if (modelDir_.empty()) {
        outError = "当前未加载模型";
        return false;
    }
    entry.name = TrimCopy(entry.name);
    if (entry.name.empty()) {
        outError = "纹理集名称不能为空";
        return false;
    }
    if (!IsSafeId(entry.id)) {
        entry.id = GenerateNewTextureSetId();
    }
    const std::string now = CurrentTimestampIso();
    if (entry.createdAt.empty()) entry.createdAt = now;
    entry.updatedAt = now;

    bool replaced = false;
    for (auto& ex : textureSets_) {
        if (ex.id == entry.id) {
            if (!ex.createdAt.empty()) entry.createdAt = ex.createdAt;
            ex = entry;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        textureSets_.push_back(entry);
    }

    // Also mirror recipe.json inside the preset folder for portability
    const std::string setDir = GetTextureSetDir(entry.id);
    if (!setDir.empty()) {
        std::string recipeErr;
        const std::string recipeStr = TextureSetToJson(entry).dump(2);
        WriteBytesAtomic(Utf8FromPath(PathFromUtf8(setDir) / "recipe.json"),
                         recipeStr.data(), recipeStr.size(), recipeErr);
    }

    outSaved = entry;
    return SaveModelIndexFile(outError);
}

bool PresetManager::RenameTextureSet(const std::string& id, const std::string& name, const std::string& note, std::string& outError) {
    outError.clear();
    const std::string trimmed = TrimCopy(name);
    if (trimmed.empty()) {
        outError = "纹理集名称不能为空";
        return false;
    }
    for (auto& ts : textureSets_) {
        if (ts.id == id) {
            ts.name = trimmed;
            ts.note = note;
            ts.updatedAt = CurrentTimestampIso();
            return SaveModelIndexFile(outError);
        }
    }
    outError = "未找到指定的纹理集";
    return false;
}

bool PresetManager::UpdateTextureSetHotkey(const std::string& id, const HotkeyBinding& hb, std::string& outError) {
    outError.clear();
    for (auto& ts : textureSets_) {
        if (ts.id == id) {
            ts.hotkey = hb;
            return SaveModelIndexFile(outError);
        }
    }
    outError = "未找到指定的纹理集";
    return false;
}

bool PresetManager::DeleteTextureSet(const std::string& id, std::string& outError) {
    outError.clear();
    if (!IsSafeId(id)) {
        outError = "无效的纹理集 ID";
        return false;
    }
    const auto oldSize = textureSets_.size();
    textureSets_.erase(std::remove_if(textureSets_.begin(), textureSets_.end(),
                                      [&](const TextureSetEntry& ts) { return ts.id == id; }),
                       textureSets_.end());
    if (textureSets_.size() == oldSize) {
        outError = "未找到指定的纹理集";
        return false;
    }
    if (activeTextureSetId_ == id) {
        activeTextureSetId_.clear();
    }
    const std::string setDir = GetTextureSetDir(id);
    if (!setDir.empty()) {
        std::error_code ec;
        fs::remove_all(PathFromUtf8(setDir), ec);
    }
    return SaveModelIndexFile(outError);
}

std::vector<std::pair<std::string, HotkeyBinding>> PresetManager::CollectAllHotkeyBindings() const {
    std::vector<std::pair<std::string, HotkeyBinding>> out;
    out.emplace_back(kTargetOriginal, hotkeySettings_.restoreOriginalHotkey);
    out.emplace_back(kTargetCycle, hotkeySettings_.cycleNextHotkey);
    for (const auto& ts : textureSets_) {
        out.emplace_back(ts.id, ts.hotkey);
    }
    return out;
}

std::string PresetManager::FindTargetForVtsHotkey(const std::string& vtsHotkeyId) const {
    if (vtsHotkeyId.empty()) return {};
    if (hotkeySettings_.restoreOriginalHotkey.vtsHotkeyId == vtsHotkeyId) return kTargetOriginal;
    if (hotkeySettings_.cycleNextHotkey.vtsHotkeyId == vtsHotkeyId) return kTargetCycle;
    for (const auto& ts : textureSets_) {
        if (ts.hotkey.vtsHotkeyId == vtsHotkeyId) return ts.id;
    }
    return {};
}

std::string PresetManager::ComputeCycleNextTargetId() const {
    if (textureSets_.empty()) return kTargetOriginal;
    if (activeTextureSetId_.empty() || activeTextureSetId_ == kTargetOriginal) {
        return textureSets_.front().id;
    }
    for (std::size_t i = 0; i < textureSets_.size(); ++i) {
        if (textureSets_[i].id == activeTextureSetId_) {
            if (i + 1 < textureSets_.size()) return textureSets_[i + 1].id;
            return kTargetOriginal;
        }
    }
    return textureSets_.front().id;
}

} // namespace vts_grad
