#include "VtsWsClient.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>
#include <tlhelp32.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <unordered_set>

namespace vts_grad {
namespace {

namespace fs = std::filesystem;
using Json = nlohmann::json;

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

fs::path PathFromUtf8(const std::string& utf8) {
    if (utf8.empty()) return {};
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

std::string Utf8FromPath(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string LowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

constexpr const char* kPluginName = "Texture Atlas Gradient Studio";
constexpr const char* kPluginDeveloper = "PiyLive Tools";

} // namespace

VtsWsClient::~VtsWsClient() {
    Disconnect();
}

void VtsWsClient::SetEventCallback(EventCallback cb) {
    std::lock_guard<std::mutex> lk(eventMu_);
    eventCallback_ = std::move(cb);
}

void VtsWsClient::EventDispatchLoop() {
    for (;;) {
        std::pair<std::string, Json> item;
        EventCallback cb;
        {
            std::unique_lock<std::mutex> lk(eventMu_);
            eventCv_.wait(lk, [&] { return stopEvents_ || !eventQueue_.empty(); });
            if (stopEvents_ && eventQueue_.empty()) break;
            item = std::move(eventQueue_.front());
            eventQueue_.pop_front();
            cb = eventCallback_;
        }
        if (item.first == "ModelConfigChangedEvent" || item.first == "ModelLoadedEvent") {
            std::lock_guard<std::mutex> lk(stateMu_);
            cachedReloadModelId_.clear();
            cachedReloadHotkeyId_.clear();
        }
        if (cb) {
            try {
                cb(item.first, item.second);
            } catch (...) {}
        }
    }
}

std::string VtsWsClient::GetHost() const {
    std::lock_guard<std::mutex> lk(stateMu_);
    return host_;
}

int VtsWsClient::GetPort() const {
    std::lock_guard<std::mutex> lk(stateMu_);
    return port_;
}

std::string VtsWsClient::GetStatusText() const {
    std::lock_guard<std::mutex> lk(stateMu_);
    return statusText_;
}

std::string VtsWsClient::LoadSavedToken(const std::string& tokenFilePath) const {
    if (tokenFilePath.empty()) return {};
    std::ifstream ifs(PathFromUtf8(tokenFilePath));
    if (!ifs) return {};
    try {
        Json j = Json::parse(ifs);
        return j.value("authenticationToken", "");
    } catch (...) {
        return {};
    }
}

void VtsWsClient::SaveToken(const std::string& tokenFilePath, const std::string& token) const {
    if (tokenFilePath.empty() || token.empty()) return;
    std::ofstream ofs(PathFromUtf8(tokenFilePath), std::ios::trunc);
    if (!ofs) return;
    Json j = {
        {"pluginName", kPluginName},
        {"pluginDeveloper", kPluginDeveloper},
        {"authenticationToken", token}
    };
    ofs << j.dump(2);
}

void VtsWsClient::FailAllPending(const std::string& reason) {
    std::lock_guard<std::mutex> lk(pendingMu_);
    for (auto& [_, call] : pending_) {
        call->done = true;
        call->failed = true;
        call->error = reason;
    }
    pending_.clear();
    pendingCv_.notify_all();
}

void VtsWsClient::Disconnect() {
    stopReader_.store(true);
    connected_.store(false);
    authenticated_.store(false);

    if (hWebSocket_) {
        WinHttpWebSocketClose(static_cast<HINTERNET>(hWebSocket_),
                              WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0);
        WinHttpCloseHandle(static_cast<HINTERNET>(hWebSocket_));
        hWebSocket_ = nullptr;
    }
    if (hConnect_) {
        WinHttpCloseHandle(static_cast<HINTERNET>(hConnect_));
        hConnect_ = nullptr;
    }
    if (hSession_) {
        WinHttpCloseHandle(static_cast<HINTERNET>(hSession_));
        hSession_ = nullptr;
    }
    if (readerThread_.joinable()) {
        readerThread_.join();
    }
    {
        std::lock_guard<std::mutex> lk(eventMu_);
        stopEvents_ = true;
        eventQueue_.clear();
    }
    eventCv_.notify_all();
    if (eventThread_.joinable()) {
        eventThread_.join();
    }
    FailAllPending("Disconnected from VTube Studio");
    std::lock_guard<std::mutex> lk(stateMu_);
    cachedReloadModelId_.clear();
    cachedReloadHotkeyId_.clear();
    statusText_ = "未连接 VTube Studio";
}

bool VtsWsClient::ConnectAndAuthenticate(const std::string& host, int port,
                                         const std::string& tokenFilePath,
                                         std::string& outError) {
    outError.clear();
    Disconnect();

    {
        std::lock_guard<std::mutex> lk(stateMu_);
        host_ = host.empty() ? "127.0.0.1" : host;
        port_ = (port > 0 && port <= 65535) ? port : 8001;
        statusText_ = "正在连接 VTube Studio...";
    }

    HINTERNET hSession = WinHttpOpen(L"VtsTextureGradientStudio/1.0",
                                     WINHTTP_ACCESS_TYPE_NO_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        outError = "WinHttpOpen failed";
        return false;
    }
    // Use generous timeouts so long ArtMeshSelectionRequest or Auth dialogs don't drop socket
    WinHttpSetTimeouts(hSession, 5000, 5000, 15000, 180000);

    const std::wstring wHost = Utf8ToWide(host_);
    HINTERNET hConnect = WinHttpConnect(hSession, wHost.c_str(),
                                        static_cast<INTERNET_PORT>(port_), 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        outError = "无法连接到 " + host_ + ":" + std::to_string(port_) + "（请确认 VTube Studio 已启动并开启 API）";
        return false;
    }

    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", L"/", nullptr,
                                            WINHTTP_NO_REFERER,
                                            WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outError = "WinHttpOpenRequest failed";
        return false;
    }

    if (!WinHttpSetOption(hRequest, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0) ||
        !WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) ||
        !WinHttpReceiveResponse(hRequest, nullptr)) {
        const DWORD err = GetLastError();
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outError = "无法与 VTube Studio 建立 WebSocket 连接 (code " + std::to_string(err) +
                   ")，请检查 VTS 设置中的「启动 API（端口 " + std::to_string(port_) + "）」已开启。";
        std::lock_guard<std::mutex> lk(stateMu_);
        statusText_ = "连接失败";
        return false;
    }

