#pragma once

#include "AppController.hpp"
#include "HotkeyUtils.hpp"

#include <atomic>
#include <memory>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#ifdef VTS_GRAD_HAS_WEBVIEW2
struct ICoreWebView2Controller;
struct ICoreWebView2;
#endif
#endif

namespace vts_grad {

class DesktopGui {
public:
    DesktopGui(AppController& app, std::atomic<bool>& runningFlag);
    ~DesktopGui();

#ifdef _WIN32
    bool Create(bool startMinimized, bool preferClassicGui = false, bool allowDevTools = false);
    int RunMessageLoop();
    void RequestRefreshUi();
    void RequestSyncHotkeys();
    void SyncHotkeysNow();
    void RequestQuit();
    void RequestHideToTray();
    void OpenWebEditorInBrowser();
    bool IsWebViewMode() const { return webViewMode_; }
    HWND GetHwnd() const { return hwnd_; }
#endif

private:
#ifdef _WIN32
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void ApplyDarkTitleBar(bool enabled);
    void ShowFromTray();
    void HideToTray();
#ifdef VTS_GRAD_HAS_WEBVIEW2
    bool TryLoadWebView2Loader();
    void InitWebView2Async();
    void UpdateWebViewBounds();
    void ShutdownWebView2();
    void FallbackToClassicControls(const std::string& reason);
#endif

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
    std::shared_ptr<std::atomic<bool>> aliveToken_ = std::make_shared<std::atomic<bool>>(true);

    HWND hwnd_ = nullptr;
    HFONT fontUi_ = nullptr;
    HFONT fontBold_ = nullptr;
    HFONT fontMono_ = nullptr;
    HICON hIcon_ = nullptr;
    HBRUSH darkBgBrush_ = nullptr;
    NOTIFYICONDATAW nid_{};
    bool trayAdded_ = false;
    bool forceExit_ = false;
    bool updatingChecks_ = false;
    bool webViewMode_ = false;
    bool allowDevTools_ = false;
    bool classicControlsCreated_ = false;
    bool comInitialized_ = false;
    int dpi_ = 96;

#ifdef VTS_GRAD_HAS_WEBVIEW2
    HMODULE webviewLoaderMod_ = nullptr;
    void* createWebView2EnvProc_ = nullptr;
    ICoreWebView2Controller* webviewController_ = nullptr;
    ICoreWebView2* webview_ = nullptr;
#endif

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
