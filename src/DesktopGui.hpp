#pragma once

#include "AppController.hpp"
#include "HotkeyUtils.hpp"

#include <atomic>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace vts_grad {

class DesktopGui {
public:
    DesktopGui(AppController& app, std::atomic<bool>& runningFlag);
    ~DesktopGui();

#ifdef _WIN32
    bool Create(bool startMinimized);
    int RunMessageLoop();
    void RequestRefreshUi();
    void RequestSyncHotkeys();
    void SyncHotkeysNow();
    void RequestQuit();
    void OpenWebEditorInBrowser();
    HWND GetHwnd() const { return hwnd_; }
#endif

private:
#ifdef _WIN32
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void CreateControls();
    void LayoutControls(int clientW, int clientH);
    void RefreshUiFromSnapshot();
    void SyncGlobalHotkeysOnUiThread();
    void SetupTrayIcon();
    void UpdateTrayTooltip(const std::string& activeName);
    void RemoveTrayIcon();
    void ShowTrayContextMenu();

    void OnHotkeyPressed(int winHotkeyId);
    void OnApplySelectedRow();
    void OnEditSelectedRowHotkey();
    void OnEditCycleHotkey();
    void OnRestoreOriginal();
    void OnConnectVts();
    void OnSyncVtsModel();
    void OnBrowseModel();
    void OnGrantConsentDialog();
    void OnToggleCheckboxes();

    bool ShowHotkeyCaptureDialog(const std::string& titleLabel,
                                 const HotkeyBinding& current,
                                 const std::vector<VtsHotkeyInfo>& vtsHotkeys,
                                 HotkeyBinding& outResult);

    int Scale(int logicalPx) const;
    static HICON CreateStudioIcon();

    AppController& app_;
    std::atomic<bool>& running_;
    GlobalHotkeyRegistry hotkeyRegistry_;

    HWND hwnd_ = nullptr;
    HFONT fontUi_ = nullptr;
    HFONT fontBold_ = nullptr;
    HFONT fontMono_ = nullptr;
    HICON hIcon_ = nullptr;
    NOTIFYICONDATAW nid_{};
    bool trayAdded_ = false;
    bool forceExit_ = false;
    bool updatingChecks_ = false;
    int dpi_ = 96;

    // Controls
    HWND grpStatus_ = nullptr;
    HWND lblVtsStatus_ = nullptr;
    HWND lblModelStatus_ = nullptr;
    HWND btnOpenWeb_ = nullptr;
    HWND btnConnect_ = nullptr;
    HWND btnSync_ = nullptr;
    HWND btnBrowse_ = nullptr;
    HWND btnConsent_ = nullptr;

    HWND grpSets_ = nullptr;
    HWND listSets_ = nullptr;
    HWND btnApplySet_ = nullptr;
    HWND btnBindHotkey_ = nullptr;
    HWND btnRestoreOrig_ = nullptr;
    HWND btnBindCycle_ = nullptr;

    HWND grpOpts_ = nullptr;
    HWND chkGlobalHk_ = nullptr;
    HWND chkVtsEventHk_ = nullptr;
    HWND chkAutoReload_ = nullptr;
    HWND chkMinToTray_ = nullptr;
    HWND chkAutoOpenWeb_ = nullptr;

    HWND grpLog_ = nullptr;
    HWND editLog_ = nullptr;
    HWND lblFooter_ = nullptr;

    // Cached current list row IDs matching ListView rows
    std::vector<GuiTextureSetRow> currentRows_;
    std::vector<VtsHotkeyInfo> currentVtsHotkeys_;
    HotkeyBinding currentCycleHotkey_;
#endif
};

} // namespace vts_grad
