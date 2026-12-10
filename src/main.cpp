#include "AppController.hpp"
#include "DesktopGui.hpp"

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
#include <memory>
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
DesktopGui* gGui = nullptr;

BOOL WINAPI ConsoleCtrlHandler(DWORD ctrlType) {
    if (ctrlType == CTRL_C_EVENT || ctrlType == CTRL_CLOSE_EVENT || ctrlType == CTRL_BREAK_EVENT) {
        gRunning.store(false);
        if (gGui) gGui->RequestQuit();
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

fs::path PathFromUtf8(const std::string& utf8) {
    if (utf8.empty()) return {};
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

std::string Utf8FromPath(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::string OpenModel3FileDialog(HWND owner = nullptr) {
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

void HandleClient(SOCKET sock, AppController* app) {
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
        const fs::path htmlPath = PathFromUtf8(app->webDir) / "index.html";
        std::ifstream ifs(htmlPath, std::ios::binary);
        if (!ifs) {
            const std::string msg = "Missing web/index.html next to executable.";
            SendHttpResponse(sock, 404, "Not Found", "text/plain; charset=utf-8", msg.data(), msg.size());
        } else {
            std::string html((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
            SendHttpResponse(sock, 200, "OK", "text/html; charset=utf-8", html.data(), html.size());
        }
    } else if (req.method == "GET" && req.path == "/api/state") {
        SendJson(sock, {{"ok", true}, {"state", app->BuildFullStateJson()}});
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
        std::string err, warn;
        const bool ok = app->ConnectVts(host, port, err, warn);
        if (ok && gGui) gGui->SyncHotkeysNow();
        SendJson(sock, {{"ok", ok}, {"error", err}, {"warning", warn}, {"state", app->BuildFullStateJson()}});
    } else if (req.method == "POST" && req.path == "/api/vts/disconnect") {
        app->DisconnectVts();
        SendJson(sock, {{"ok", true}, {"state", app->BuildFullStateJson()}});
    } else if (req.method == "POST" && req.path == "/api/vts/sync-model") {
        std::string err;
        const bool ok = app->SyncVtsModelAndLoad(err);
        if (ok && gGui) gGui->SyncHotkeysNow();
        SendJson(sock, {{"ok", ok}, {"error", err}, {"state", app->BuildFullStateJson()}});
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
            SendJson(sock, {{"ok", true}, {"meshIds", picked}, {"state", app->BuildFullStateJson()}});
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
        SendJson(sock, {{"ok", ok}, {"method", methodUsed}, {"error", err}, {"state", app->BuildFullStateJson()}});
    } else if (req.method == "POST" && req.path == "/api/model/load") {
        const Json body = parseBody();
        const std::string path = body.value("model3Path", "");
        std::string err;
        const bool ok = app->LoadModelFile(path, err);
        if (ok && gGui) gGui->SyncHotkeysNow();
        SendJson(sock, {{"ok", ok}, {"error", err}, {"state", app->BuildFullStateJson()}});
    } else if (req.method == "POST" && req.path == "/api/model/browse") {
        const std::string chosen = OpenModel3FileDialog();
        if (chosen.empty()) {
            SendJson(sock, {{"ok", false}, {"cancelled", true}});
        } else {
            std::string err;
            const bool ok = app->LoadModelFile(chosen, err);
            if (ok && gGui) gGui->SyncHotkeysNow();
            SendJson(sock, {{"ok", ok}, {"error", err}, {"state", app->BuildFullStateJson()}});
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
        const Json body = parseBody();
        const bool remember = body.value("rememberForModel", true);
        app->GrantConsent(remember);
        SendJson(sock, {{"ok", true}, {"state", app->BuildFullStateJson()}});
    } else if (req.method == "POST" && req.path == "/api/backup/create") {
        std::string err;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            ok = app->engine.CreateOriginalBackup(false, err);
        }
        if (ok) app->AddLog("已备份原始纹理至模型目录 piylive_texture_backup/");
        SendJson(sock, {{"ok", ok}, {"error", err}, {"state", app->BuildFullStateJson()}});
    } else if (req.method == "POST" && req.path == "/api/backup/restore") {
        const Json body = parseBody();
        const bool hotReload = body.value("hotReloadVts", true);
        const bool allowFallback = body.value("allowModelReloadFallback", true);
        std::string targetName, reloadMethod, reloadErr, err;
        bool reloaded = false;
        const bool ok = app->SwitchToTextureSet(
            kTargetOriginal, "还原原图", hotReload, allowFallback,
            targetName, reloaded, reloadMethod, reloadErr, err);
        SendJson(sock, {{"ok", ok}, {"error", err}, {"reloadMethod", reloadMethod},
                        {"reloadError", reloadErr}, {"state", app->BuildFullStateJson()}});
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
            std::lock_guard<std::mutex> swLk(app->switchMu);
            std::lock_guard<std::mutex> lk(app->engineMu);
            if (!app->engine.HasConsent()) {
                err = "请先阅读并确认使用前风险、原画师授权及备份须知";
            } else {
                ok = app->engine.SaveAffectedAtlases(autoBackup, savedFiles, err);
                if (ok) {
                    std::string actErr;
                    app->presets.SetActiveTextureSetId("", actErr);
                }
                modelId = app->vtsModel.modelID;
            }
        }
        std::string reloadMethod, reloadErr;
        bool reloaded = false;
        if (ok && hotReload && app->vts.IsAuthenticated()) {
            reloaded = app->vts.HotReloadTexturesInVts(modelId, allowFallback, reloadMethod, reloadErr);
        }
        if (ok) app->AddLog("已直接覆盖保存纹理集" + std::string(reloaded ? "并刷新 VTS" : ""));
        SendJson(sock, {
            {"ok", ok},
            {"error", err},
            {"savedFiles", savedFiles},
            {"reloaded", reloaded},
            {"reloadMethod", reloadMethod},
            {"reloadError", reloadErr},
            {"state", app->BuildFullStateJson()}
        });

    // ---------- Custom Color Presets ----------
    } else if (req.method == "POST" && req.path == "/api/color-presets/save") {
        const Json body = parseBody();
        UserColorPreset incoming = JsonToUserColorPreset(body);
        UserColorPreset saved;
        std::string err;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            ok = app->presets.SaveColorPreset(std::move(incoming), saved, err);
        }
        if (ok) app->AddLog("已保存自定义颜色预设「" + saved.name + "」");
        SendJson(sock, {{"ok", ok}, {"error", err}, {"preset", UserColorPresetToJson(saved)},
                        {"state", app->BuildFullStateJson()}});
    } else if (req.method == "POST" && req.path == "/api/color-presets/delete") {
        const Json body = parseBody();
        const std::string id = body.value("id", "");
        std::string err;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            ok = app->presets.DeleteColorPreset(id, err);
        }
        if (ok) app->AddLog("已删除自定义颜色预设");
        SendJson(sock, {{"ok", ok}, {"error", err}, {"state", app->BuildFullStateJson()}});
    } else if (req.method == "POST" && req.path == "/api/color-presets/import") {
        const Json body = parseBody();
        std::vector<UserColorPreset> list;
        const Json& arr = (body.is_object() && body.contains("presets") && body["presets"].is_array())
            ? body["presets"]
            : body;
        if (arr.is_array()) {
            for (const auto& item : arr) {
                list.push_back(JsonToUserColorPreset(item));
            }
        }
        int count = 0;
        std::string err;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            ok = app->presets.ImportColorPresets(list, count, err);
        }
        if (ok) app->AddLog("已导入 " + std::to_string(count) + " 个自定义颜色预设");
        SendJson(sock, {{"ok", ok}, {"count", count}, {"error", err}, {"state", app->BuildFullStateJson()}});

    // ---------- Saved Texture Sets ----------
    } else if (req.method == "GET" && req.path == "/api/texture-sets/thumb") {
        const std::string id = req.query.count("id") ? req.query["id"] : "";
        std::string thumbPath;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            if (app->presets.FindTextureSet(id)) {
                thumbPath = app->presets.GetTextureSetThumbPath(id);
            }
        }
        if (thumbPath.empty()) {
            const std::string nf = "Not Found";
            SendHttpResponse(sock, 404, "Not Found", "text/plain", nf.data(), nf.size());
        } else {
            std::ifstream ifs(PathFromUtf8(thumbPath), std::ios::binary);
            if (!ifs) {
                const std::string nf = "Not Found";
                SendHttpResponse(sock, 404, "Not Found", "text/plain", nf.data(), nf.size());
            } else {
                std::string bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                SendHttpResponse(sock, 200, "OK", "image/png", bytes.data(), bytes.size());
            }
        }
    } else if (req.method == "POST" && req.path == "/api/texture-sets/save") {
        const Json body = parseBody();
        const std::string existingId = body.value("id", "");
        const std::string name = body.value("name", "");
        const std::string note = body.value("note", "");
        const bool updateHotkey = body.contains("hotkey") && body["hotkey"].is_object();
        const HotkeyBinding hk = updateHotkey ? JsonToHotkeyBinding(body["hotkey"]) : HotkeyBinding{};
        const bool applyNow = body.value("applyNow", true);
        const bool autoBackup = body.value("autoBackup", true);
        const bool hotReload = body.value("hotReloadVts", true);
        const bool allowFallback = body.value("allowModelReloadFallback", true);

        TextureSetEntry saved;
        std::vector<std::string> appliedFiles;
        bool reloaded = false;
        std::string reloadMethod, reloadErr, err;
        const bool ok = app->SaveCurrentAsTextureSet(
            existingId, name, note, updateHotkey, hk, applyNow, autoBackup, hotReload, allowFallback,
            saved, appliedFiles, reloaded, reloadMethod, reloadErr, err);
        if (ok && updateHotkey && gGui) gGui->SyncHotkeysNow();
        SendJson(sock, {
            {"ok", ok},
            {"error", err},
            {"textureSet", TextureSetToJson(saved)},
            {"appliedFiles", appliedFiles},
            {"reloaded", reloaded},
            {"reloadMethod", reloadMethod},
            {"reloadError", reloadErr},
            {"state", app->BuildFullStateJson()}
        });
    } else if (req.method == "POST" && req.path == "/api/texture-sets/apply") {
        const Json body = parseBody();
        const std::string id = body.value("id", "");
        const bool hotReload = body.value("hotReloadVts", true);
        const bool allowFallback = body.value("allowModelReloadFallback", true);

        std::string targetName, reloadMethod, reloadErr, err;
        bool reloaded = false;
        const bool ok = app->SwitchToTextureSet(
            id, "Web 面板切换", hotReload, allowFallback,
            targetName, reloaded, reloadMethod, reloadErr, err);
        SendJson(sock, {
            {"ok", ok},
            {"error", err},
            {"targetName", targetName},
            {"reloaded", reloaded},
            {"reloadMethod", reloadMethod},
            {"reloadError", reloadErr},
            {"state", app->BuildFullStateJson()}
        });
    } else if (req.method == "POST" && req.path == "/api/texture-sets/load-editor") {
        const Json body = parseBody();
        const std::string id = body.value("id", "");
        std::string err;
        const bool ok = app->LoadTextureSetIntoEditor(id, err);
        SendJson(sock, {{"ok", ok}, {"error", err}, {"state", app->BuildFullStateJson()}});
    } else if (req.method == "POST" && req.path == "/api/texture-sets/rename") {
        const Json body = parseBody();
        const std::string id = body.value("id", "");
        const std::string name = body.value("name", "");
        const std::string note = body.value("note", "");
        std::string err;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            ok = app->presets.RenameTextureSet(id, name, note, err);
        }
        if (ok) app->AddLog("已重命名纹理集为「" + name + "」");
        SendJson(sock, {{"ok", ok}, {"error", err}, {"state", app->BuildFullStateJson()}});
    } else if (req.method == "POST" && req.path == "/api/texture-sets/delete") {
        const Json body = parseBody();
        const std::string id = body.value("id", "");
        std::string err;
        bool ok = false;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            ok = app->presets.DeleteTextureSet(id, err);
        }
        if (ok) {
            app->AddLog("已删除保存的纹理集");
            if (gGui) gGui->SyncHotkeysNow();
        }
        SendJson(sock, {{"ok", ok}, {"error", err}, {"state", app->BuildFullStateJson()}});

    // ---------- Hotkey Settings ----------
    } else if (req.method == "POST" && req.path == "/api/hotkeys/update") {
        const Json body = parseBody();
        ModelHotkeySettings nextSettings;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            nextSettings = app->presets.GetHotkeySettings();
        }
        if (body.contains("globalHotkeysEnabled")) nextSettings.globalHotkeysEnabled = body["globalHotkeysEnabled"].get<bool>();
        if (body.contains("vtsEventHotkeysEnabled")) nextSettings.vtsEventHotkeysEnabled = body["vtsEventHotkeysEnabled"].get<bool>();
        if (body.contains("autoHotReloadVts")) nextSettings.autoHotReloadVts = body["autoHotReloadVts"].get<bool>();
        if (body.contains("allowModelReloadFallback")) nextSettings.allowModelReloadFallback = body["allowModelReloadFallback"].get<bool>();
        if (body.contains("restoreOriginalHotkey") && body["restoreOriginalHotkey"].is_object()) {
            nextSettings.restoreOriginalHotkey = JsonToHotkeyBinding(body["restoreOriginalHotkey"]);
        }
        if (body.contains("cycleNextHotkey") && body["cycleNextHotkey"].is_object()) {
            nextSettings.cycleNextHotkey = JsonToHotkeyBinding(body["cycleNextHotkey"]);
        }

        std::unordered_map<std::string, HotkeyBinding> setBindings;
        if (body.contains("bindings") && body["bindings"].is_object()) {
            for (auto it = body["bindings"].begin(); it != body["bindings"].end(); ++it) {
                if (it.value().is_object()) {
                    setBindings[it.key()] = JsonToHotkeyBinding(it.value());
                }
            }
        }

        std::string err;
        const bool ok = app->UpdateHotkeySettingsFull(nextSettings, setBindings, err);
        if (ok && gGui) gGui->SyncHotkeysNow();
        if (ok) app->AddLog("已更新并同步快捷键设置");
        SendJson(sock, {{"ok", ok}, {"error", err}, {"state", app->BuildFullStateJson()}});
    } else if (req.method == "POST" && req.path == "/api/hotkeys/cycle") {
        std::string nextId, targetName, reloadMethod, reloadErr, err;
        bool reloaded = false;
        const bool ok = app->CycleNextTextureSet(
            "Web 循环切换", nextId, targetName, reloaded, reloadMethod, reloadErr, err);
        SendJson(sock, {
            {"ok", ok},
            {"error", err},
            {"targetId", nextId},
            {"targetName", targetName},
            {"reloaded", reloaded},
            {"reloadMethod", reloadMethod},
            {"reloadError", reloadErr},
            {"state", app->BuildFullStateJson()}
        });
    } else if (req.method == "POST" && req.path == "/api/app/settings") {
        const Json body = parseBody();
        std::string err;
        bool ok = true;
        {
            std::lock_guard<std::mutex> lk(app->engineMu);
            StudioAppConfig cfg = app->presets.GetAppConfig();
            if (body.contains("minimizeToTray")) cfg.minimizeToTray = body["minimizeToTray"].get<bool>();
            if (body.contains("autoOpenBrowser")) cfg.autoOpenBrowser = body["autoOpenBrowser"].get<bool>();
            app->presets.SetAppConfig(cfg);
            ok = app->presets.SaveAppConfigFile(err);
        }
        app->NotifyStateChanged();
        SendJson(sock, {{"ok", ok}, {"error", err}, {"state", app->BuildFullStateJson()}});
    } else if (req.method == "POST" && req.path == "/api/app/open_browser") {
        if (gGui) {
            gGui->OpenWebEditorInBrowser();
        } else {
            const std::wstring wUrl = Utf8ToWide(app->uiUrl);
            if (!wUrl.empty()) {
                ShellExecuteW(nullptr, L"open", wUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
        }
        SendJson(sock, {{"ok", true}});
    } else if (req.method == "POST" && req.path == "/api/app/minimize_to_tray") {
        if (gGui) {
            gGui->RequestHideToTray();
        }
        SendJson(sock, {{"ok", gGui != nullptr}});
    } else {
        const std::string nf = "Not Found";
        SendHttpResponse(sock, 404, "Not Found", "text/plain", nf.data(), nf.size());
    }

    closesocket(sock);
}

} // namespace