    HINTERNET hWs = WinHttpWebSocketCompleteUpgrade(hRequest, 0);
    WinHttpCloseHandle(hRequest);
    if (!hWs) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outError = "WebSocket 升级失败，目标端口可能不是 VTube Studio API";
        std::lock_guard<std::mutex> lk(stateMu_);
        statusText_ = "握手失败";
        return false;
    }

    hSession_ = hSession;
    hConnect_ = hConnect;
    hWebSocket_ = hWs;
    stopReader_.store(false);
    connected_.store(true);
    {
        std::lock_guard<std::mutex> lk(eventMu_);
        stopEvents_ = false;
        eventQueue_.clear();
    }
    eventThread_ = std::thread(&VtsWsClient::EventDispatchLoop, this);
    readerThread_ = std::thread(&VtsWsClient::ReaderLoop, this);

    // Step 1: Try saved token first
    std::string token = LoadSavedToken(tokenFilePath);
    bool authed = false;
    if (!token.empty()) {
        Json resp;
        std::string authErr;
        if (SendRequest("AuthenticationRequest", {
                {"pluginName", kPluginName},
                {"pluginDeveloper", kPluginDeveloper},
                {"authenticationToken", token}
            }, resp, authErr, 10000)) {
            if (resp.contains("data") && resp["data"].value("authenticated", false)) {
                authed = true;
            }
        }
    }

