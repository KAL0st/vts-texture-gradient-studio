#include "DesktopGui.hpp"

#ifdef _WIN32

#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#ifdef VTS_GRAD_HAS_WEBVIEW2
#include <objbase.h>
#include <shlobj.h>
#include <WebView2.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <functional>
#include <sstream>
#include <thread>

namespace vts_grad {
namespace {

constexpr UINT WM_APP_REFRESH_UI   = WM_APP + 101;
constexpr UINT WM_APP_SYNC_HOTKEYS = WM_APP + 102;
constexpr UINT WM_APP_TRAY         = WM_APP + 103;
constexpr UINT WM_APP_QUIT_NOW     = WM_APP + 104;
constexpr UINT WM_APP_HIDE_TRAY    = WM_APP + 105;

#ifdef VTS_GRAD_HAS_WEBVIEW2
using CreateWebView2EnvFn = HRESULT(STDAPICALLTYPE*)(
    PCWSTR browserExecutableFolder,
    PCWSTR userDataFolder,
    ICoreWebView2EnvironmentOptions* environmentOptions,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* environmentCreatedHandler);

class EnvCompletedHandler final : public ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler {
public:
    using Callback = std::function<HRESULT(HRESULT, ICoreWebView2Environment*)>;
    explicit EnvCompletedHandler(Callback cb) : cb_(std::move(cb)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler) {
            *ppv = static_cast<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = --ref_;
        if (n == 0) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, ICoreWebView2Environment* createdEnvironment) override {
        return cb_ ? cb_(errorCode, createdEnvironment) : S_OK;
    }

private:
    std::atomic<ULONG> ref_{1};
    Callback cb_;
};

class ControllerCompletedHandler final : public ICoreWebView2CreateCoreWebView2ControllerCompletedHandler {
public:
    using Callback = std::function<HRESULT(HRESULT, ICoreWebView2Controller*)>;
    explicit ControllerCompletedHandler(Callback cb) : cb_(std::move(cb)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler) {
            *ppv = static_cast<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = --ref_;
        if (n == 0) delete this;
        return n;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, ICoreWebView2Controller* createdController) override {
        return cb_ ? cb_(errorCode, createdController) : S_OK;
    }

private:
    std::atomic<ULONG> ref_{1};
    Callback cb_;
};

std::wstring GetExeDirW() {
    wchar_t buf[MAX_PATH * 4]{};
    const DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (len == 0) return {};
    return std::filesystem::path(buf).parent_path().wstring();
}

std::wstring GetWebView2UserDataFolder() {
    wchar_t localAppData[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, localAppData))) {
        std::filesystem::path dir = std::filesystem::path(localAppData) / L"VtsTextureGradientStudio" / L"WebView2";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (!ec) return dir.wstring();
    }
    wchar_t tmpDir[MAX_PATH]{};
    if (GetTempPathW(static_cast<DWORD>(std::size(tmpDir)), tmpDir) > 0) {
        std::filesystem::path dir = std::filesystem::path(tmpDir) / L"VtsTextureGradientStudio" / L"WebView2";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        return dir.wstring();
    }
    return {};
}
#endif

enum ControlIds : int {
    IDC_BTN_OPEN_WEB     = 2001,
    IDC_BTN_CONNECT      = 2002,
    IDC_BTN_SYNC         = 2003,
    IDC_BTN_BROWSE       = 2004,
    IDC_BTN_CONSENT      = 2005,
    IDC_LIST_SETS        = 2010,
    IDC_BTN_APPLY_SET    = 2011,
    IDC_BTN_BIND_HOTKEY  = 2012,
    IDC_BTN_RESTORE_ORIG = 2013,
    IDC_BTN_BIND_CYCLE   = 2014,
    IDC_CHK_GLOBAL_HK    = 2020,
    IDC_CHK_VTS_EVENT_HK = 2021,
    IDC_CHK_AUTO_RELOAD  = 2022,
    IDC_CHK_MIN_TO_TRAY  = 2023,
    IDC_CHK_AUTO_OPEN    = 2024,
    IDC_EDIT_LOG         = 2030,

    // Tray menu commands
    IDM_TRAY_SHOW        = 3001,
    IDM_TRAY_OPEN_WEB    = 3002,
    IDM_TRAY_TOGGLE_HK   = 3003,
    IDM_TRAY_CYCLE_NEXT  = 3004,
    IDM_TRAY_EXIT        = 3005,
    IDM_TRAY_SET_BASE    = 3100,

    // Hotkey capture dialog controls
    IDC_HK_CAPTURE_BOX   = 4001,
    IDC_HK_VTS_COMBO     = 4002,
    IDC_HK_STATUS_LBL    = 4003,
    IDC_HK_BTN_SAVE      = 4004,
    IDC_HK_BTN_CLEAR     = 4005,
    IDC_HK_BTN_CANCEL    = 4006
};

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string OpenModel3DialogForParent(HWND owner) {
    wchar_t fileBuf[4096]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Live2D Model (*.model3.json)\0*.model3.json\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
    ofn.lpstrTitle = L"选择 Live2D 模型文件 (.model3.json)";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) {
        return WideToUtf8(fileBuf);
    }
    return {};
}

// ---------- Native Win32 Modal Hotkey Capture Window ----------

struct HotkeyDialogState {
    HotkeyBinding binding;
    std::vector<VtsHotkeyInfo> vtsHotkeys;
    bool accepted = false;
    bool closed = false;
    HWND hwnd = nullptr;
    HWND lblCapture = nullptr;
    HWND lblWarn = nullptr;
    HWND comboVts = nullptr;
    HFONT fontUi = nullptr;
    HFONT fontBold = nullptr;
};

void RefreshHotkeyDialogText(HotkeyDialogState* st) {
    if (!st || !st->lblCapture) return;
    if (st->binding.HasGlobalKey()) {
        const std::wstring txt = L"已捕获快捷键: " + Utf8ToWide(st->binding.displayText) + L"  （直接按新组合键可替换）";
        SetWindowTextW(st->lblCapture, txt.c_str());
    } else {
        SetWindowTextW(st->lblCapture, L"请直接按下目标快捷键组合（如 Ctrl+Alt+1 / F8 / Num1）...");
    }
}

