#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace vts_grad {

// Matches Win32 RegisterHotKey MOD_* constants directly.
constexpr uint32_t kModAlt   = 0x0001u;
constexpr uint32_t kModCtrl  = 0x0002u;
constexpr uint32_t kModShift = 0x0004u;
constexpr uint32_t kModWin   = 0x0008u;

struct HotkeyBinding {
    bool enabled = false;
    uint32_t modifiers = 0;
    uint32_t vkCode = 0;
    std::string displayText;
    std::string vtsHotkeyId;
    std::string vtsHotkeyName;

    bool HasGlobalKey() const { return enabled && vkCode != 0; }
    bool HasVtsHotkey() const { return !vtsHotkeyId.empty(); }
};

struct HotkeyStatus {
    std::string targetKey;
    std::string displayText;
    bool active = false;
    bool registered = false;
    std::string error;
};

std::string VkCodeToName(uint32_t vkCode);
uint32_t WebCodeToVkCode(const std::string& webCode);
bool IsModifierOnlyVk(uint32_t vkCode);
bool IsFunctionOrNumpadKey(uint32_t vkCode);
bool IsValidGlobalHotkey(uint32_t modifiers, uint32_t vkCode, std::string& outReason);
std::string FormatHotkeyText(uint32_t modifiers, uint32_t vkCode);

nlohmann::json HotkeyBindingToJson(const HotkeyBinding& hb);
HotkeyBinding JsonToHotkeyBinding(const nlohmann::json& j);
nlohmann::json HotkeyStatusToJson(const HotkeyStatus& st);

#ifdef _WIN32
class GlobalHotkeyRegistry {
public:
    GlobalHotkeyRegistry() = default;
    ~GlobalHotkeyRegistry() = default;

    // Must be called on the thread that owns hwnd.
    void Sync(HWND hwnd,
              bool masterEnabled,
              const std::vector<std::pair<std::string, HotkeyBinding>>& bindings);

    void UnregisterAll(HWND hwnd);

    bool Resolve(int winHotkeyId, std::string& outTargetKey, std::string& outDisplayText) const;
    std::vector<HotkeyStatus> GetStatuses() const;
    int GetRegisteredCount() const;

private:
    struct RegisteredItem {
        int id = 0;
        std::string targetKey;
        std::string displayText;
    };

    mutable std::mutex mu_;
    std::vector<RegisteredItem> items_;
    std::vector<HotkeyStatus> statuses_;
};
#endif

} // namespace vts_grad