    // Step 2: Request new token via VTube Studio popup if needed
    if (!authed) {
        {
            std::lock_guard<std::mutex> lk(stateMu_);
            statusText_ = "等待在 VTube Studio 中点击「允许」授权...";
        }
        Json tokenResp;
        if (!SendRequest("AuthenticationTokenRequest", {
                {"pluginName", kPluginName},
                {"pluginDeveloper", kPluginDeveloper}
            }, tokenResp, outError, 90000)) {
            Disconnect();
            return false;
        }
        if (tokenResp.value("messageType", "") == "APIError") {
            outError = "VTS 拒绝了插件授权: " + tokenResp["data"].value("message", "用户取消");
            Disconnect();
            return false;
        }
        token = tokenResp.contains("data") ? tokenResp["data"].value("authenticationToken", "") : "";
        if (token.empty()) {
            outError = "VTS 未返回有效认证令牌";
            Disconnect();
            return false;
        }
        SaveToken(tokenFilePath, token);

        Json authResp;
        if (!SendRequest("AuthenticationRequest", {
                {"pluginName", kPluginName},
                {"pluginDeveloper", kPluginDeveloper},
                {"authenticationToken", token}
            }, authResp, outError, 10000)) {
            Disconnect();
            return false;
        }
        if (!authResp.contains("data") || !authResp["data"].value("authenticated", false)) {
            outError = "VTS 认证失败: " +
                       (authResp.contains("data") ? authResp["data"].value("reason", "unknown") : "unknown");
            Disconnect();
            return false;
        }
    }

    authenticated_.store(true);
    {
        std::lock_guard<std::mutex> lk(stateMu_);
        statusText_ = "已连接并认证 VTube Studio (" + host_ + ":" + std::to_string(port_) + ")";
    }

    // Best-effort subscribe to VTS events (HotkeyTriggeredEvent, ModelLoadedEvent, ModelConfigChangedEvent)
    std::string subErr;
    SubscribeToEvents(subErr);
    return true;
}

bool VtsWsClient::SubscribeToEvents(std::string& outError) {
    outError.clear();
    if (!authenticated_.load()) {
        outError = "未认证连接到 VTube Studio";
        return false;
    }
    bool allOk = true;
    auto subOne = [&](const std::string& eventName, const Json& config) {
        Json resp;
        std::string err;
        Json req = {
            {"eventName", eventName},
            {"subscribe", true},
            {"config", config}
        };
        if (!SendRequest("EventSubscriptionRequest", req, resp, err, 5000)) {
            allOk = false;
            if (outError.empty()) outError = err;
        } else if (resp.value("messageType", "") == "APIError") {
            allOk = false;
            if (outError.empty() && resp.contains("data")) {
                outError = resp["data"].value("message", "EventSubscriptionRequest failed");
            }
        }
    };
    subOne("HotkeyTriggeredEvent", {{"ignoreHotkeysTriggeredByAPI", true}});
    subOne("ModelLoadedEvent", Json::object());
    subOne("ModelConfigChangedEvent", Json::object());
    return allOk;
}

void VtsWsClient::ReaderLoop() {
    std::vector<char> chunk(16384);
    std::string messageBuf;

    while (!stopReader_.load()) {
        if (!hWebSocket_) break;
        DWORD bytesRead = 0;
        WINHTTP_WEB_SOCKET_BUFFER_TYPE bufType = WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE;
        const DWORD status = WinHttpWebSocketReceive(
            static_cast<HINTERNET>(hWebSocket_),
            chunk.data(),
            static_cast<DWORD>(chunk.size()),
            &bytesRead,
            &bufType);
        if (status != ERROR_SUCCESS) {
            connected_.store(false);
            authenticated_.store(false);
            FailAllPending("VTube Studio WebSocket connection closed");
            std::lock_guard<std::mutex> lk(stateMu_);
            if (!stopReader_.load()) statusText_ = "与 VTube Studio 的连接已断开";
            break;
        }
        if (bufType == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) {
            connected_.store(false);
            authenticated_.store(false);
            FailAllPending("VTube Studio closed connection");
            std::lock_guard<std::mutex> lk(stateMu_);
            statusText_ = "VTube Studio 已关闭连接";
            break;
        }
        if (bytesRead > 0) {
            messageBuf.append(chunk.data(), bytesRead);
        }
        if (bufType == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) {
            try {
                Json msg = Json::parse(messageBuf);
                const std::string reqId = msg.value("requestID", "");
                bool matchedPending = false;
                if (!reqId.empty()) {
                    std::lock_guard<std::mutex> lk(pendingMu_);
                    auto it = pending_.find(reqId);
                    if (it != pending_.end()) {
                        it->second->response = std::move(msg);
                        it->second->done = true;
                        pending_.erase(it);
                        pendingCv_.notify_all();
                        matchedPending = true;
                    }
                }
                if (!matchedPending) {
                    const std::string msgType = msg.value("messageType", "");
                    if (msgType.size() >= 5 && msgType.ends_with("Event")) {
                        Json data = msg.contains("data") ? msg["data"] : Json::object();
                        {
                            std::lock_guard<std::mutex> elk(eventMu_);
                            if (!stopEvents_) {
                                eventQueue_.emplace_back(msgType, std::move(data));
                            }
                        }
                        eventCv_.notify_one();
                    }
                }
            } catch (...) {}
            messageBuf.clear();
        }
    }
}