LRESULT CALLBACK HotkeyDialogWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<HotkeyDialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        st = static_cast<HotkeyDialogState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        st->hwnd = hwnd;
        return TRUE;
    }
    if (!st) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        const uint32_t vk = static_cast<uint32_t>(wParam);
        if (vk == VK_ESCAPE) {
            st->accepted = false;
            st->closed = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (IsModifierOnlyVk(vk)) {
            return 0;
        }
        uint32_t mods = 0;
        if (GetKeyState(VK_CONTROL) & 0x8000) mods |= kModCtrl;
        if (GetKeyState(VK_MENU) & 0x8000)    mods |= kModAlt;
        if (GetKeyState(VK_SHIFT) & 0x8000)   mods |= kModShift;
        if ((GetKeyState(VK_LWIN) & 0x8000) || (GetKeyState(VK_RWIN) & 0x8000)) mods |= kModWin;

        std::string reason;
        if (!IsValidGlobalHotkey(mods, vk, reason)) {
            SetWindowTextW(st->lblWarn, Utf8ToWide(reason).c_str());
            return 0;
        }
        st->binding.enabled = true;
        st->binding.modifiers = mods;
        st->binding.vkCode = vk;
        st->binding.displayText = FormatHotkeyText(mods, vk);
        SetWindowTextW(st->lblWarn, L"✓ 快捷键有效，点击「保存绑定」立即生效。");
        RefreshHotkeyDialogText(st);
        return 0;
    }
    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        if (id == IDC_HK_BTN_SAVE) {
            if (st->comboVts) {
                const int sel = static_cast<int>(SendMessageW(st->comboVts, CB_GETCURSEL, 0, 0));
                if (sel <= 0 || sel - 1 >= static_cast<int>(st->vtsHotkeys.size())) {
                    st->binding.vtsHotkeyId.clear();
                    st->binding.vtsHotkeyName.clear();
                } else {
                    const auto& hk = st->vtsHotkeys[static_cast<std::size_t>(sel - 1)];
                    st->binding.vtsHotkeyId = hk.hotkeyId;
                    st->binding.vtsHotkeyName = hk.name.empty() ? hk.type : hk.name;
                }
            }
            st->accepted = true;
            st->closed = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (id == IDC_HK_BTN_CLEAR) {
            st->binding.enabled = false;
            st->binding.modifiers = 0;
            st->binding.vkCode = 0;
            st->binding.displayText.clear();
            st->binding.vtsHotkeyId.clear();
            st->binding.vtsHotkeyName.clear();
            if (st->comboVts) SendMessageW(st->comboVts, CB_SETCURSEL, 0, 0);
            SetWindowTextW(st->lblWarn, L"已清空快捷键，点击「保存绑定」确认清除。");
            RefreshHotkeyDialogText(st);
            SetFocus(hwnd);
            return 0;
        }
        if (id == IDC_HK_BTN_CANCEL) {
            st->accepted = false;
            st->closed = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (id == IDC_HK_VTS_COMBO && HIWORD(wParam) == CBN_CLOSEUP) {
            SetFocus(hwnd);
        }
        break;
    }
    case WM_LBUTTONDOWN:
        SetFocus(hwnd);
        return 0;
    case WM_CLOSE:
        st->accepted = false;
        st->closed = true;
        DestroyWindow(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

DesktopGui::DesktopGui(AppController& app, std::atomic<bool>& runningFlag)
    : app_(app), running_(runningFlag) {}

DesktopGui::~DesktopGui() {
    if (aliveToken_) aliveToken_->store(false);
#ifdef VTS_GRAD_HAS_WEBVIEW2
    ShutdownWebView2();
    if (webviewLoaderMod_) {
        FreeLibrary(webviewLoaderMod_);
        webviewLoaderMod_ = nullptr;
        createWebView2EnvProc_ = nullptr;
    }
#endif
    RemoveTrayIcon();
    if (darkBgBrush_) DeleteObject(darkBgBrush_);
    if (fontUi_) DeleteObject(fontUi_);
    if (fontBold_) DeleteObject(fontBold_);
    if (fontMono_) DeleteObject(fontMono_);
    if (hIcon_) DestroyIcon(hIcon_);
#ifdef VTS_GRAD_HAS_WEBVIEW2
    if (comInitialized_) {
        CoUninitialize();
        comInitialized_ = false;
    }
#endif
}

void DesktopGui::ApplyDarkTitleBar(bool enabled) {
    if (!hwnd_) return;
    const BOOL val = enabled ? TRUE : FALSE;
    // 20 = DWMWA_USE_IMMERSIVE_DARK_MODE (Win10 20H1+/Win11), 19 = earlier Win10 builds
    if (FAILED(DwmSetWindowAttribute(hwnd_, 20, &val, sizeof(val)))) {
        DwmSetWindowAttribute(hwnd_, 19, &val, sizeof(val));
    }
}

void DesktopGui::ShowFromTray() {
    if (!hwnd_) return;
    ShowWindow(hwnd_, SW_SHOW);
    ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
#ifdef VTS_GRAD_HAS_WEBVIEW2
    if (webviewController_) {
        webviewController_->put_IsVisible(TRUE);
        UpdateWebViewBounds();
        webviewController_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }
#endif
}

void DesktopGui::HideToTray() {
    if (!hwnd_) return;
#ifdef VTS_GRAD_HAS_WEBVIEW2
    if (webviewController_) {
        webviewController_->put_IsVisible(FALSE);
    }
#endif
    ShowWindow(hwnd_, SW_HIDE);
}

#ifdef VTS_GRAD_HAS_WEBVIEW2
bool DesktopGui::TryLoadWebView2Loader() {
    if (createWebView2EnvProc_) return true;
    const std::wstring exeDir = GetExeDirW();
    if (!exeDir.empty()) {
        const std::wstring localDll = (std::filesystem::path(exeDir) / L"WebView2Loader.dll").wstring();
        webviewLoaderMod_ = LoadLibraryW(localDll.c_str());
    }
    if (!webviewLoaderMod_) {
        webviewLoaderMod_ = LoadLibraryW(L"WebView2Loader.dll");
    }
    if (!webviewLoaderMod_) return false;
    createWebView2EnvProc_ = reinterpret_cast<void*>(
        GetProcAddress(webviewLoaderMod_, "CreateCoreWebView2EnvironmentWithOptions"));
    if (!createWebView2EnvProc_) {
        FreeLibrary(webviewLoaderMod_);
        webviewLoaderMod_ = nullptr;
        return false;
    }
    return true;
}

void DesktopGui::UpdateWebViewBounds() {
    if (!webviewController_ || !hwnd_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    webviewController_->put_Bounds(rc);
}

void DesktopGui::ShutdownWebView2() {
    if (webview_) {
        webview_->Release();
        webview_ = nullptr;
    }
    if (webviewController_) {
        webviewController_->Close();
        webviewController_->Release();
        webviewController_ = nullptr;
    }
}

void DesktopGui::FallbackToClassicControls(const std::string& reason) {
    ShutdownWebView2();
    webViewMode_ = false;
    app_.AddLog("WebView2 初始化未启用（" + reason + "），已自动回退至经典桌面控制台并打开浏览器。");

    if (!hwnd_) return;
    ApplyDarkTitleBar(false);
    SetClassLongPtrW(hwnd_, GCLP_HBRBACKGROUND, reinterpret_cast<LONG_PTR>(reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1)));
    SetWindowTextW(hwnd_, L"VTS Texture Gradient Studio — 纹理预设与快捷键控制台");

    const int w = Scale(660);
    const int h = Scale(640);
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    const int px = wa.left + std::max(20, static_cast<int>((wa.right - wa.left - w) / 2));
    const int py = wa.top + std::max(20, static_cast<int>((wa.bottom - wa.top - h) / 2));
    SetWindowPos(hwnd_, nullptr, px, py, w, h, SWP_NOZORDER | SWP_FRAMECHANGED);

    if (!classicControlsCreated_) {
        CreateControls();
    }
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    LayoutControls(rc.right - rc.left, rc.bottom - rc.top);
    InvalidateRect(hwnd_, nullptr, TRUE);
    RefreshUiFromSnapshot();
    OpenWebEditorInBrowser();
}

void DesktopGui::InitWebView2Async() {
    auto createEnv = reinterpret_cast<CreateWebView2EnvFn>(createWebView2EnvProc_);
    if (!createEnv) {
        FallbackToClassicControls("缺少 WebView2Loader.dll");
        return;
    }

    const std::wstring userDataDir = GetWebView2UserDataFolder();
    const auto token = aliveToken_;

    auto* envHandler = new EnvCompletedHandler(
        [this, token](HRESULT envHr, ICoreWebView2Environment* env) -> HRESULT {
            if (!token->load() || !hwnd_ || !IsWindow(hwnd_)) return S_OK;
            if (FAILED(envHr) || !env) {
                std::ostringstream oss;
                oss << "Edge WebView2 Runtime 不可用 (0x" << std::hex << static_cast<unsigned long>(envHr) << ")";
                FallbackToClassicControls(oss.str());
                return S_OK;
            }

            auto* ctrlHandler = new ControllerCompletedHandler(
                [this, token](HRESULT ctrlHr, ICoreWebView2Controller* controller) -> HRESULT {
                    if (!token->load() || !hwnd_ || !IsWindow(hwnd_)) {
                        if (controller) controller->Close();
                        return S_OK;
                    }
                    if (FAILED(ctrlHr) || !controller) {
                        std::ostringstream oss;
                        oss << "创建 WebView2 视图失败 (0x" << std::hex << static_cast<unsigned long>(ctrlHr) << ")";
                        FallbackToClassicControls(oss.str());
                        return S_OK;
                    }

                    webviewController_ = controller;
                    webviewController_->AddRef();

                    if (FAILED(webviewController_->get_CoreWebView2(&webview_)) || !webview_) {
                        FallbackToClassicControls("获取 CoreWebView2 实例失败");
                        return S_OK;
                    }

                    // Match dark theme background (#111318) to avoid any white flash on startup
                    ICoreWebView2Controller2* ctrl2 = nullptr;
                    if (SUCCEEDED(webviewController_->QueryInterface(IID_ICoreWebView2Controller2, reinterpret_cast<void**>(&ctrl2))) && ctrl2) {
                        COREWEBVIEW2_COLOR bg{255, 17, 19, 24};
                        ctrl2->put_DefaultBackgroundColor(bg);
                        ctrl2->Release();
                    }

                    // Native desktop-app feel: disable browser context menus, zoom & accelerator keys
                    ICoreWebView2Settings* settings = nullptr;
                    if (SUCCEEDED(webview_->get_Settings(&settings)) && settings) {
                        settings->put_AreDefaultContextMenusEnabled(FALSE);
                        settings->put_IsStatusBarEnabled(FALSE);
                        settings->put_IsZoomControlEnabled(FALSE);
                        settings->put_AreDevToolsEnabled(allowDevTools_ ? TRUE : FALSE);

                        ICoreWebView2Settings3* settings3 = nullptr;
                        if (SUCCEEDED(settings->QueryInterface(IID_ICoreWebView2Settings3, reinterpret_cast<void**>(&settings3))) && settings3) {
                            settings3->put_AreBrowserAcceleratorKeysEnabled(FALSE);
                            settings3->Release();
                        }
                        settings->Release();
                    }

                    UpdateWebViewBounds();
                    const BOOL visibleNow = (IsWindowVisible(hwnd_) && !IsIconic(hwnd_)) ? TRUE : FALSE;
                    webviewController_->put_IsVisible(visibleNow);

                    const std::string targetUrl = app_.uiUrl + "/?desktop=1";
                    webview_->Navigate(Utf8ToWide(targetUrl).c_str());
                    app_.AddLog("一体化桌面工作台已就绪 (Edge WebView2)。");
                    RefreshUiFromSnapshot();
                    return S_OK;
                });

            const HRESULT hr = env->CreateCoreWebView2Controller(hwnd_, ctrlHandler);
            ctrlHandler->Release();
            if (FAILED(hr)) {
                FallbackToClassicControls("启动 WebView2 Controller 失败");
            }
            return S_OK;
        });

    const HRESULT hr = createEnv(nullptr,
                                 userDataDir.empty() ? nullptr : userDataDir.c_str(),
                                 nullptr,
                                 envHandler);
    envHandler->Release();
    if (FAILED(hr)) {
        std::ostringstream oss;
        oss << "未检测到 Edge WebView2 Runtime (0x" << std::hex << static_cast<unsigned long>(hr) << ")";
        FallbackToClassicControls(oss.str());
    }
}
#endif

int DesktopGui::Scale(int logicalPx) const {
    return MulDiv(logicalPx, dpi_, 96);
}

HICON DesktopGui::CreateStudioIcon() {
    constexpr int W = 32, H = 32;
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = W;
    bi.bV5Height = -H; // top-down
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask   = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask  = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    HDC hdc = GetDC(nullptr);
    void* bits = nullptr;
    HBITMAP hColor = CreateDIBSection(hdc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    HBITMAP hMask = CreateBitmap(W, H, 1, 1, nullptr);
    ReleaseDC(nullptr, hdc);

    if (!hColor || !hMask || !bits) {
        if (hColor) DeleteObject(hColor);
        if (hMask) DeleteObject(hMask);
        return LoadIconW(nullptr, IDI_APPLICATION);
    }

    auto* px = static_cast<uint32_t*>(bits);
    const float cx = (W - 1) * 0.5f;
    const float cy = (H - 1) * 0.5f;
    const float rOuter = 14.5f;
    const float rInner = 11.8f;

    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const float dx = x - cx;
            const float dy = y - cy;
            const float dist = std::sqrt(dx * dx + dy * dy);
            uint8_t r = 0, g = 0, b = 0, a = 0;
            if (dist <= rOuter) {
                const float t = std::clamp((static_cast<float>(x + y) / static_cast<float>(W + H - 2)), 0.0f, 1.0f);
                // Pink (#F472B6) -> Cyan (#5CB8D1)
                const float rr = 244.0f + (92.0f - 244.0f) * t;
                const float gg = 114.0f + (184.0f - 114.0f) * t;
                const float bb = 182.0f + (209.0f - 182.0f) * t;
                const float aa = std::clamp((rOuter - dist) * 1.4f, 0.0f, 1.0f);
                if (dist > rInner) {
                    // Crisp dark ring border
                    r = static_cast<uint8_t>(rr * 0.35f + 24.0f);
                    g = static_cast<uint8_t>(gg * 0.35f + 27.0f);
                    b = static_cast<uint8_t>(bb * 0.35f + 34.0f);
                } else {
                    // Inner highlight gloss
                    const float hi = std::max(0.0f, 1.0f - std::sqrt((dx + 3.5f) * (dx + 3.5f) + (dy + 3.5f) * (dy + 3.5f)) / 9.0f);
                    r = static_cast<uint8_t>(std::min(255.0f, rr + hi * 55.0f));
                    g = static_cast<uint8_t>(std::min(255.0f, gg + hi * 55.0f));
                    b = static_cast<uint8_t>(std::min(255.0f, bb + hi * 55.0f));
                }
                a = static_cast<uint8_t>(aa * 255.0f);
            }
            px[y * W + x] = (static_cast<uint32_t>(a) << 24) |
                            (static_cast<uint32_t>(r) << 16) |
                            (static_cast<uint32_t>(g) << 8) |
                            static_cast<uint32_t>(b);
        }
    }

    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = hColor;
    ii.hbmMask = hMask;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(hColor);
    DeleteObject(hMask);
    return icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

bool DesktopGui::Create(bool startMinimized, bool preferClassicGui, bool allowDevTools) {
    allowDevTools_ = allowDevTools;
    INITCOMMONCONTROLSEX icc{};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

#ifdef VTS_GRAD_HAS_WEBVIEW2
    if (!preferClassicGui) {
        const HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (SUCCEEDED(comHr)) {
            comInitialized_ = true;
        }
        if (TryLoadWebView2Loader()) {
            webViewMode_ = true;
        }
    }
#else
    (void)preferClassicGui;
#endif

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    hIcon_ = CreateStudioIcon();
    darkBgBrush_ = CreateSolidBrush(RGB(17, 19, 24));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &DesktopGui::StaticWndProc;
    wc.hInstance = hInst;
    wc.hIcon = hIcon_;
    wc.hIconSm = hIcon_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = webViewMode_ ? darkBgBrush_ : reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"VtsTextureGradientStudioMainWnd";
    RegisterClassExW(&wc);

    // Query system DPI
    HDC screenDc = GetDC(nullptr);
    if (screenDc) {
        dpi_ = GetDeviceCaps(screenDc, LOGPIXELSX);
        if (dpi_ < 96) dpi_ = 96;
        ReleaseDC(nullptr, screenDc);
    }

    RECT wa{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0)) {
        wa = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }
    const int workW = std::max(800, static_cast<int>(wa.right - wa.left));
    const int workH = std::max(600, static_cast<int>(wa.bottom - wa.top));

    const int w = webViewMode_
        ? std::min(Scale(1380), (workW * 92) / 100)
        : Scale(660);
    const int h = webViewMode_
        ? std::min(Scale(860), (workH * 92) / 100)
        : Scale(640);
    const int px = wa.left + std::max(20, (workW - w) / 2);
    const int py = wa.top + std::max(20, (workH - h) / 2);

    const wchar_t* title = webViewMode_
        ? L"VTS Texture Gradient Studio"
        : L"VTS Texture Gradient Studio — 纹理预设与快捷键控制台";

    hwnd_ = CreateWindowExW(
        0,
        wc.lpszClassName,
        title,
        WS_OVERLAPPEDWINDOW,
        px, py, w, h,
        nullptr, nullptr, hInst, this);
    if (!hwnd_) return false;

    fontUi_ = CreateFontW(-Scale(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                          DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    fontBold_ = CreateFontW(-Scale(14), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    fontMono_ = CreateFontW(-Scale(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

    SetupTrayIcon();
    SyncGlobalHotkeysOnUiThread();

    if (webViewMode_) {
        ApplyDarkTitleBar(true);
    } else {
        CreateControls();
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        LayoutControls(rc.right - rc.left, rc.bottom - rc.top);
        RefreshUiFromSnapshot();
    }

    if (!startMinimized) {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    } else {
        ShowWindow(hwnd_, SW_HIDE);
    }

#ifdef VTS_GRAD_HAS_WEBVIEW2
    if (webViewMode_) {
        InitWebView2Async();
    }
#endif
    return true;
}

int DesktopGui::RunMessageLoop() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

void DesktopGui::RequestRefreshUi() {
    if (hwnd_) PostMessageW(hwnd_, WM_APP_REFRESH_UI, 0, 0);
}

void DesktopGui::RequestSyncHotkeys() {
    if (hwnd_) PostMessageW(hwnd_, WM_APP_SYNC_HOTKEYS, 0, 0);
}

void DesktopGui::SyncHotkeysNow() {
    if (!hwnd_) return;
    DWORD_PTR res = 0;
    SendMessageTimeoutW(hwnd_, WM_APP_SYNC_HOTKEYS, 0, 0, SMTO_ABORTIFHUNG, 500, &res);
}

void DesktopGui::RequestQuit() {
    forceExit_ = true;
    if (hwnd_) PostMessageW(hwnd_, WM_APP_QUIT_NOW, 0, 0);
}

void DesktopGui::RequestHideToTray() {
    if (hwnd_) PostMessageW(hwnd_, WM_APP_HIDE_TRAY, 0, 0);
}

void DesktopGui::OpenWebEditorInBrowser() {
    const std::wstring wUrl = Utf8ToWide(app_.uiUrl);
    if (!wUrl.empty()) {
        ShellExecuteW(hwnd_, L"open", wUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

void DesktopGui::CreateControls() {
    if (classicControlsCreated_) return;
    classicControlsCreated_ = true;
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    auto makeCtrl = [&](const wchar_t* cls, const wchar_t* text, DWORD style, DWORD exStyle, int id, HFONT font) -> HWND {
        HWND c = CreateWindowExW(exStyle, cls, text, style | WS_CHILD | WS_VISIBLE,
                                 0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
        if (c && font) SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        return c;
    };

    // Section 1: VTS & Model Status
    grpStatus_ = makeCtrl(L"BUTTON", L" VTube Studio 连接与模型状态 ", BS_GROUPBOX, 0, 0, fontBold_);
    lblVtsStatus_ = makeCtrl(L"STATIC", L"VTS: 正在初始化...", SS_LEFT | SS_NOPREFIX, 0, 0, fontBold_);
    lblModelStatus_ = makeCtrl(L"STATIC", L"模型: 尚未加载模型", SS_LEFT | SS_NOPREFIX, 0, 0, fontUi_);
    btnOpenWeb_ = makeCtrl(L"BUTTON", L"打开渐变编辑器 (Web)", BS_DEFPUSHBUTTON, 0, IDC_BTN_OPEN_WEB, fontBold_);
    btnConnect_ = makeCtrl(L"BUTTON", L"连接 VTS", BS_PUSHBUTTON, 0, IDC_BTN_CONNECT, fontUi_);
    btnSync_ = makeCtrl(L"BUTTON", L"同步当前模型", BS_PUSHBUTTON, 0, IDC_BTN_SYNC, fontUi_);
    btnBrowse_ = makeCtrl(L"BUTTON", L"打开模型...", BS_PUSHBUTTON, 0, IDC_BTN_BROWSE, fontUi_);
    btnConsent_ = makeCtrl(L"BUTTON", L"确认须知解锁", BS_PUSHBUTTON, 0, IDC_BTN_CONSENT, fontUi_);

    // Section 2: Saved Texture Sets & Hotkey Switcher
    grpSets_ = makeCtrl(L"BUTTON", L" 已保存的纹理集 · 双击或在 VTS 内按快捷键一键切换 ", BS_GROUPBOX, 0, 0, fontBold_);
    listSets_ = makeCtrl(WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_BORDER | WS_TABSTOP,
                         0, IDC_LIST_SETS, fontUi_);
    SendMessageW(listSets_, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                 LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);

    auto addCol = [&](int idx, const wchar_t* title, int width) {
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        col.pszText = const_cast<wchar_t*>(title);
        col.cx = Scale(width);
        col.iSubItem = idx;
        SendMessageW(listSets_, LVM_INSERTCOLUMNW, static_cast<WPARAM>(idx), reinterpret_cast<LPARAM>(&col));
    };
    addCol(0, L"状态", 62);
    addCol(1, L"纹理集名称", 185);
    addCol(2, L"全局快捷键", 115);
    addCol(3, L"VTS热键联动", 120);
    addCol(4, L"注册状态", 110);

    btnApplySet_ = makeCtrl(L"BUTTON", L"立即切换应用", BS_PUSHBUTTON, 0, IDC_BTN_APPLY_SET, fontUi_);
    btnBindHotkey_ = makeCtrl(L"BUTTON", L"设置快捷键...", BS_PUSHBUTTON, 0, IDC_BTN_BIND_HOTKEY, fontUi_);
    btnRestoreOrig_ = makeCtrl(L"BUTTON", L"还原原始纹理", BS_PUSHBUTTON, 0, IDC_BTN_RESTORE_ORIG, fontUi_);
    btnBindCycle_ = makeCtrl(L"BUTTON", L"循环切换快捷键...", BS_PUSHBUTTON, 0, IDC_BTN_BIND_CYCLE, fontUi_);

    // Section 3: Hotkey & Background Options
    grpOpts_ = makeCtrl(L"BUTTON", L" 快捷键与后台驻留设置 ", BS_GROUPBOX, 0, 0, fontBold_);
    chkGlobalHk_ = makeCtrl(L"BUTTON", L"启用 Windows 全局快捷键（在 VTS 窗口内直接按键一键切换）",
                            BS_AUTOCHECKBOX | WS_TABSTOP, 0, IDC_CHK_GLOBAL_HK, fontUi_);
    chkVtsEventHk_ = makeCtrl(L"BUTTON", L"启用 VTS 内部热键事件联动（HotkeyTriggeredEvent）",
                              BS_AUTOCHECKBOX | WS_TABSTOP, 0, IDC_CHK_VTS_EVENT_HK, fontUi_);
    chkAutoReload_ = makeCtrl(L"BUTTON", L"切换纹理后自动热重载 VTube Studio",
                              BS_AUTOCHECKBOX | WS_TABSTOP, 0, IDC_CHK_AUTO_RELOAD, fontUi_);
    chkMinToTray_ = makeCtrl(L"BUTTON", L"关闭窗口时最小化到系统托盘（保持快捷键生效）",
                             BS_AUTOCHECKBOX | WS_TABSTOP, 0, IDC_CHK_MIN_TO_TRAY, fontUi_);
    chkAutoOpenWeb_ = makeCtrl(L"BUTTON", L"启动时自动打开 Web 渐变编辑器",
                               BS_AUTOCHECKBOX | WS_TABSTOP, 0, IDC_CHK_AUTO_OPEN, fontUi_);

    // Section 4: Logs
    grpLog_ = makeCtrl(L"BUTTON", L" 实时运行与快捷键切换日志 ", BS_GROUPBOX, 0, 0, fontBold_);
    editLog_ = makeCtrl(L"EDIT", L"", ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL | WS_BORDER,
                        0, IDC_EDIT_LOG, fontMono_);
    lblFooter_ = makeCtrl(L"STATIC",
                          L"提示：在 Web 编辑器中调色并点击「保存为纹理集预设」后，即可在此绑定快捷键并在 VTS 中一键切换。",
                          SS_LEFT | SS_NOPREFIX, 0, 0, fontUi_);
}

void DesktopGui::LayoutControls(int cw, int ch) {
    const int pad = Scale(12);
    const int innerW = std::max(Scale(360), cw - pad * 2);
    int y = pad;

    // Group 1: Status (height ~116)
    const int g1H = Scale(116);
    MoveWindow(grpStatus_, pad, y, innerW, g1H, TRUE);
    MoveWindow(lblVtsStatus_, pad + Scale(12), y + Scale(22), innerW - Scale(24), Scale(22), TRUE);
    MoveWindow(lblModelStatus_, pad + Scale(12), y + Scale(46), innerW - Scale(24), Scale(22), TRUE);

    const int btnY1 = y + Scale(74);
    const int btnH = Scale(30);
    const int gap = Scale(8);
    int bx = pad + Scale(12);
    const int wOpen = Scale(162);
    const int wConn = Scale(84);
    const int wSync = Scale(100);
    const int wBrow = Scale(92);
    const int wCons = Scale(108);
    MoveWindow(btnOpenWeb_, bx, btnY1, wOpen, btnH, TRUE); bx += wOpen + gap;
    MoveWindow(btnConnect_, bx, btnY1, wConn, btnH, TRUE); bx += wConn + gap;
    MoveWindow(btnSync_,    bx, btnY1, wSync, btnH, TRUE); bx += wSync + gap;
    MoveWindow(btnBrowse_,  bx, btnY1, wBrow, btnH, TRUE); bx += wBrow + gap;
    MoveWindow(btnConsent_, bx, btnY1, wCons, btnH, TRUE);
    y += g1H + Scale(10);

    // Group 3 (Options) & Group 4 (Logs) heights from bottom
    const int footerH = Scale(20);
    const int g3H = Scale(124);
    const int g4H = std::max(Scale(96), Scale(118));
    const int g2H = std::max(Scale(165), ch - y - g3H - g4H - footerH - Scale(34));

    // Group 2: Texture Sets
    MoveWindow(grpSets_, pad, y, innerW, g2H, TRUE);
    const int listH = std::max(Scale(80), g2H - Scale(68));
    MoveWindow(listSets_, pad + Scale(12), y + Scale(22), innerW - Scale(24), listH, TRUE);

    const int btnY2 = y + Scale(22) + listH + Scale(8);
    bx = pad + Scale(12);
    const int wApp = Scale(116);
    const int wBnd = Scale(116);
    const int wRst = Scale(116);
    const int wCyc = std::max(Scale(160), innerW - Scale(24) - wApp - wBnd - wRst - gap * 3);
    MoveWindow(btnApplySet_,    bx, btnY2, wApp, btnH, TRUE); bx += wApp + gap;
    MoveWindow(btnBindHotkey_,  bx, btnY2, wBnd, btnH, TRUE); bx += wBnd + gap;
    MoveWindow(btnRestoreOrig_, bx, btnY2, wRst, btnH, TRUE); bx += wRst + gap;
    MoveWindow(btnBindCycle_,   bx, btnY2, wCyc, btnH, TRUE);
    y += g2H + Scale(10);

    // Group 3: Options
    MoveWindow(grpOpts_, pad, y, innerW, g3H, TRUE);
    const int halfW = (innerW - Scale(32)) / 2;
    MoveWindow(chkGlobalHk_,    pad + Scale(12), y + Scale(22), innerW - Scale(24), Scale(22), TRUE);
    MoveWindow(chkVtsEventHk_,  pad + Scale(12), y + Scale(46), innerW - Scale(24), Scale(22), TRUE);
    MoveWindow(chkAutoReload_,  pad + Scale(12), y + Scale(70), halfW, Scale(22), TRUE);
    MoveWindow(chkMinToTray_,   pad + Scale(18) + halfW, y + Scale(70), halfW, Scale(22), TRUE);
    MoveWindow(chkAutoOpenWeb_, pad + Scale(12), y + Scale(94), innerW - Scale(24), Scale(22), TRUE);
    y += g3H + Scale(10);

    // Group 4: Logs
    const int remainH = std::max(Scale(72), ch - y - footerH - Scale(14));
    MoveWindow(grpLog_, pad, y, innerW, remainH, TRUE);
    MoveWindow(editLog_, pad + Scale(12), y + Scale(22), innerW - Scale(24), std::max(Scale(40), remainH - Scale(32)), TRUE);
    y += remainH + Scale(6);

    MoveWindow(lblFooter_, pad, y, innerW, footerH, TRUE);
}

void DesktopGui::SyncGlobalHotkeysOnUiThread() {
    bool masterEnabled = false;
    std::vector<std::pair<std::string, HotkeyBinding>> bindings;
    app_.GetHotkeySyncData(masterEnabled, bindings);
    hotkeyRegistry_.Sync(hwnd_, masterEnabled, bindings);
    app_.SetHotkeyStatuses(hotkeyRegistry_.GetStatuses());
}

void DesktopGui::RefreshUiFromSnapshot() {
    const GuiSnapshot snap = app_.GetGuiSnapshot();
    UpdateTrayTooltip(snap.activeTextureSetName);

    if (webViewMode_) {
        if (hwnd_) {
            std::string title = "VTS Texture Gradient Studio";
            if (snap.modelLoaded) {
                title += " — " + snap.modelName;
                if (!snap.activeTextureSetName.empty()) {
                    title += " · " + snap.activeTextureSetName;
                }
            }
            SetWindowTextW(hwnd_, Utf8ToWide(title).c_str());
        }
#ifdef VTS_GRAD_HAS_WEBVIEW2
        if (webview_) {
            webview_->ExecuteScript(
                L"if(window.__onDesktopStateDirty){window.__onDesktopStateDirty();}", nullptr);
        }
#endif
        return;
    }

    if (!classicControlsCreated_ || !listSets_) return;

    // Remember selected row ID across refreshes
    std::string prevSelectedId;
    const int prevIdx = static_cast<int>(SendMessageW(listSets_, LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
    if (prevIdx >= 0 && prevIdx < static_cast<int>(currentRows_.size())) {
        prevSelectedId = currentRows_[static_cast<std::size_t>(prevIdx)].id;
    }

    currentRows_ = snap.rows;
    currentVtsHotkeys_ = snap.vtsAvailableHotkeys;
    currentCycleHotkey_ = snap.hotkeySettings.cycleNextHotkey;

    // Status lines
    std::string vtsLine = snap.vtsAuthenticated
        ? ("● 已连接 VTS (" + snap.vtsHost + ":" + std::to_string(snap.vtsPort) + ")" +
           (snap.vtsModelName.empty() ? " · VTS 未加载模型" : (" · VTS 模型: " + snap.vtsModelName)) +
           (snap.vtsHasReloadHotkey ? " · 热重载: ReloadTextures ✓" : " · 热重载: 模型重载回退"))
        : ("○ " + snap.vtsStatusText);
    SetWindowTextW(lblVtsStatus_, Utf8ToWide(vtsLine).c_str());

    std::string modelLine;
    if (!snap.modelLoaded) {
        modelLine = "本地模型: 尚未加载（点击「同步当前模型」或「打开模型...」）";
    } else {
        const std::string activeTxt = snap.activeTextureSetName.empty() ? "未指定/自定义" : snap.activeTextureSetName;
        modelLine = "本地模型: " + snap.modelName +
                    " (" + std::to_string(snap.atlasCount) + " 张贴图) | 当前生效: " + activeTxt +
                    " | 备份: " + (snap.hasOriginalBackup ? "已备份 ✓" : "未备份") +
                    (snap.consentAccepted ? "" : " | [待确认须知]");
    }
    SetWindowTextW(lblModelStatus_, Utf8ToWide(modelLine).c_str());

    EnableWindow(btnSync_, snap.vtsAuthenticated ? TRUE : FALSE);
    EnableWindow(btnConsent_, (snap.modelLoaded && !snap.consentAccepted) ? TRUE : FALSE);
    EnableWindow(btnApplySet_, (snap.modelLoaded && snap.consentAccepted && !currentRows_.empty()) ? TRUE : FALSE);
    EnableWindow(btnBindHotkey_, (snap.modelLoaded && !currentRows_.empty()) ? TRUE : FALSE);
    EnableWindow(btnRestoreOrig_, (snap.modelLoaded && snap.consentAccepted && snap.hasOriginalBackup) ? TRUE : FALSE);
    EnableWindow(btnBindCycle_, snap.modelLoaded ? TRUE : FALSE);

    std::string cycleBtnText = "循环切换快捷键";
    if (snap.hotkeySettings.cycleNextHotkey.HasGlobalKey()) {
        cycleBtnText += " [" + snap.hotkeySettings.cycleNextHotkey.displayText + "]";
    } else {
        cycleBtnText += " [未设置]";
    }
    SetWindowTextW(btnBindCycle_, Utf8ToWide(cycleBtnText).c_str());

    // Populate ListView
    SendMessageW(listSets_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(listSets_, LVM_DELETEALLITEMS, 0, 0);
    auto setSubText = [&](int row, int sub, const std::wstring& txt) {
        LVITEMW subItem{};
        subItem.iSubItem = sub;
        subItem.pszText = const_cast<wchar_t*>(txt.c_str());
        SendMessageW(listSets_, LVM_SETITEMTEXTW, static_cast<WPARAM>(row), reinterpret_cast<LPARAM>(&subItem));
    };
    auto setRowSel = [&](int row, UINT stateVal, UINT stateMask) {
        LVITEMW stItem{};
        stItem.state = stateVal;
        stItem.stateMask = stateMask;
        SendMessageW(listSets_, LVM_SETITEMSTATE, static_cast<WPARAM>(row), reinterpret_cast<LPARAM>(&stItem));
    };
    int restoreSelIdx = -1;
    for (int i = 0; i < static_cast<int>(currentRows_.size()); ++i) {
        const auto& r = currentRows_[static_cast<std::size_t>(i)];
        if (r.id == prevSelectedId) restoreSelIdx = i;

        std::wstring col0 = r.isActive ? L"▶ 当前" : L"";
        std::wstring col1 = Utf8ToWide(r.name);
        std::wstring col2 = r.hotkey.HasGlobalKey() ? Utf8ToWide(r.hotkey.displayText) : L"未设置";
        std::wstring col3 = r.hotkey.HasVtsHotkey()
            ? Utf8ToWide(r.hotkey.vtsHotkeyName.empty() ? r.hotkey.vtsHotkeyId : r.hotkey.vtsHotkeyName)
            : L"-";
        std::wstring col4;
        if (!r.hotkey.HasGlobalKey()) {
            col4 = r.hotkey.HasVtsHotkey() ? L"VTS联动 ✓" : L"-";
        } else if (r.hotkeyRegistered) {
            col4 = L"已生效 ✓";
        } else if (!r.hotkeyError.empty()) {
            col4 = Utf8ToWide(r.hotkeyError);
        } else {
            col4 = L"待同步";
        }

        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = i;
        item.pszText = const_cast<wchar_t*>(col0.c_str());
        SendMessageW(listSets_, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&item));
        setSubText(i, 1, col1);
        setSubText(i, 2, col2);
        setSubText(i, 3, col3);
        setSubText(i, 4, col4);
    }
    if (restoreSelIdx >= 0) {
        setRowSel(restoreSelIdx, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    } else if (!currentRows_.empty()) {
        setRowSel(0, LVIS_SELECTED, LVIS_SELECTED);
    }
    SendMessageW(listSets_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(listSets_, nullptr, TRUE);

    // Checkboxes
    updatingChecks_ = true;
    SendMessageW(chkGlobalHk_, BM_SETCHECK, snap.hotkeySettings.globalHotkeysEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkVtsEventHk_, BM_SETCHECK, snap.hotkeySettings.vtsEventHotkeysEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkAutoReload_, BM_SETCHECK, snap.hotkeySettings.autoHotReloadVts ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkMinToTray_, BM_SETCHECK, snap.appConfig.minimizeToTray ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkAutoOpenWeb_, BM_SETCHECK, snap.appConfig.autoOpenBrowser ? BST_CHECKED : BST_UNCHECKED, 0);
    EnableWindow(chkGlobalHk_, snap.modelLoaded ? TRUE : FALSE);
    EnableWindow(chkVtsEventHk_, snap.modelLoaded ? TRUE : FALSE);
    EnableWindow(chkAutoReload_, snap.modelLoaded ? TRUE : FALSE);
    updatingChecks_ = false;

    // Logs
    std::ostringstream oss;
    for (std::size_t i = 0; i < snap.recentLogs.size(); ++i) {
        if (i > 0) oss << "\r\n";
        oss << snap.recentLogs[i];
    }
    const std::wstring logW = Utf8ToWide(oss.str());
    SetWindowTextW(editLog_, logW.c_str());
    const int len = GetWindowTextLengthW(editLog_);
    SendMessageW(editLog_, EM_SETSEL, len, len);
    SendMessageW(editLog_, EM_SCROLLCARET, 0, 0);

    UpdateTrayTooltip(snap.activeTextureSetName);
}

void DesktopGui::SetupTrayIcon() {
    if (!hwnd_ || trayAdded_) return;
    std::memset(&nid_, 0, sizeof(nid_));
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid_.uCallbackMessage = WM_APP_TRAY;
    nid_.hIcon = hIcon_;
    wcsncpy(nid_.szTip, L"VTS Texture Gradient Studio", std::size(nid_.szTip) - 1);
    trayAdded_ = (Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE);
}

void DesktopGui::UpdateTrayTooltip(const std::string& activeName) {
    if (!trayAdded_) return;
    std::wstring tip = L"VTS Texture Gradient Studio";
    if (!activeName.empty()) {
        tip += L" - 当前: " + Utf8ToWide(activeName);
    }
    if (tip.size() >= std::size(nid_.szTip)) tip.resize(std::size(nid_.szTip) - 1);
    std::memset(nid_.szTip, 0, sizeof(nid_.szTip));
    wcsncpy(nid_.szTip, tip.c_str(), std::size(nid_.szTip) - 1);
    nid_.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void DesktopGui::RemoveTrayIcon() {
    if (trayAdded_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        trayAdded_ = false;
    }
}

void DesktopGui::ShowTrayContextMenu() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    const GuiSnapshot snap = app_.GetGuiSnapshot();
    AppendMenuW(menu, MF_STRING, IDM_TRAY_SHOW, webViewMode_ ? L"显示主窗口" : L"显示控制台窗口");
    AppendMenuW(menu, MF_STRING, IDM_TRAY_OPEN_WEB, L"在外部浏览器打开 (Web UI)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    if (snap.modelLoaded && !snap.rows.empty()) {
        for (int i = 0; i < static_cast<int>(snap.rows.size()) && i < 40; ++i) {
            const auto& r = snap.rows[static_cast<std::size_t>(i)];
            std::wstring label = Utf8ToWide(r.name);
            if (r.hotkey.HasGlobalKey()) {
                label += L"  [" + Utf8ToWide(r.hotkey.displayText) + L"]";
            }
            UINT flags = MF_STRING;
            if (r.isActive) flags |= MF_CHECKED;
            if (!snap.consentAccepted || (r.isOriginal && !snap.hasOriginalBackup)) flags |= MF_GRAYED;
            AppendMenuW(menu, flags, static_cast<UINT_PTR>(IDM_TRAY_SET_BASE + i), label.c_str());
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        UINT cycFlags = MF_STRING | ((!snap.consentAccepted || snap.rows.size() <= 1) ? MF_GRAYED : 0);
        AppendMenuW(menu, cycFlags, IDM_TRAY_CYCLE_NEXT, L"循环切换下一个纹理集");
        AppendMenuW(menu, MF_STRING | (snap.hotkeySettings.globalHotkeysEnabled ? MF_CHECKED : 0),
                    IDM_TRAY_TOGGLE_HK, L"启用全局快捷键");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }

    AppendMenuW(menu, MF_STRING, IDM_TRAY_EXIT, L"退出 VTS Texture Gradient Studio");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

void DesktopGui::OnHotkeyPressed(int winHotkeyId) {
    std::string targetKey, dispText;
    if (!hotkeyRegistry_.Resolve(winHotkeyId, targetKey, dispText)) return;

    std::thread([this, targetKey, dispText]() {
        bool hotReload = true;
        bool allowFallback = true;
        {
            std::lock_guard<std::mutex> lk(app_.engineMu);
            hotReload = app_.presets.GetHotkeySettings().autoHotReloadVts;
            allowFallback = app_.presets.GetHotkeySettings().allowModelReloadFallback;
        }
        std::string targetName, reloadMethod, reloadErr, err;
        bool reloaded = false;
        const std::string src = "快捷键 " + dispText;
        if (targetKey == kTargetCycle) {
            std::string nextId;
            if (!app_.CycleNextTextureSet(src, nextId, targetName, reloaded, reloadMethod, reloadErr, err)) {
                app_.AddLog("[" + src + "] 切换失败: " + err);
            }
        } else {
            if (!app_.SwitchToTextureSet(targetKey, src, hotReload, allowFallback,
                                         targetName, reloaded, reloadMethod, reloadErr, err)) {
                app_.AddLog("[" + src + "] 切换失败: " + err);
            }
        }
    }).detach();
}

void DesktopGui::OnApplySelectedRow() {
    const int sel = static_cast<int>(SendMessageW(listSets_, LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
    if (sel < 0 || sel >= static_cast<int>(currentRows_.size())) return;
    const std::string targetId = currentRows_[static_cast<std::size_t>(sel)].id;

    std::thread([this, targetId]() {
        bool hotReload = true;
        bool allowFallback = true;
        {
            std::lock_guard<std::mutex> lk(app_.engineMu);
            hotReload = app_.presets.GetHotkeySettings().autoHotReloadVts;
            allowFallback = app_.presets.GetHotkeySettings().allowModelReloadFallback;
        }
        std::string targetName, reloadMethod, reloadErr, err;
        bool reloaded = false;
        if (!app_.SwitchToTextureSet(targetId, "控制台切换", hotReload, allowFallback,
                                     targetName, reloaded, reloadMethod, reloadErr, err)) {
            app_.AddLog("切换纹理集失败: " + err);
        }
    }).detach();
}

void DesktopGui::OnRestoreOriginal() {
    std::thread([this]() {
        bool hotReload = true;
        bool allowFallback = true;
        {
            std::lock_guard<std::mutex> lk(app_.engineMu);
            hotReload = app_.presets.GetHotkeySettings().autoHotReloadVts;
            allowFallback = app_.presets.GetHotkeySettings().allowModelReloadFallback;
        }
        std::string targetName, reloadMethod, reloadErr, err;
        bool reloaded = false;
        if (!app_.SwitchToTextureSet(kTargetOriginal, "控制台还原", hotReload, allowFallback,
                                     targetName, reloaded, reloadMethod, reloadErr, err)) {
            app_.AddLog("还原原始纹理失败: " + err);
        }
    }).detach();
}

bool DesktopGui::ShowHotkeyCaptureDialog(const std::string& titleLabel,
                                         const HotkeyBinding& current,
                                         const std::vector<VtsHotkeyInfo>& vtsHotkeys,
                                         HotkeyBinding& outResult) {
    // Pause global hotkeys while recording so existing bound combos can be captured cleanly
    hotkeyRegistry_.UnregisterAll(hwnd_);

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    static bool clsRegistered = false;
    if (!clsRegistered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &HotkeyDialogWndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"VtsGradHotkeyCaptureDlg";
        RegisterClassExW(&wc);
        clsRegistered = true;
    }

    HotkeyDialogState st;
    st.binding = current;
    st.vtsHotkeys = vtsHotkeys;
    st.fontUi = fontUi_;
    st.fontBold = fontBold_;

    const int dw = Scale(460);
    const int dh = Scale(248);
    RECT pr{};
    GetWindowRect(hwnd_, &pr);
    const int dx = pr.left + ((pr.right - pr.left) - dw) / 2;
    const int dy = pr.top + ((pr.bottom - pr.top) - dh) / 2;

    HWND dlg = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        L"VtsGradHotkeyCaptureDlg",
        Utf8ToWide("设置快捷键 — " + titleLabel).c_str(),
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        dx, dy, dw, dh,
        hwnd_, nullptr, hInst, &st);

    if (!dlg) {
        SyncGlobalHotkeysOnUiThread();
        return false;
    }

    auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, int x, int y, int w, int h, int id, HFONT f) -> HWND {
        HWND c = CreateWindowExW(0, cls, txt, style | WS_CHILD | WS_VISIBLE,
                                 Scale(x), Scale(y), Scale(w), Scale(h),
                                 dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
        if (c && f) SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
        return c;
    };

    mk(L"STATIC", Utf8ToWide("目标: " + titleLabel).c_str(), SS_LEFT | SS_NOPREFIX, 16, 14, 420, 22, 0, fontBold_);
    st.lblCapture = mk(L"STATIC", L"", SS_CENTER | SS_CENTERIMAGE | WS_BORDER,
                       16, 42, 420, 40, IDC_HK_CAPTURE_BOX, fontBold_);
    st.lblWarn = mk(L"STATIC", L"支持 Ctrl/Alt/Shift + 任意键，或直接单键 F1-F12 / 小键盘（按 Esc 取消）。",
                    SS_LEFT | SS_NOPREFIX, 16, 88, 420, 22, IDC_HK_STATUS_LBL, fontUi_);

    mk(L"STATIC", L"可选：绑定 VTS 模型热键联动（在 VTS 触发该热键时同步切换纹理）：",
       SS_LEFT | SS_NOPREFIX, 16, 118, 420, 20, 0, fontUi_);
    st.comboVts = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                     16, 140, 420, 180, IDC_HK_VTS_COMBO, fontUi_);
    SendMessageW(st.comboVts, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"（不绑定 VTS 内部热键）"));
    int selectedVtsIdx = 0;
    for (int i = 0; i < static_cast<int>(vtsHotkeys.size()); ++i) {
        const auto& hk = vtsHotkeys[static_cast<std::size_t>(i)];
        std::string itemText = (hk.name.empty() ? "(未命名热键)" : hk.name) + " [" + hk.type + "]";
        SendMessageW(st.comboVts, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(itemText).c_str()));
        if (!current.vtsHotkeyId.empty() && hk.hotkeyId == current.vtsHotkeyId) {
            selectedVtsIdx = i + 1;
        }
    }
    SendMessageW(st.comboVts, CB_SETCURSEL, selectedVtsIdx, 0);

    mk(L"BUTTON", L"保存绑定", BS_DEFPUSHBUTTON, 136, 180, 96, 30, IDC_HK_BTN_SAVE, fontBold_);
    mk(L"BUTTON", L"清除快捷键", BS_PUSHBUTTON, 240, 180, 96, 30, IDC_HK_BTN_CLEAR, fontUi_);
    mk(L"BUTTON", L"取消", BS_PUSHBUTTON, 344, 180, 92, 30, IDC_HK_BTN_CANCEL, fontUi_);

    RefreshHotkeyDialogText(&st);

    EnableWindow(hwnd_, FALSE);
    ShowWindow(dlg, SW_SHOW);
    UpdateWindow(dlg);
    SetFocus(dlg);

    MSG msg{};
    while (!st.closed && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if ((msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) &&
            (msg.hwnd == dlg || IsChild(dlg, msg.hwnd))) {
            // Route keystrokes directly to the dialog so ComboBox doesn't swallow hotkeys
            if (msg.hwnd != st.comboVts || !(SendMessageW(st.comboVts, CB_GETDROPPEDSTATE, 0, 0))) {
                SendMessageW(dlg, msg.message, msg.wParam, msg.lParam);
                continue;
            }
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    EnableWindow(hwnd_, TRUE);
    SetForegroundWindow(hwnd_);
    SyncGlobalHotkeysOnUiThread();

    if (st.accepted) {
        outResult = st.binding;
        return true;
    }
    return false;
}

void DesktopGui::OnEditSelectedRowHotkey() {
    const int sel = static_cast<int>(SendMessageW(listSets_, LVM_GETNEXTITEM, static_cast<WPARAM>(-1), LVNI_SELECTED));
    if (sel < 0 || sel >= static_cast<int>(currentRows_.size())) return;
    const auto row = currentRows_[static_cast<std::size_t>(sel)];

    HotkeyBinding nextHb;
    if (!ShowHotkeyCaptureDialog(row.name, row.hotkey, currentVtsHotkeys_, nextHb)) return;

    std::string err;
    if (!app_.UpdateSingleHotkeyBinding(row.id, nextHb, err)) {
        MessageBoxW(hwnd_, Utf8ToWide(err).c_str(), L"保存快捷键失败", MB_OK | MB_ICONERROR);
    } else {
        app_.AddLog("已更新「" + row.name + "」快捷键: " + (nextHb.HasGlobalKey() ? nextHb.displayText : "无"));
    }
}

void DesktopGui::OnEditCycleHotkey() {
    HotkeyBinding nextHb;
    if (!ShowHotkeyCaptureDialog("循环切换下一个纹理集", currentCycleHotkey_, currentVtsHotkeys_, nextHb)) return;

    std::string err;
    if (!app_.UpdateSingleHotkeyBinding(kTargetCycle, nextHb, err)) {
        MessageBoxW(hwnd_, Utf8ToWide(err).c_str(), L"保存快捷键失败", MB_OK | MB_ICONERROR);
    } else {
        app_.AddLog("已更新「循环切换纹理集」快捷键: " + (nextHb.HasGlobalKey() ? nextHb.displayText : "无"));
    }
}

void DesktopGui::OnConnectVts() {
    std::string host = "127.0.0.1";
    int port = 8001;
    {
        std::lock_guard<std::mutex> lk(app_.engineMu);
        host = app_.presets.GetAppConfig().vtsHost;
        port = app_.presets.GetAppConfig().vtsPort;
    }
    app_.AddLog("正在连接 VTube Studio (" + host + ":" + std::to_string(port) + ")...");
    std::thread([this, host, port]() {
        std::string err, warn;
        app_.ConnectVts(host, port, err, warn);
    }).detach();
}

void DesktopGui::OnSyncVtsModel() {
    std::thread([this]() {
        std::string err;
        if (!app_.SyncVtsModelAndLoad(err) && !err.empty()) {
            app_.AddLog("同步模型失败: " + err);
        }
    }).detach();
}

void DesktopGui::OnBrowseModel() {
    const std::string chosen = OpenModel3DialogForParent(hwnd_);
    if (chosen.empty()) return;
    std::string err;
    if (!app_.LoadModelFile(chosen, err)) {
        MessageBoxW(hwnd_, Utf8ToWide(err).c_str(), L"加载模型失败", MB_OK | MB_ICONERROR);
    }
}

void DesktopGui::OnGrantConsentDialog() {
    const wchar_t* msg =
        L"修改模型纹理集前请确认以下 3 项重要须知：\n\n"
        L"1. 本工具切换或保存纹理时会直接覆盖写入模型目录中的贴图 PNG 文件。\n"
        L"2. 请确认您已获得模型原画师 / 建模师 / 版权方的合法授权。\n"
        L"3. 建议提前备份整个模型目录（本工具也会在首次写入前自动备份至 piylive_texture_backup/）。\n\n"
        L"是否确认以上全部 3 项须知并记住此模型的解锁状态？";
    if (MessageBoxW(hwnd_, msg, L"使用前风险、授权与备份确认", MB_YESNO | MB_ICONWARNING) == IDYES) {
        app_.GrantConsent(true);
    }
}

void DesktopGui::OnToggleCheckboxes() {
    if (updatingChecks_) return;
    const bool globalHk = (SendMessageW(chkGlobalHk_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    const bool vtsEvHk = (SendMessageW(chkVtsEventHk_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    const bool autoRel = (SendMessageW(chkAutoReload_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    const bool minTray = (SendMessageW(chkMinToTray_, BM_GETCHECK, 0, 0) == BST_CHECKED);
    const bool autoOpen = (SendMessageW(chkAutoOpenWeb_, BM_GETCHECK, 0, 0) == BST_CHECKED);

    bool needSyncHk = false;
    {
        std::lock_guard<std::mutex> lk(app_.engineMu);
        StudioAppConfig cfg = app_.presets.GetAppConfig();
        cfg.minimizeToTray = minTray;
        cfg.autoOpenBrowser = autoOpen;
        app_.presets.SetAppConfig(cfg);
        std::string err;
        app_.presets.SaveAppConfigFile(err);

        if (app_.presets.HasModelStore()) {
            ModelHotkeySettings hs = app_.presets.GetHotkeySettings();
            if (hs.globalHotkeysEnabled != globalHk) needSyncHk = true;
            hs.globalHotkeysEnabled = globalHk;
            hs.vtsEventHotkeysEnabled = vtsEvHk;
            hs.autoHotReloadVts = autoRel;
            app_.presets.SetHotkeySettings(hs, err);
        }
    }
    if (needSyncHk) SyncGlobalHotkeysOnUiThread();
    RefreshUiFromSnapshot();
}

LRESULT CALLBACK DesktopGui::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<DesktopGui*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<DesktopGui*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    }
    if (self) return self->HandleMessage(msg, wParam, lParam);
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT DesktopGui::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_SETFOCUS:
        if (webViewMode_) {
#ifdef VTS_GRAD_HAS_WEBVIEW2
            if (webviewController_) {
                webviewController_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
            }
#endif
            return 0;
        }
        break;

    case WM_SIZE:
        if (webViewMode_) {
#ifdef VTS_GRAD_HAS_WEBVIEW2
            if (webviewController_) {
                if (wParam == SIZE_MINIMIZED) {
                    webviewController_->put_IsVisible(FALSE);
                } else {
                    webviewController_->put_IsVisible(TRUE);
                    UpdateWebViewBounds();
                }
            }
#endif
        } else if (wParam != SIZE_MINIMIZED && classicControlsCreated_) {
            LayoutControls(LOWORD(lParam), HIWORD(lParam));
        }
        return 0;

    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        mmi->ptMinTrackSize.x = webViewMode_ ? Scale(960) : Scale(580);
        mmi->ptMinTrackSize.y = webViewMode_ ? Scale(620) : Scale(520);
        return 0;
    }

    case WM_HOTKEY:
        OnHotkeyPressed(static_cast<int>(wParam));
        return 0;

    case WM_APP_REFRESH_UI:
        RefreshUiFromSnapshot();
        return 0;

    case WM_APP_SYNC_HOTKEYS:
        SyncGlobalHotkeysOnUiThread();
        RefreshUiFromSnapshot();
        return 0;

    case WM_APP_HIDE_TRAY:
        HideToTray();
        return 0;

    case WM_APP_QUIT_NOW:
        forceExit_ = true;
        DestroyWindow(hwnd_);
        return 0;

    case WM_APP_TRAY:
        if (lParam == WM_LBUTTONDBLCLK) {
            ShowFromTray();
        } else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
            ShowTrayContextMenu();
        }
        return 0;

    case WM_NOTIFY: {
        auto* hdr = reinterpret_cast<NMHDR*>(lParam);
        if (hdr && hdr->idFrom == IDC_LIST_SETS && hdr->code == NM_DBLCLK) {
            OnApplySelectedRow();
        }
        return 0;
    }

    case WM_COMMAND: {
        const int id = LOWORD(wParam);
        if (id == IDC_BTN_OPEN_WEB || id == IDM_TRAY_OPEN_WEB) {
            OpenWebEditorInBrowser();
            return 0;
        }
        if (id == IDC_BTN_CONNECT) { OnConnectVts(); return 0; }
        if (id == IDC_BTN_SYNC) { OnSyncVtsModel(); return 0; }
        if (id == IDC_BTN_BROWSE) { OnBrowseModel(); return 0; }
        if (id == IDC_BTN_CONSENT) { OnGrantConsentDialog(); return 0; }
        if (id == IDC_BTN_APPLY_SET) { OnApplySelectedRow(); return 0; }
        if (id == IDC_BTN_BIND_HOTKEY) { OnEditSelectedRowHotkey(); return 0; }
        if (id == IDC_BTN_RESTORE_ORIG) { OnRestoreOriginal(); return 0; }
        if (id == IDC_BTN_BIND_CYCLE) { OnEditCycleHotkey(); return 0; }
        if (id == IDC_CHK_GLOBAL_HK || id == IDC_CHK_VTS_EVENT_HK ||
            id == IDC_CHK_AUTO_RELOAD || id == IDC_CHK_MIN_TO_TRAY || id == IDC_CHK_AUTO_OPEN) {
            OnToggleCheckboxes();
            return 0;
        }
        if (id == IDM_TRAY_SHOW) {
            ShowFromTray();
            return 0;
        }
        if (id == IDM_TRAY_TOGGLE_HK) {
            bool changed = false;
            {
                std::lock_guard<std::mutex> lk(app_.engineMu);
                if (app_.presets.HasModelStore()) {
                    auto hs = app_.presets.GetHotkeySettings();
                    hs.globalHotkeysEnabled = !hs.globalHotkeysEnabled;
                    std::string err;
                    app_.presets.SetHotkeySettings(hs, err);
                    changed = true;
                }
            }
            if (changed) {
                SyncGlobalHotkeysOnUiThread();
                RefreshUiFromSnapshot();
            }
            return 0;
        }
        if (id == IDM_TRAY_CYCLE_NEXT) {
            std::thread([this]() {
                std::string nextId, targetName, reloadMethod, reloadErr, err;
                bool reloaded = false;
                if (!app_.CycleNextTextureSet("托盘循环切换", nextId, targetName, reloaded, reloadMethod, reloadErr, err)) {
                    app_.AddLog("循环切换失败: " + err);
                }
            }).detach();
            return 0;
        }
        if (id == IDM_TRAY_EXIT) {
            forceExit_ = true;
            DestroyWindow(hwnd_);
            return 0;
        }
        if (id >= IDM_TRAY_SET_BASE && id < IDM_TRAY_SET_BASE + 40) {
            const int idx = id - IDM_TRAY_SET_BASE;
            const GuiSnapshot snap = app_.GetGuiSnapshot();
            if (idx >= 0 && idx < static_cast<int>(snap.rows.size())) {
                const std::string targetId = snap.rows[static_cast<std::size_t>(idx)].id;
                std::thread([this, targetId]() {
                    bool hotReload = true, allowFallback = true;
                    {
                        std::lock_guard<std::mutex> lk(app_.engineMu);
                        hotReload = app_.presets.GetHotkeySettings().autoHotReloadVts;
                        allowFallback = app_.presets.GetHotkeySettings().allowModelReloadFallback;
                    }
                    std::string targetName, reloadMethod, reloadErr, err;
                    bool reloaded = false;
                    if (!app_.SwitchToTextureSet(targetId, "托盘菜单切换", hotReload, allowFallback,
                                                 targetName, reloaded, reloadMethod, reloadErr, err)) {
                        app_.AddLog("托盘切换失败: " + err);
                    }
                }).detach();
            }
            return 0;
        }
        break;
    }

    case WM_CLOSE: {
        bool minToTray = true;
        {
            std::lock_guard<std::mutex> lk(app_.engineMu);
            minToTray = app_.presets.GetAppConfig().minimizeToTray;
        }
        if (!forceExit_ && minToTray && trayAdded_) {
            HideToTray();
            app_.AddLog("窗口已最小化至系统托盘，全局快捷键与 VTS 联动持续生效中。");
            return 0;
        }
        DestroyWindow(hwnd_);
        return 0;
    }

    case WM_DESTROY:
        if (aliveToken_) aliveToken_->store(false);
#ifdef VTS_GRAD_HAS_WEBVIEW2
        ShutdownWebView2();
#endif
        hotkeyRegistry_.UnregisterAll(hwnd_);
        RemoveTrayIcon();
        running_.store(false);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace vts_grad

#endif