int main(int argc, char** argv) {
    int httpPort = 18088;
    std::string cliVtsHost;
    int cliVtsPort = 0;
    int browserFlag = 0; // 0 = follow saved config, 1 = force open, -1 = force no-browser
    bool noGui = false;
    bool classicGui = false;
    bool allowDevTools = false;
    bool startMinimized = false;
    std::string initialModelPath;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--port" && i + 1 < argc) httpPort = std::atoi(argv[++i]);
        else if (arg == "--vts-host" && i + 1 < argc) cliVtsHost = argv[++i];
        else if (arg == "--vts-port" && i + 1 < argc) cliVtsPort = std::atoi(argv[++i]);
        else if (arg == "--open-browser") browserFlag = 1;
        else if (arg == "--no-browser") browserFlag = -1;
        else if (arg == "--no-gui") noGui = true;
        else if (arg == "--classic-gui") classicGui = true;
        else if (arg == "--devtools") allowDevTools = true;
        else if (arg == "--minimized") startMinimized = true;
        else if (arg == "--model" && i + 1 < argc) initialModelPath = argv[++i];
    }

    if (noGui) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            std::freopen("CONOUT$", "w", stdout);
            std::freopen("CONOUT$", "w", stderr);
        }
        SetConsoleOutputCP(CP_UTF8);
        SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);
    }

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        if (!noGui) MessageBoxW(nullptr, L"WSAStartup 初始化网络失败。", L"VTS Texture Gradient Studio", MB_OK | MB_ICONERROR);
        return 1;
    }

    const fs::path exeDir = GetExecutableDir();
    fs::path webDir = exeDir / "web";
    if (!fs::is_directory(webDir)) {
        webDir = fs::current_path() / "web";
    }
    const std::string uiUrl = "http://127.0.0.1:" + std::to_string(httpPort);

    AppController app;
    app.Init(Utf8FromPath(exeDir), Utf8FromPath(webDir), uiUrl);

    std::string vtsHost = app.presets.GetAppConfig().vtsHost;
    int vtsPort = app.presets.GetAppConfig().vtsPort;
    if (!cliVtsHost.empty()) vtsHost = cliVtsHost;
    if (cliVtsPort > 0 && cliVtsPort <= 65535) vtsPort = cliVtsPort;
    const bool openBrowserOnStart = (browserFlag == 1) ||
        (browserFlag == 0 && (noGui || app.presets.GetAppConfig().autoOpenBrowser));

    if (!initialModelPath.empty()) {
        std::string err;
        if (!app.LoadModelFile(initialModelPath, err)) {
            app.AddLog("预加载模型失败: " + err);
        }
    }

    SOCKET srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (srv == INVALID_SOCKET) {
        if (!noGui) MessageBoxW(nullptr, L"无法创建本地监听 Socket。", L"VTS Texture Gradient Studio", MB_OK | MB_ICONERROR);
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
        const std::string msg = "本地端口 127.0.0.1:" + std::to_string(httpPort) + " 已被占用（可能已在后台运行，请检查系统托盘）。";
        if (noGui) std::fprintf(stderr, "[VtsTextureGradientStudio] %s\n", msg.c_str());
        else MessageBoxW(nullptr, Utf8ToWide(msg).c_str(), L"VTS Texture Gradient Studio", MB_OK | MB_ICONWARNING);
        closesocket(srv);
        WSACleanup();
        return 1;
    }
    gListenSock = srv;

    // HTTP Server accept thread
    std::thread serverThread([&app, srv]() {
        while (gRunning.load()) {
            SOCKET client = accept(srv, nullptr, nullptr);
            if (client == INVALID_SOCKET) {
                if (!gRunning.load()) break;
                continue;
            }
            std::thread(HandleClient, client, &app).detach();
        }
    });

    // Silent background VTS auto-connect
    std::thread([&app, vtsHost, vtsPort]() {
        std::string err, warn;
        app.ConnectVts(vtsHost, vtsPort, err, warn);
    }).detach();

    if (noGui) {
        if (openBrowserOnStart) {
            const std::wstring wUrl = Utf8ToWide(uiUrl);
            ShellExecuteW(nullptr, L"open", wUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        }
        std::printf("==============================================================\n");
        std::printf("  VTS Texture Gradient Studio (Headless Mode)\n");
        std::printf("  UI URL   : %s\n", uiUrl.c_str());
        std::printf("  VTS API  : ws://%s:%d\n", vtsHost.c_str(), vtsPort);
        std::printf("  Press Ctrl+C to stop.\n");
        std::printf("==============================================================\n");
        std::fflush(stdout);
        while (gRunning.load()) {
            Sleep(150);
        }
    } else {
        DesktopGui gui(app, gRunning);
        gGui = &gui;
        app.SetCallbacks(
            [&gui]() { gui.RequestRefreshUi(); },
            [&gui]() { gui.RequestSyncHotkeys(); }
        );
        if (gui.Create(startMinimized, classicGui, allowDevTools)) {
            // In unified WebView2 desktop mode, only open external browser when explicitly requested.
            const bool shouldOpenExternal = (browserFlag == 1) ||
                (!gui.IsWebViewMode() && openBrowserOnStart);
            if (shouldOpenExternal) {
                gui.OpenWebEditorInBrowser();
            }
            gui.RunMessageLoop();
        }
        app.SetCallbacks(nullptr, nullptr);
        gGui = nullptr;
    }

    gRunning.store(false);
    if (gListenSock != INVALID_SOCKET) {
        closesocket(gListenSock);
        gListenSock = INVALID_SOCKET;
    }
    if (serverThread.joinable()) {
        serverThread.join();
    }
    app.vts.Disconnect();
    WSACleanup();
    return 0;
}
