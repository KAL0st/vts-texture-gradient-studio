#include "HotkeyUtils.hpp"

#include <unordered_set>

namespace vts_grad {

namespace {

// Portable Win32 VK_* constants so HotkeyUtils also compiles & tests cleanly on Linux.
constexpr uint32_t kVkBack       = 0x08;
constexpr uint32_t kVkTab        = 0x09;
constexpr uint32_t kVkReturn     = 0x0D;
constexpr uint32_t kVkShift      = 0x10;
constexpr uint32_t kVkControl    = 0x11;
constexpr uint32_t kVkMenu       = 0x12; // Alt
constexpr uint32_t kVkPause      = 0x13;
constexpr uint32_t kVkEscape     = 0x1B;
constexpr uint32_t kVkSpace      = 0x20;
constexpr uint32_t kVkPrior      = 0x21; // PageUp
constexpr uint32_t kVkNext       = 0x22; // PageDown
constexpr uint32_t kVkEnd        = 0x23;
constexpr uint32_t kVkHome       = 0x24;
constexpr uint32_t kVkLeft       = 0x25;
constexpr uint32_t kVkUp         = 0x26;
constexpr uint32_t kVkRight      = 0x27;
constexpr uint32_t kVkDown       = 0x28;
constexpr uint32_t kVkInsert     = 0x2D;
constexpr uint32_t kVkDelete     = 0x2E;
constexpr uint32_t kVkLWin       = 0x5B;
constexpr uint32_t kVkRWin       = 0x5C;
constexpr uint32_t kVkNumpad0    = 0x60;
constexpr uint32_t kVkNumpad9    = 0x69;
constexpr uint32_t kVkMultiply   = 0x6A;
constexpr uint32_t kVkAdd        = 0x6B;
constexpr uint32_t kVkSubtract   = 0x6D;
constexpr uint32_t kVkDecimal    = 0x6E;
constexpr uint32_t kVkDivide     = 0x6F;
constexpr uint32_t kVkF1         = 0x70;
constexpr uint32_t kVkF24        = 0x87;
constexpr uint32_t kVkLShift     = 0xA0;
constexpr uint32_t kVkRMenu      = 0xA5;
constexpr uint32_t kVkOem1       = 0xBA; // ;:
constexpr uint32_t kVkOemPlus    = 0xBB; // =+
constexpr uint32_t kVkOemComma   = 0xBC; // ,<
constexpr uint32_t kVkOemMinus   = 0xBD; // -_
constexpr uint32_t kVkOemPeriod  = 0xBE; // .>
constexpr uint32_t kVkOem2       = 0xBF; // /?
constexpr uint32_t kVkOem3       = 0xC0; // `~
constexpr uint32_t kVkOem4       = 0xDB; // [{
constexpr uint32_t kVkOem5       = 0xDC; // \|
constexpr uint32_t kVkOem6       = 0xDD; // ]}
constexpr uint32_t kVkOem7       = 0xDE; // '"

} // namespace

bool IsModifierOnlyVk(uint32_t vkCode) {
    return vkCode == kVkShift || vkCode == kVkControl || vkCode == kVkMenu ||
           vkCode == kVkLWin || vkCode == kVkRWin ||
           (vkCode >= kVkLShift && vkCode <= kVkRMenu);
}

bool IsFunctionOrNumpadKey(uint32_t vkCode) {
    return (vkCode >= kVkF1 && vkCode <= kVkF24) ||
           (vkCode >= kVkNumpad0 && vkCode <= kVkDivide);
}

std::string VkCodeToName(uint32_t vkCode) {
    if (vkCode >= '0' && vkCode <= '9') return std::string(1, static_cast<char>(vkCode));
    if (vkCode >= 'A' && vkCode <= 'Z') return std::string(1, static_cast<char>(vkCode));
    if (vkCode >= kVkF1 && vkCode <= kVkF24) {
        return "F" + std::to_string(vkCode - kVkF1 + 1);
    }
    if (vkCode >= kVkNumpad0 && vkCode <= kVkNumpad9) {
        return "Num" + std::to_string(vkCode - kVkNumpad0);
    }
    switch (vkCode) {
    case kVkMultiply:  return "Num*";
    case kVkAdd:       return "Num+";
    case kVkSubtract:  return "Num-";
    case kVkDecimal:   return "Num.";
    case kVkDivide:    return "Num/";
    case kVkSpace:     return "Space";
    case kVkBack:      return "Backspace";
    case kVkTab:       return "Tab";
    case kVkReturn:    return "Enter";
    case kVkPause:     return "Pause";
    case kVkInsert:    return "Insert";
    case kVkDelete:    return "Delete";
    case kVkHome:      return "Home";
    case kVkEnd:       return "End";
    case kVkPrior:     return "PageUp";
    case kVkNext:      return "PageDown";
    case kVkLeft:      return "Left";
    case kVkUp:        return "Up";
    case kVkRight:     return "Right";
    case kVkDown:      return "Down";
    case kVkOem1:      return ";";
    case kVkOemPlus:   return "=";
    case kVkOemComma:  return ",";
    case kVkOemMinus:  return "-";
    case kVkOemPeriod: return ".";
    case kVkOem2:      return "/";
    case kVkOem3:      return "`";
    case kVkOem4:      return "[";
    case kVkOem5:      return "\\";
    case kVkOem6:      return "]";
    case kVkOem7:      return "'";
    default:           return vkCode ? ("VK_" + std::to_string(vkCode)) : "";
    }
}

uint32_t WebCodeToVkCode(const std::string& webCode) {
    if (webCode.size() == 6 && webCode.rfind("Digit", 0) == 0 &&
        webCode[5] >= '0' && webCode[5] <= '9') {
        return static_cast<uint32_t>(webCode[5]);
    }
    if (webCode.size() == 4 && webCode.rfind("Key", 0) == 0 &&
        webCode[3] >= 'A' && webCode[3] <= 'Z') {
        return static_cast<uint32_t>(webCode[3]);
    }
    if (webCode.size() >= 2 && webCode[0] == 'F') {
        const std::string numStr = webCode.substr(1);
        bool allDigits = !numStr.empty();
        for (char c : numStr) if (c < '0' || c > '9') { allDigits = false; break; }
        if (allDigits) {
            const int n = std::atoi(numStr.c_str());
            if (n >= 1 && n <= 24) return kVkF1 + static_cast<uint32_t>(n - 1);
        }
    }
    if (webCode.size() == 7 && webCode.rfind("Numpad", 0) == 0 &&
        webCode[6] >= '0' && webCode[6] <= '9') {
        return kVkNumpad0 + static_cast<uint32_t>(webCode[6] - '0');
    }
    static const std::unordered_map<std::string, uint32_t> kMap = {
        {"NumpadMultiply", kVkMultiply},
        {"NumpadAdd",      kVkAdd},
        {"NumpadSubtract", kVkSubtract},
        {"NumpadDecimal",  kVkDecimal},
        {"NumpadDivide",   kVkDivide},
        {"Space",          kVkSpace},
        {"Backspace",      kVkBack},
        {"Tab",            kVkTab},
        {"Enter",          kVkReturn},
        {"Pause",          kVkPause},
        {"Insert",         kVkInsert},
        {"Delete",         kVkDelete},
        {"Home",           kVkHome},
        {"End",            kVkEnd},
        {"PageUp",         kVkPrior},
        {"PageDown",       kVkNext},
        {"ArrowLeft",      kVkLeft},
        {"ArrowUp",        kVkUp},
        {"ArrowRight",     kVkRight},
        {"ArrowDown",      kVkDown},
        {"Semicolon",      kVkOem1},
        {"Equal",          kVkOemPlus},
        {"Comma",          kVkOemComma},
        {"Minus",          kVkOemMinus},
        {"Period",         kVkOemPeriod},
        {"Slash",          kVkOem2},
        {"Backquote",      kVkOem3},
        {"BracketLeft",    kVkOem4},
        {"Backslash",      kVkOem5},
        {"BracketRight",   kVkOem6},
        {"Quote",          kVkOem7},
    };
    const auto it = kMap.find(webCode);
    return it != kMap.end() ? it->second : 0u;
}

bool IsValidGlobalHotkey(uint32_t modifiers, uint32_t vkCode, std::string& outReason) {
    outReason.clear();
    if (vkCode == 0 || IsModifierOnlyVk(vkCode)) {
        outReason = "请按下一个有效的主按键";
        return false;
    }
    if (vkCode == kVkEscape) {
        outReason = "Esc 键不可绑定为全局快捷键";
        return false;
    }
    const uint32_t cleanMods = modifiers & (kModAlt | kModCtrl | kModShift | kModWin);
    if (cleanMods == 0 && !IsFunctionOrNumpadKey(vkCode)) {
        outReason = "字母/数字键请搭配 Ctrl / Alt / Shift 组合使用（功能键 F1-F12 与小键盘可直接单键绑定）";
        return false;
    }
    return true;
}

std::string FormatHotkeyText(uint32_t modifiers, uint32_t vkCode) {
    if (vkCode == 0) return {};
    std::string out;
    if (modifiers & kModCtrl)  out += "Ctrl+";
    if (modifiers & kModAlt)   out += "Alt+";
    if (modifiers & kModShift) out += "Shift+";
    if (modifiers & kModWin)   out += "Win+";
    out += VkCodeToName(vkCode);
    return out;
}

nlohmann::json HotkeyBindingToJson(const HotkeyBinding& hb) {
    const uint32_t cleanMods = hb.modifiers & (kModAlt | kModCtrl | kModShift | kModWin);
    const std::string disp = hb.vkCode ? FormatHotkeyText(cleanMods, hb.vkCode) : "";
    return {
        {"enabled", hb.enabled && hb.vkCode != 0},
        {"modifiers", cleanMods},
        {"vkCode", hb.vkCode},
        {"displayText", disp},
        {"vtsHotkeyId", hb.vtsHotkeyId},
        {"vtsHotkeyName", hb.vtsHotkeyName}
    };
}

HotkeyBinding JsonToHotkeyBinding(const nlohmann::json& j) {
    HotkeyBinding hb;
    if (!j.is_object()) return hb;
    hb.modifiers = j.value("modifiers", 0u) & (kModAlt | kModCtrl | kModShift | kModWin);
    hb.vkCode = j.value("vkCode", 0u);
    if (hb.vkCode == 0 && j.contains("webCode") && j["webCode"].is_string()) {
        hb.vkCode = WebCodeToVkCode(j["webCode"].get<std::string>());
    }
    hb.enabled = j.value("enabled", hb.vkCode != 0) && (hb.vkCode != 0);
    hb.displayText = hb.vkCode ? FormatHotkeyText(hb.modifiers, hb.vkCode) : "";
    hb.vtsHotkeyId = j.value("vtsHotkeyId", "");
    hb.vtsHotkeyName = j.value("vtsHotkeyName", "");
    return hb;
}

nlohmann::json HotkeyStatusToJson(const HotkeyStatus& st) {
    return {
        {"targetKey", st.targetKey},
        {"displayText", st.displayText},
        {"active", st.active},
        {"registered", st.registered},
        {"error", st.error}
    };
}

#ifdef _WIN32
void GlobalHotkeyRegistry::UnregisterAll(HWND hwnd) {
    std::lock_guard<std::mutex> lk(mu_);
    if (hwnd) {
        for (const auto& item : items_) {
            UnregisterHotKey(hwnd, item.id);
        }
    }
    items_.clear();
    statuses_.clear();
}

void GlobalHotkeyRegistry::Sync(HWND hwnd,
                                bool masterEnabled,
                                const std::vector<std::pair<std::string, HotkeyBinding>>& bindings) {
    std::lock_guard<std::mutex> lk(mu_);
    if (hwnd) {
        for (const auto& item : items_) {
            UnregisterHotKey(hwnd, item.id);
        }
    }
    items_.clear();
    statuses_.clear();

    std::unordered_set<uint64_t> usedCombos;
    int nextId = 1001;

    for (const auto& [targetKey, hb] : bindings) {
        HotkeyStatus st;
        st.targetKey = targetKey;
        const uint32_t mods = hb.modifiers & (kModAlt | kModCtrl | kModShift | kModWin);
        st.displayText = hb.vkCode ? FormatHotkeyText(mods, hb.vkCode) : "";
        st.active = hb.HasGlobalKey();

        if (!hb.HasGlobalKey()) {
            statuses_.push_back(std::move(st));
            continue;
        }
        if (!masterEnabled) {
            st.error = "全局快捷键总开关已暂停";
            statuses_.push_back(std::move(st));
            continue;
        }
        std::string validErr;
        if (!IsValidGlobalHotkey(mods, hb.vkCode, validErr)) {
            st.error = validErr;
            statuses_.push_back(std::move(st));
            continue;
        }
        const uint64_t comboKey = (static_cast<uint64_t>(mods) << 32) | static_cast<uint64_t>(hb.vkCode);
        if (!usedCombos.insert(comboKey).second) {
            st.error = "与本插件内其他快捷键重复";
            statuses_.push_back(std::move(st));
            continue;
        }
        if (!hwnd) {
            st.error = "桌面窗口未初始化（无界面模式下不支持系统全局快捷键）";
            statuses_.push_back(std::move(st));
            continue;
        }
        const int winId = nextId++;
        const UINT regMods = static_cast<UINT>(mods) | MOD_NOREPEAT;
        if (RegisterHotKey(hwnd, winId, regMods, static_cast<UINT>(hb.vkCode))) {
            st.registered = true;
            items_.push_back({winId, targetKey, st.displayText});
        } else {
            const DWORD err = GetLastError();
            st.error = (err == ERROR_HOTKEY_ALREADY_REGISTERED)
                ? "快捷键已被系统或其他软件占用"
                : ("注册失败 (Win32 error " + std::to_string(err) + ")");
        }
        statuses_.push_back(std::move(st));
    }
}

bool GlobalHotkeyRegistry::Resolve(int winHotkeyId, std::string& outTargetKey, std::string& outDisplayText) const {
    std::lock_guard<std::mutex> lk(mu_);
    for (const auto& item : items_) {
        if (item.id == winHotkeyId) {
            outTargetKey = item.targetKey;
            outDisplayText = item.displayText;
            return true;
        }
    }
    return false;
}

std::vector<HotkeyStatus> GlobalHotkeyRegistry::GetStatuses() const {
    std::lock_guard<std::mutex> lk(mu_);
    return statuses_;
}

int GlobalHotkeyRegistry::GetRegisteredCount() const {
    std::lock_guard<std::mutex> lk(mu_);
    return static_cast<int>(items_.size());
}
#endif

} // namespace vts_grad
