#include "AtlasEngine.hpp"
#include "VtsWsClient.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;
using Json = nlohmann::json;
using namespace vts_grad;

namespace {

std::atomic<bool> gRunning{true};
SOCKET gListenSock = INVALID_SOCKET;

BOOL WINAPI ConsoleCtrlHandler(DWORD ctrlType) {
    if (ctrlType == CTRL_C_EVENT || ctrlType == CTRL_CLOSE_EVENT || ctrlType == CTRL_BREAK_EVENT) {
        gRunning.store(false);
        if (gListenSock != INVALID_SOCKET) {
            closesocket(gListenSock);
            gListenSock = INVALID_SOCKET;
        }
        return TRUE;
    }
    return FALSE;
}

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

fs::path GetExecutableDir() {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (len == 0) return fs::current_path();
    return fs::path(buf).parent_path();
}

std::string Utf8FromPath(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string OpenModel3FileDialog() {
    wchar_t fileBuf[4096]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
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

struct AppState {
    std::mutex engineMu;
    AtlasEngine engine;
    VtsWsClient vts;
    VtsCurrentModelInfo vtsModel;
    std::string vtsDiagnostic;
    std::string customModelsRoot;
    std::string tokenFilePath;
    fs::path webDir;
};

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

Json BuildFullStateJson(AppState& app) {
    std::lock_guard<std::mutex> lk(app.engineMu);
    Json atlases = Json::array();
    for (const auto& a : app.engine.GetAtlases()) {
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
    for (const auto& m : app.engine.GetMeshes()) {
        meshes.push_back({
            {"id", m.artMeshId},
            {"partId", m.partId},
            {"partName", m.partName},
            {"textureIndex", m.textureIndex}
        });
    }
    Json parts = Json::array();
    for (const auto& p : app.engine.GetPartGroups()) {
        parts.push_back({
            {"partId", p.partId},
            {"partName", p.partName},
            {"meshIds", p.meshIds}
        });
    }
    Json layers = Json::array();
    for (const auto& l : app.engine.GetLayers()) {
        layers.push_back(LayerToJson(l));
    }
    Json presets = Json::array();
    for (const auto& p : AtlasEngine::GetBuiltInPresets()) {
        Json stops = Json::array();
        for (const auto& s : p.stops) {
            stops.push_back({{"position", s.position}, {"color", {s.color[0], s.color[1], s.color[2]}}});
        }
        presets.push_back({{"id", p.id}, {"nameZh", p.nameZh}, {"nameEn", p.nameEn}, {"stops", stops}});
    }

    return {
        {"vts", {
            {"connected", app.vts.IsConnected()},
            {"authenticated", app.vts.IsAuthenticated()},
            {"host", app.vts.GetHost()},
            {"port", app.vts.GetPort()},
            {"status", app.vts.GetStatusText()},
            {"diagnostic", app.vtsDiagnostic},
            {"modelLoaded", app.vtsModel.modelLoaded},
            {"modelName", app.vtsModel.modelName},
            {"modelID", app.vtsModel.modelID},
            {"vtsModelName", app.vtsModel.vtsModelName},
            {"live2DModelName", app.vtsModel.live2DModelName},
            {"hasReloadTexturesHotkey", app.vtsModel.hasReloadTexturesHotkey},
            {"reloadTexturesHotkeyName", app.vtsModel.reloadTexturesHotkeyName}
        }},
        {"model", {
            {"loaded", app.engine.IsLoaded()},
            {"name", app.engine.GetModelName()},
            {"dir", app.engine.GetModelDir()},
            {"model3Path", app.engine.GetModel3Path()},
            {"consentAccepted", app.engine.HasConsent()},
            {"hasOriginalBackup", app.engine.HasOriginalBackup()},
            {"backupDir", app.engine.GetBackupDirectory()},
            {"revision", app.engine.GetRevision()},
            {"atlases", atlases},
            {"affectedAtlases", app.engine.GetAffectedAtlasIndices()},
            {"meshes", meshes},
            {"partGroups", parts}
        }},
        {"layers", layers},
        {"presets", presets}
    };
}

bool SyncVtsModelAndLoad(AppState& app, std::string& outErr) {
    outErr.clear();
    VtsCurrentModelInfo info;
    if (!app.vts.QueryCurrentModel(info, outErr)) {
        std::lock_guard<std::mutex> lk(app.engineMu);
        app.vtsDiagnostic = outErr;
        return false;
    }

    std::string model3Path;
    std::string diag;
    const bool found = VtsWsClient::ResolveModel3PathOnDisk(info, app.customModelsRoot, model3Path, diag);

    std::lock_guard<std::mutex> lk(app.engineMu);
    app.vtsModel = info;
    if (!info.modelLoaded) {
        app.vtsDiagnostic = "VTube Studio 当前未加载模型，请先在 VTS 中加载一个 Live2D 模型。";
        return true;
    }
    if (!found) {
        app.vtsDiagnostic = diag;
        return true;
    }
    std::string loadErr;
    if (!app.engine.LoadModelFromModel3Json(model3Path, loadErr)) {
        app.vtsDiagnostic = "定位到模型文件但加载失败: " + loadErr;
        return false;
    }
    app.vtsDiagnostic.clear();
    return true;
}

struct HttpRequest {
    std::string method;
    std::string path;
    std::unordered_map<std::string, std::string> query;
    std::string body;
};

std::string UrlDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            const char hex[3] = {s[i + 1], s[i + 2], 0};
            char* end = nullptr;
            const long v = std::strtol(hex, &end, 16);
            if (end && *end == '\0') {
                out.push_back(static_cast<char>(v));
                i += 2;
                continue;
            }
        } else if (s[i] == '+') {
            out.push_back(' ');
            continue;
        }
        out.push_back(s[i]);
    }
    return out;
}

bool ReadHttpRequest(SOCKET sock, HttpRequest& req) {
    std::string raw;
    raw.reserve(4096);
    char buf[4096];
    std::size_t headerEnd = std::string::npos;
    while (headerEnd == std::string::npos) {
        const int n = recv(sock, buf, sizeof(buf), 0);
        if (n <= 0) return false;
        raw.append(buf, n);
        headerEnd = raw.find("\r\n\r\n");
        if (raw.size() > 65536 && headerEnd == std::string::npos) return false;
    }

    const std::string headerPart = raw.substr(0, headerEnd);
    std::istringstream iss(headerPart);
    std::string reqLine;
    if (!std::getline(iss, reqLine)) return false;
    if (!reqLine.empty() && reqLine.back() == '\r') reqLine.pop_back();

    std::istringstream rl(reqLine);
    std::string target;
    rl >> req.method >> target;
    if (req.method.empty() || target.empty()) return false;

    const auto qPos = target.find('?');
    if (qPos != std::string::npos) {
        req.path = target.substr(0, qPos);
        std::istringstream qs(target.substr(qPos + 1));
        std::string pair;
        while (std::getline(qs, pair, '&')) {
            const auto eq = pair.find('=');
            if (eq != std::string::npos) {
                req.query[UrlDecode(pair.substr(0, eq))] = UrlDecode(pair.substr(eq + 1));
            }
        }
    } else {
        req.path = target;
    }

    std::size_t contentLength = 0;
    std::string hLine;
    while (std::getline(iss, hLine)) {
        if (!hLine.empty() && hLine.back() == '\r') hLine.pop_back();
        const auto col = hLine.find(':');
        if (col == std::string::npos) continue;
        std::string key = hLine.substr(0, col);
        for (char& c : key) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (key == "content-length") {
            std::string val = hLine.substr(col + 1);
            contentLength = static_cast<std::size_t>(std::strtoull(val.c_str(), nullptr, 10));
        }
    }
    if (contentLength > 16 * 1024 * 1024) return false;

    req.body = raw.substr(headerEnd + 4);
    while (req.body.size() < contentLength) {
        const int n = recv(sock, buf, sizeof(buf), 0);
        if (n <= 0) break;
        req.body.append(buf, n);
    }
    if (req.body.size() > contentLength) req.body.resize(contentLength);
    return true;
}

void SendHttpResponse(SOCKET sock, int status, const char* statusText,
                      const char* contentType, const void* data, std::size_t len) {
    std::ostringstream oss;
    oss << "HTTP/1.1 " << status << " " << statusText << "\r\n"
        << "Content-Type: " << contentType << "\r\n"
        << "Content-Length: " << len << "\r\n"
        << "Cache-Control: no-store\r\n"
        << "Connection: close\r\n\r\n";
    const std::string hdr = oss.str();
    send(sock, hdr.data(), static_cast<int>(hdr.size()), 0);
    std::size_t sent = 0;
    const char* ptr = static_cast<const char*>(data);
    while (sent < len) {
        const int chunk = static_cast<int>(std::min<std::size_t>(len - sent, 65536));
        const int n = send(sock, ptr + sent, chunk, 0);
        if (n <= 0) break;
        sent += static_cast<std::size_t>(n);
    }
}

void SendJson(SOCKET sock, const Json& j, int status = 200) {
    const std::string s = j.dump();
    SendHttpResponse(sock, status, status == 200 ? "OK" : "Bad Request",
                     "application/json; charset=utf-8", s.data(), s.size());
}

void HandleClient(SOCKET sock, AppState* app) {
    DWORD timeoutMs = 150000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

    HttpRequest req;
    if (!ReadHttpRequest(sock, req)) {
        closesocket(sock);
        return;
    }

    auto parseBody = [&]() -> Json {
        if (req.body.empty()) return Json::object();
        try { return Json::parse(req.body); } catch (...) { return Json::object(); }
    };

    if (req.method == "GET" && (req.path == "/" || req.path == "/index.html")) {
        const fs::path htmlPath = app->webDir / "index.html";
        std::ifstream ifs(htmlPath, std::ios::binary);
        if (!ifs) {
            const std::string msg = "Missing web/index.html next to executable.";
            SendHttpResponse(sock, 404, "Not Found", "text/plain; charset=utf-8", msg.data(), msg.size());
        } else {
            std::string html((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            SendHttpResponse(sock, 200, "OK", "text/html; charset=utf-8", html.data(), html.size());
        }
    } else if (req.method == "GET" && req.path == "/api/state") {
        SendJson(sock, {{"ok", true}, {"state", BuildFullStateJson(*app)}});
    } else if (req.method == "GET" && req.path == "/api/atlas/image") {
        const int idx = req.query.count("index") ? std::atoi(req.query["index"].c_str()) : 0;
        const bool edited = !req.query.count("mode") || req.query["mode"] != "original";
        const int maxSide = req.query.count("max") ? std::atoi(req.query["max"].c_str()) : 1024;
        std::vector<uint8_t> png;
        std::string err;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            ok = app->engine.EncodeAtlasPreviewPng(idx, edited, maxSide, png, err);
        }
        if (!ok) {
            SendJson(sock, {{"ok", false}, {"error", err}}, 400);
        } else {
            SendHttpResponse(sock, 200, "OK", "image/png", png.data(), png.size());
        }
    } else if (req.method == "GET" && req.path == "/api/atlas/uvs") {
        const int idx = req.query.count("index") ? std::atoi(req.query["index"].c_str()) : 0;
        Json arr = Json::array();
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            for (const auto& m : app->engine.GetMeshes()) {
                if (m.textureIndex != idx) continue;
                Json tris = Json::array();
                const std::size_t triCount = m.indices.size() / 3;
                const std::size_t step = (triCount > 300) ? (triCount / 300) : 1;
                for (std::size_t t = 0; t < triCount; t += step) {
                    const uint16_t i0 = m.indices[t * 3 + 0];
                    const uint16_t i1 = m.indices[t * 3 + 1];
                    const uint16_t i2 = m.indices[t * 3 + 2];
                    if (i0 >= m.uvs.size() || i1 >= m.uvs.size() || i2 >= m.uvs.size()) continue;
                    tris.push_back({
                        m.uvs[i0][0], m.uvs[i0][1],
                        m.uvs[i1][0], m.uvs[i1][1],
                        m.uvs[i2][0], m.uvs[i2][1]
                    });
                }
                arr.push_back({
                    {"id", m.artMeshId},
                    {"partName", m.partName},
                    {"bbox", {m.uvMinU, m.uvMinV, m.uvMaxU, m.uvMaxV}},
                    {"tris", std::move(tris)}
                });
            }
        }
        SendJson(sock, {{"ok", true}, {"index", idx}, {"meshes", arr}});
    } else if (req.method == "POST" && req.path == "/api/atlas/hit-test") {
        const Json body = parseBody();
        const int idx = body.value("atlasIndex", 0);
        const float u = body.value("u", -1.0f);
        const float v = body.value("v", -1.0f);
        std::vector<std::string> hits;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            hits = app->engine.HitTestMeshesAtUv(idx, u, v);
        }
        SendJson(sock, {{"ok", true}, {"hits", hits}});
    } else if (req.method == "POST" && req.path == "/api/vts/connect") {
        const Json body = parseBody();
        const std::string host = body.value("host", "127.0.0.1");
        const int port = body.value("port", 8001);
        std::string err;
        if (!app->vts.ConnectAndAuthenticate(host, port, app->tokenFilePath, err)) {
            SendJson(sock, {{"ok", false}, {"error", err}, {"state", BuildFullStateJson(*app)}});
        } else {
            std::string syncErr;
            SyncVtsModelAndLoad(*app, syncErr);
            SendJson(sock, {{"ok", true}, {"warning", syncErr}, {"state", BuildFullStateJson(*app)}});
        }
    } else if (req.method == "POST" && req.path == "/api/vts/disconnect") {
        app->vts.Disconnect();
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            app->vtsModel = {};
            app->vtsDiagnostic.clear();
        }
        SendJson(sock, {{"ok", true}, {"state", BuildFullStateJson(*app)}});
    } else if (req.method == "POST" && req.path == "/api/vts/sync-model") {
        std::string err;
        const bool ok = SyncVtsModelAndLoad(*app, err);
        SendJson(sock, {{"ok", ok}, {"error", err}, {"state", BuildFullStateJson(*app)}});
    } else if (req.method == "POST" && req.path == "/api/vts/pick-meshes") {
        const Json body = parseBody();
        const std::string layerId = body.value("layerId", "");
        std::vector<std::string> preselected;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            for (const auto& l : app->engine.GetLayers()) {
                if (l.id == layerId) { preselected = l.meshIds; break; }
            }
        }
        std::vector<std::string> picked;
        std::string err;
        if (!app->vts.PickArtMeshesInVts(preselected, picked, err)) {
            SendJson(sock, {{"ok", false}, {"error", err}});
        } else {
            {
                std::lock_guard<std::mutex> lk(app->engineMu);
                auto layers = app->engine.GetLayers();
                for (auto& l : layers) {
                    if (l.id == layerId) {
                        l.meshIds = picked;
                        break;
                    }
                }
                app->engine.SetLayers(std::move(layers));
            }
            SendJson(sock, {{"ok", true}, {"meshIds", picked}, {"state", BuildFullStateJson(*app)}});
        }
    } else if (req.method == "POST" && req.path == "/api/vts/highlight-mesh") {
        const Json body = parseBody();
        const std::string meshId = body.value("meshId", "");
        const bool clear = body.value("clear", false);
        std::string err;
        const bool ok = app->vts.IsAuthenticated() && app->vts.HighlightArtMeshInVts(meshId, clear, err);
        SendJson(sock, {{"ok", ok}, {"error", err}});
    } else if (req.method == "POST" && req.path == "/api/vts/reload-textures") {
        const Json body = parseBody();
        const bool allowFallback = body.value("allowModelReloadFallback", true);
        std::string modelId;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            modelId = app->vtsModel.modelID;
        }
        std::string methodUsed, err;
        const bool ok = app->vts.HotReloadTexturesInVts(modelId, allowFallback, methodUsed, err);
        SendJson(sock, {{"ok", ok}, {"method", methodUsed}, {"error", err}, {"state", BuildFullStateJson(*app)}});
    } else if (req.method == "POST" && req.path == "/api/model/load") {
        const Json body = parseBody();
        const std::string path = body.value("model3Path", "");
        std::string err;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            ok = app->engine.LoadModelFromModel3Json(path, err);
            if (ok) app->vtsDiagnostic.clear();
        }
        SendJson(sock, {{"ok", ok}, {"error", err}, {"state", BuildFullStateJson(*app)}});
    } else if (req.method == "POST" && req.path == "/api/model/browse") {
        const std::string chosen = OpenModel3FileDialog();
        if (chosen.empty()) {
            SendJson(sock, {{"ok", false}, {"cancelled", true}});
        } else {
            std::string err;
            bool ok = false;
            {
                std::lock_guard<std::mutex> lk(app->engineMu);
                ok = app->engine.LoadModelFromModel3Json(chosen, err);
                if (ok) app->vtsDiagnostic.clear();
            }
            SendJson(sock, {{"ok", ok}, {"error", err}, {"state", BuildFullStateJson(*app)}});
        }
    } else if (req.method == "POST" && req.path == "/api/model/open-folder") {
        std::string dir;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            dir = app->engine.GetModelDir();
        }
        if (dir.empty()) {
            SendJson(sock, {{"ok", false}, {"error", "当前未加载模型"}});
        } else {
            const std::wstring wDir = Utf8ToWide(dir);
            ShellExecuteW(nullptr, L"open", wDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            SendJson(sock, {{"ok", true}});
        }
    } else if (req.method == "POST" && req.path == "/api/consent/grant") {
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            app->engine.GrantConsent();
        }
        SendJson(sock, {{"ok", true}, {"state", BuildFullStateJson(*app)}});
    } else if (req.method == "POST" && req.path == "/api/backup/create") {
        std::string err;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            ok = app->engine.CreateOriginalBackup(false, err);
        }
        SendJson(sock, {{"ok", ok}, {"error", err}, {"state", BuildFullStateJson(*app)}});
    } else if (req.method == "POST" && req.path == "/api/backup/restore") {
        const Json body = parseBody();
        const bool hotReload = body.value("hotReloadVts", true);
        const bool allowFallback = body.value("allowModelReloadFallback", true);
        std::string err, modelId;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            ok = app->engine.RestoreOriginalBackup(err);
            modelId = app->vtsModel.modelID;
        }
        std::string reloadMethod, reloadErr;
        if (ok && hotReload && app->vts.IsAuthenticated()) {
            app->vts.HotReloadTexturesInVts(modelId, allowFallback, reloadMethod, reloadErr);
        }
        SendJson(sock, {{"ok", ok}, {"error", err}, {"reloadMethod", reloadMethod},
                        {"reloadError", reloadErr}, {"state", BuildFullStateJson(*app)}});
    } else if (req.method == "POST" && req.path == "/api/layers/update") {
        const Json body = parseBody();
        std::vector<GradientMapLayer> next;
        if (body.contains("layers") && body["layers"].is_array()) {
            int idx = 0;
            for (const auto& item : body["layers"]) {
                if (item.is_object()) next.push_back(JsonToLayer(item, idx++));
            }
        }
        uint64_t rev = 0;
        std::vector<int> affected;
        std::string err;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            app->engine.SetLayers(std::move(next));
            app->engine.EnsureComposed(err);
            rev = app->engine.GetRevision();
            affected = app->engine.GetAffectedAtlasIndices();
        }
        SendJson(sock, {{"ok", true}, {"revision", rev}, {"affectedAtlases", affected}});
    } else if (req.method == "POST" && req.path == "/api/save") {
        const Json body = parseBody();
        const bool autoBackup = body.value("autoBackup", true);
        const bool hotReload = body.value("hotReloadVts", true);
        const bool allowFallback = body.value("allowModelReloadFallback", true);
        std::vector<std::string> savedFiles;
        std::string err, modelId;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            if (!app->engine.HasConsent()) {
                err = "请先阅读并确认使用前风险、原画师授权及备份须知";
            } else {
                ok = app->engine.SaveAffectedAtlases(autoBackup, savedFiles, err);
                modelId = app->vtsModel.modelID;
            }
        }
        std::string reloadMethod, reloadErr;
        bool reloaded = false;
        if (ok && hotReload && app->vts.IsAuthenticated()) {
            reloaded = app->vts.HotReloadTexturesInVts(modelId, allowFallback, reloadMethod, reloadErr);
        }
        SendJson(sock, {
            {"ok", ok},
            {"error", err},
            {"savedFiles", savedFiles},
            {"reloaded", reloaded},
            {"reloadMethod", reloadMethod},
            {"reloadError", reloadErr},
            {"state", BuildFullStateJson(*app)}
        });
    } else {
        const std::string nf = "Not Found";
        SendHttpResponse(sock, 404, "Not Found", "text/plain", nf.data(), nf.size());
    }

    closesocket(sock);
}

} // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);

    int httpPort = 18088;
    std::string vtsHost = "127.0.0.1";
    int vtsPort = 8001;
    bool openBrowser = true;
    std::string initialModelPath;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--port" && i + 1 < argc) httpPort = std::atoi(argv[++i]);
        else if (arg == "--vts-host" && i + 1 < argc) vtsHost = argv[++i];
        else if (arg == "--vts-port" && i + 1 < argc) vtsPort = std::atoi(argv[++i]);
        else if (arg == "--no-browser") openBrowser = false;
        else if (arg == "--model" && i + 1 < argc) initialModelPath = argv[++i];
    }

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        std::fprintf(stderr, "[VtsTextureGradientStudio] WSAStartup failed.\n");
        return 1;
    }

    AppState app;
    const fs::path exeDir = GetExecutableDir();
    app.webDir = exeDir / "web";
    if (!fs::is_directory(app.webDir)) {
        app.webDir = fs::current_path() / "web";
    }
    app.tokenFilePath = Utf8FromPath(exeDir / ".vts_auth_token.json");

    if (!initialModelPath.empty()) {
        std::string err;
        if (!app.engine.LoadModelFromModel3Json(initialModelPath, err)) {
            std::fprintf(stderr, "[VtsTextureGradientStudio] Warning: %s\n", err.c_str());
        }
    }

    SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (srv == INVALID_SOCKET) {
        std::fprintf(stderr, "[VtsTextureGradientStudio] socket() failed.\n");
        WSACleanup();
        return 1;
    }
    int opt = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(httpPort));
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (bind(srv, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        listen(srv, SOMAXCONN) == SOCKET_ERROR) {
        std::fprintf(stderr, "[VtsTextureGradientStudio] Cannot bind 127.0.0.1:%d\n", httpPort);
        closesocket(srv);
        WSACleanup();
        return 1;
    }
    gListenSock = srv;

    const std::string uiUrl = "http://127.0.0.1:" + std::to_string(httpPort);
    std::printf("==============================================================\n");
    std::printf("  VTS Texture Gradient Studio (VTube Studio Plugin)\n");
    std::printf("  UI URL   : %s\n", uiUrl.c_str());
    std::printf("  VTS API  : ws://%s:%d\n", vtsHost.c_str(), vtsPort);
    std::printf("  Press Ctrl+C to stop.\n");
    std::printf("==============================================================\n");
    std::fflush(stdout);

    if (openBrowser) {
        const std::wstring wUrl = Utf8ToWide(uiUrl);
        ShellExecuteW(nullptr, L"open", wUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    // Attempt silent initial VTS connection in background so startup is instant
    std::thread([&app, vtsHost, vtsPort]() {
        std::string err;
        if (app.vts.ConnectAndAuthenticate(vtsHost, vtsPort, app.tokenFilePath, err)) {
            std::string syncErr;
            SyncVtsModelAndLoad(app, syncErr);
        }
    }).detach();

    while (gRunning.load()) {
        SOCKET client = accept(srv, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            if (!gRunning.load()) break;
            continue;
        }
        std::thread(HandleClient, client, &app).detach();
    }

    app.vts.Disconnect();
    if (gListenSock != INVALID_SOCKET) {
        closesocket(gListenSock);
        gListenSock = INVALID_SOCKET;
    }
    WSACleanup();
    return 0;
}