bool VtsWsClient::SendRequest(const std::string& messageType,
                              const Json& data,
                              Json& outResponse,
                              std::string& outError,
                              int timeoutMs) {
    outError.clear();
    outResponse = Json{};
    if (!connected_.load() || !hWebSocket_) {
        outError = "尚未连接到 VTube Studio";
        return false;
    }

    const std::string reqId = "vtsgrad_" + std::to_string(reqSeq_.fetch_add(1));
    Json payload = {
        {"apiName", "VTubeStudioPublicAPI"},
        {"apiVersion", "1.0"},
        {"requestID", reqId},
        {"messageType", messageType}
    };
    if (!data.is_null() && !data.empty()) {
        payload["data"] = data;
    }
    const std::string text = payload.dump();

    auto call = std::make_shared<PendingCall>();
    {
        std::lock_guard<std::mutex> lk(pendingMu_);
        pending_[reqId] = call;
    }

    {
        std::lock_guard<std::mutex> sendLk(sendMu_);
        if (!hWebSocket_) {
            std::lock_guard<std::mutex> lk(pendingMu_);
            pending_.erase(reqId);
            outError = "WebSocket 未打开";
            return false;
        }
        const DWORD st = WinHttpWebSocketSend(
            static_cast<HINTERNET>(hWebSocket_),
            WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
            const_cast<char*>(text.data()),
            static_cast<DWORD>(text.size()));
        if (st != ERROR_SUCCESS) {
            std::lock_guard<std::mutex> lk(pendingMu_);
            pending_.erase(reqId);
            outError = "发送请求到 VTube Studio 失败 (code " + std::to_string(st) + ")";
            return false;
        }
    }

    std::unique_lock<std::mutex> lk(pendingMu_);
    const bool ok = pendingCv_.wait_for(lk, std::chrono::milliseconds(timeoutMs), [&] { return call->done; });
    if (!ok) {
        pending_.erase(reqId);
        outError = "等待 VTube Studio 响应超时 (" + messageType + ")";
        return false;
    }
    if (call->failed) {
        outError = call->error;
        return false;
    }
    outResponse = std::move(call->response);
    return true;
}

