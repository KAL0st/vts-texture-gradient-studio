#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace vts_grad {

struct VtsCurrentModelInfo {
    bool modelLoaded = false;
    std::string modelName;
    std::string modelID;
    std::string vtsModelName;
    std::string live2DModelName;
    std::string vtsModelsFolder;     // from VTSFolderInfoRequest (usually "Live2DModels")
    std::string reloadTexturesHotkeyId;
    std::string reloadTexturesHotkeyName;
    bool hasReloadTexturesHotkey = false;
};

class VtsWsClient {
public:
    VtsWsClient() = default;
    ~VtsWsClient();

    bool ConnectAndAuthenticate(const std::string& host, int port,
                                const std::string& tokenFilePath,
                                std::string& outError);
    void Disconnect();

    bool IsConnected() const { return connected_.load(); }
    bool IsAuthenticated() const { return authenticated_.load(); }
    std::string GetHost() const;
    int GetPort() const;
    std::string GetStatusText() const;

    bool SendRequest(const std::string& messageType,
                     const nlohmann::json& data,
                     nlohmann::json& outResponse,
                     std::string& outError,
                     int timeoutMs = 15000);

    bool QueryCurrentModel(VtsCurrentModelInfo& outInfo, std::string& outError);

    bool PickArtMeshesInVts(const std::vector<std::string>& preselected,
                            std::vector<std::string>& outSelected,
                            std::string& outError);

    bool HighlightArtMeshInVts(const std::string& meshId, bool clearOnly, std::string& outError);

    bool HotReloadTexturesInVts(const std::string& currentModelId,
                                bool allowModelReloadFallback,
                                std::string& outMethodUsed,
                                std::string& outError);

    // Discovers VTube Studio's Live2DModels directory via running VTube Studio.exe process or Steam paths
    static std::vector<std::string> DiscoverVtsModelsDirectories(const std::string& vtsModelsFolderHint,
                                                                 const std::string& customRoot);
    static bool ResolveModel3PathOnDisk(const VtsCurrentModelInfo& info,
                                        const std::string& customRoot,
                                        std::string& outModel3Path,
                                        std::string& outDiagnostic);

private:
    struct PendingCall {
        bool done = false;
        bool failed = false;
        std::string error;
        nlohmann::json response;
    };

    void ReaderLoop();
    void FailAllPending(const std::string& reason);
    std::string LoadSavedToken(const std::string& tokenFilePath) const;
    void SaveToken(const std::string& tokenFilePath, const std::string& token) const;

    mutable std::mutex stateMu_;
    std::string host_ = "127.0.0.1";
    int port_ = 8001;
    std::string statusText_ = "未连接 VTube Studio";

    void* hSession_ = nullptr;
    void* hConnect_ = nullptr;
    void* hWebSocket_ = nullptr;
    std::atomic<bool> connected_{false};
    std::atomic<bool> authenticated_{false};
    std::atomic<bool> stopReader_{false};
    std::atomic<uint64_t> reqSeq_{1};
    std::thread readerThread_;

    std::mutex sendMu_;
    std::mutex pendingMu_;
    std::condition_variable pendingCv_;
    std::unordered_map<std::string, std::shared_ptr<PendingCall>> pending_;
};

} // namespace vts_grad