bool VtsWsClient::QueryCurrentModel(VtsCurrentModelInfo& outInfo, std::string& outError) {
    outInfo = {};
    Json resp;
    if (!SendRequest("CurrentModelRequest", Json::object(), resp, outError, 10000)) {
        return false;
    }
    if (resp.value("messageType", "") == "APIError") {
        outError = resp["data"].value("message", "CurrentModelRequest error");
        return false;
    }
    if (resp.contains("data") && resp["data"].is_object()) {
        const auto& d = resp["data"];
        outInfo.modelLoaded = d.value("modelLoaded", false);
        outInfo.modelName = d.value("modelName", "");
        outInfo.modelID = d.value("modelID", "");
        outInfo.vtsModelName = d.value("vtsModelName", "");
        outInfo.live2DModelName = d.value("live2DModelName", "");
    }

    // Best-effort folder info query
    Json folderResp;
    std::string ignoredErr;
    if (SendRequest("VTSFolderInfoRequest", Json::object(), folderResp, ignoredErr, 5000)) {
        if (folderResp.contains("data") && folderResp["data"].is_object()) {
            outInfo.vtsModelsFolder = folderResp["data"].value("models", "");
        }
    }

    // Best-effort hotkey inspection: collect all hotkeys and find ReloadTextures (enum 7 / "ReloadTextures")
    if (outInfo.modelLoaded) {
        Json hkResp;
        if (SendRequest("HotkeysInCurrentModelRequest", Json::object(), hkResp, ignoredErr, 5000)) {
            if (hkResp.contains("data") && hkResp["data"].contains("availableHotkeys") &&
                hkResp["data"]["availableHotkeys"].is_array()) {
                for (const auto& hk : hkResp["data"]["availableHotkeys"]) {
                    if (!hk.is_object()) continue;
                    std::string typeStr;
                    int typeNum = -1;
                    if (hk.contains("type")) {
                        if (hk["type"].is_string()) typeStr = hk["type"].get<std::string>();
                        else if (hk["type"].is_number_integer()) {
                            typeNum = hk["type"].get<int>();
                            typeStr = std::to_string(typeNum);
                        }
                    }
                    VtsHotkeyInfo item;
                    item.hotkeyId = hk.value("hotkeyID", "");
                    item.name = hk.value("name", "");
                    item.type = typeStr;
                    item.file = hk.value("file", "");
                    if (!item.hotkeyId.empty()) {
                        outInfo.availableHotkeys.push_back(item);
                    }
                    if (!outInfo.hasReloadTexturesHotkey && (typeStr == "ReloadTextures" || typeNum == 7)) {
                        outInfo.hasReloadTexturesHotkey = true;
                        outInfo.reloadTexturesHotkeyId = item.hotkeyId;
                        outInfo.reloadTexturesHotkeyName = item.name.empty() ? "ReloadTextures" : item.name;
                    }
                }
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk(stateMu_);
        cachedReloadModelId_ = outInfo.modelID;
        cachedReloadHotkeyId_ = outInfo.hasReloadTexturesHotkey ? outInfo.reloadTexturesHotkeyId : "";
    }
    return true;
}

bool VtsWsClient::PickArtMeshesInVts(const std::vector<std::string>& preselected,
                                     std::vector<std::string>& outSelected,
                                     std::string& outError) {
    outSelected.clear();
    Json resp;
    Json reqData = {
        {"textOverride", "请选择要添加渐变映射图层的 ArtMesh（可多选），完成后点击确认"},
        {"helpOverride", "勾选后点击确认，选中的 ArtMesh 将自动同步到纹理集渐变映射图层。"},
        {"requestedArtMeshCount", 0},
        {"activeArtMeshes", preselected}
    };
    if (!SendRequest("ArtMeshSelectionRequest", reqData, resp, outError, 120000)) {
        return false;
    }
    if (resp.value("messageType", "") == "APIError") {
        outError = resp["data"].value("message", "ArtMeshSelectionRequest failed");
        return false;
    }
    if (resp.contains("data") && resp["data"].is_object()) {
        const auto& d = resp["data"];
        if (!d.value("success", false)) {
            outError = "已在 VTube Studio 中取消网格选择";
            return false;
        }
        if (d.contains("activeArtMeshes") && d["activeArtMeshes"].is_array()) {
            for (const auto& m : d["activeArtMeshes"]) {
                if (m.is_string()) outSelected.push_back(m.get<std::string>());
            }
        }
    }
    return true;
}

bool VtsWsClient::HighlightArtMeshInVts(const std::string& meshId, bool clearOnly, std::string& outError) {
    Json resp;
    Json reqData;
    if (clearOnly || meshId.empty()) {
        reqData = {
            {"colorTint", {{"colorR", 255}, {"colorG", 255}, {"colorB", 255}, {"colorA", 255}}},
            {"artMeshMatcher", {{"tintAll", true}}}
        };
    } else {
        reqData = {
            {"colorTint", {
                {"colorR", 120}, {"colorG", 240}, {"colorB", 255}, {"colorA", 255},
                {"mixWithSceneLightingColor", 0.25}
            }},
            {"artMeshMatcher", {
                {"tintAll", false},
                {"nameExact", Json::array({meshId})}
            }}
        };
    }
    if (!SendRequest("ColorTintRequest", reqData, resp, outError, 4000)) {
        return false;
    }
    if (resp.value("messageType", "") == "APIError") {
        outError = resp["data"].value("message", "ColorTintRequest error");
        return false;
    }
    return true;
}

bool VtsWsClient::HotReloadTexturesInVts(const std::string& currentModelId,
                                         bool allowModelReloadFallback,
                                         std::string& outMethodUsed,
                                         std::string& outError) {
    outMethodUsed.clear();
    outError.clear();
    if (!authenticated_.load()) {
        outError = "未认证连接到 VTube Studio";
        return false;
    }

    // Fast path: immediately trigger cached ReloadTextures hotkey if known for current model!
    std::string cachedHkId;
    {
        std::lock_guard<std::mutex> lk(stateMu_);
        if (!cachedReloadHotkeyId_.empty() &&
            (currentModelId.empty() || cachedReloadModelId_ == currentModelId)) {
            cachedHkId = cachedReloadHotkeyId_;
        }
    }
    if (!cachedHkId.empty()) {
        Json trigResp;
        std::string fastErr;
        if (SendRequest("HotkeyTriggerRequest", {{"hotkeyID", cachedHkId}}, trigResp, fastErr, 5000) &&
            trigResp.value("messageType", "") != "APIError") {
            outMethodUsed = "hotkey";
            return true;
        }
    }

    // Re-check current model & hotkeys freshly
    VtsCurrentModelInfo info;
    std::string qErr;
    if (QueryCurrentModel(info, qErr) && info.hasReloadTexturesHotkey && !info.reloadTexturesHotkeyId.empty()) {
        Json trigResp;
        if (SendRequest("HotkeyTriggerRequest", {{"hotkeyID", info.reloadTexturesHotkeyId}}, trigResp, outError, 10000)) {
            if (trigResp.value("messageType", "") != "APIError") {
                outMethodUsed = "hotkey";
                return true;
            }
        }
    }

    // Fallback: reload the same model via ModelLoadRequest so VTS reads new PNGs immediately!
    const std::string targetModelId = !info.modelID.empty() ? info.modelID : currentModelId;
    if (allowModelReloadFallback && !targetModelId.empty()) {
        Json loadResp;
        if (SendRequest("ModelLoadRequest", {{"modelID", targetModelId}}, loadResp, outError, 15000)) {
            if (loadResp.value("messageType", "") != "APIError") {
                outMethodUsed = "model_reload";
                return true;
            }
            outError = loadResp["data"].value("message", "ModelLoadRequest failed");
            return false;
        }
        return false;
    }

    outError = "当前 VTS 模型尚未配置「重新加载纹理 (ReloadTextures)」热键，且未启用重载模型回退。";
    return false;
}

std::vector<std::string> VtsWsClient::DiscoverVtsModelsDirectories(const std::string& vtsModelsFolderHint,
                                                                   const std::string& customRoot) {
    std::vector<std::string> candidates;
    std::unordered_set<std::string> seen;
    auto pushDir = [&](const fs::path& p) {
        std::error_code ec;
        if (p.empty() || !fs::is_directory(p, ec)) return;
        const std::string norm = Utf8FromPath(fs::absolute(p, ec).lexically_normal());
        const std::string key = LowerAscii(norm);
        if (seen.insert(key).second) candidates.push_back(norm);
    };

    if (!customRoot.empty()) pushDir(PathFromUtf8(customRoot));

    const std::string folderSub = vtsModelsFolderHint.empty() ? "Live2DModels" : vtsModelsFolderHint;
    // If hint itself is already an absolute path
    {
        const fs::path hintPath = PathFromUtf8(folderSub);
        if (hintPath.is_absolute()) pushDir(hintPath);
    }

    // 1. Inspect running "VTube Studio.exe" process executable path!
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                const std::string exeName = LowerAscii(WideToUtf8(pe.szExeFile));
                if (exeName == "vtube studio.exe") {
                    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                    if (hProc) {
                        wchar_t buf[MAX_PATH * 4]{};
                        DWORD len = static_cast<DWORD>(std::size(buf));
                        if (QueryFullProcessImageNameW(hProc, 0, buf, &len) && len > 0) {
                            const fs::path exeDir = fs::path(buf).parent_path();
                            pushDir(exeDir / "VTube Studio_Data" / "StreamingAssets" / PathFromUtf8(folderSub));
                            pushDir(exeDir / "VTube Studio_Data" / "StreamingAssets" / "Live2DModels");
                        }
                        CloseHandle(hProc);
                    }
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }

    // 2. Common Steam installation paths across drives C..Z
    const std::vector<std::string> rels = {
        "Program Files (x86)\\Steam\\steamapps\\common\\VTube Studio\\VTube Studio_Data\\StreamingAssets\\" + folderSub,
        "SteamLibrary\\steamapps\\common\\VTube Studio\\VTube Studio_Data\\StreamingAssets\\" + folderSub,
        "Steam\\steamapps\\common\\VTube Studio\\VTube Studio_Data\\StreamingAssets\\" + folderSub,
        "Games\\Steam\\steamapps\\common\\VTube Studio\\VTube Studio_Data\\StreamingAssets\\" + folderSub
    };
    for (char drv = 'C'; drv <= 'Z'; ++drv) {
        const std::string root = std::string(1, drv) + ":\\";
        for (const auto& rel : rels) {
            pushDir(PathFromUtf8(root + rel));
        }
    }

    return candidates;
}

bool VtsWsClient::ResolveModel3PathOnDisk(const VtsCurrentModelInfo& info,
                                          const std::string& customRoot,
                                          std::string& outModel3Path,
                                          std::string& outDiagnostic) {
    outModel3Path.clear();
    outDiagnostic.clear();
    if (!info.modelLoaded) {
        outDiagnostic = "VTube Studio 当前未加载任何模型";
        return false;
    }

    const auto roots = DiscoverVtsModelsDirectories(info.vtsModelsFolder, customRoot);
    if (roots.empty()) {
        outDiagnostic = "未自动检测到 VTube Studio 的 Live2DModels 目录，请点击「手动选择 .model3.json」";
        return false;
    }

    const std::string targetVtsLower = LowerAscii(info.vtsModelName);
    const std::string targetL2dLower = LowerAscii(info.live2DModelName);
    std::string fallbackCandidate;

    for (const auto& rootStr : roots) {
        const fs::path root = PathFromUtf8(rootStr);
        std::error_code ec;
        for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
             it != end; it.increment(ec)) {
            if (ec) { ec.clear(); continue; }
            if (it.depth() > 3) { it.disable_recursion_pending(); continue; }
            if (!it->is_regular_file(ec)) continue;
            const fs::path p = it->path();
            const std::string fnameLower = LowerAscii(Utf8FromPath(p.filename()));

            // Exact .vtube.json match (verifies ModelID when possible)
            if (!targetVtsLower.empty() && fnameLower == targetVtsLower) {
                std::ifstream ifs(p);
                if (ifs) {
                    try {
                        Json vj = Json::parse(ifs);
                        const std::string fileModelId = vj.value("ModelID", "");
                        std::string l2dRel = info.live2DModelName;
                        if (vj.contains("FileReferences") && vj["FileReferences"].is_object()) {
                            const std::string r = vj["FileReferences"].value("Model", "");
                            if (!r.empty()) l2dRel = r;
                        }
                        const fs::path m3 = (p.parent_path() / PathFromUtf8(l2dRel)).lexically_normal();
                        if (fs::is_regular_file(m3, ec)) {
                            if (info.modelID.empty() || fileModelId == info.modelID) {
                                outModel3Path = Utf8FromPath(m3);
                                return true;
                            }
                            if (fallbackCandidate.empty()) fallbackCandidate = Utf8FromPath(m3);
                        }
                    } catch (...) {}
                }
            }

            if (!targetL2dLower.empty() && fnameLower == targetL2dLower && fallbackCandidate.empty()) {
                fallbackCandidate = Utf8FromPath(p);
            }
        }
    }

    if (!fallbackCandidate.empty()) {
        outModel3Path = fallbackCandidate;
        return true;
    }

    outDiagnostic = "已在 VTS 目录中找到 " + std::to_string(roots.size()) +
                    " 个候选根目录，但未匹配到模型文件 (" + info.live2DModelName + ")，请手动选择 .model3.json。";
    return false;
}

} // namespace vts_grad
