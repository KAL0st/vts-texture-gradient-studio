#include "AtlasEngine.hpp"

#include <Live2DCubismCore.h>
#include <nlohmann/json.hpp>

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <malloc.h>
#include <memory>
#include <unordered_set>

#ifdef _WIN32
#include <windows.h>
#endif

namespace vts_grad {
namespace {

namespace fs = std::filesystem;
using Json = nlohmann::json;

fs::path PathFromUtf8(const std::string& utf8) {
    if (utf8.empty()) return {};
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

std::string Utf8FromPath(const fs::path& p) {
    const auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

bool ReadFileBytes(const fs::path& path, std::vector<uint8_t>& out, std::string& outError) {
    out.clear();
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        outError = "Cannot open file: " + Utf8FromPath(path);
        return false;
    }
    const auto sz = ifs.tellg();
    if (sz <= 0) {
        outError = "File is empty: " + Utf8FromPath(path);
        return false;
    }
    out.resize(static_cast<std::size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    if (!ifs.read(reinterpret_cast<char*>(out.data()), sz)) {
        out.clear();
        outError = "Failed reading file: " + Utf8FromPath(path);
        return false;
    }
    return true;
}

bool EncodeRgbaToPng(int width, int height, const uint8_t* rgba, int compressionLevel,
                     std::vector<uint8_t>& outPng) {
    outPng.clear();
    if (!rgba || width <= 0 || height <= 0) return false;
    stbi_write_png_compression_level = compressionLevel;
    outPng.reserve(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    auto cb = [](void* ctx, void* data, int size) {
        if (!ctx || !data || size <= 0) return;
        auto* vec = static_cast<std::vector<uint8_t>*>(ctx);
        const auto* bytes = static_cast<const uint8_t*>(data);
        vec->insert(vec->end(), bytes, bytes + size);
    };
    return stbi_write_png_to_func(cb, &outPng, width, height, 4, rgba, width * 4) != 0 && !outPng.empty();
}

bool WritePngAtomic(const fs::path& targetPath, int width, int height, const uint8_t* straightRgba,
                    std::string& outError) {
    std::vector<uint8_t> encoded;
    if (!EncodeRgbaToPng(width, height, straightRgba, 6, encoded)) {
        outError = "PNG encoding failed for " + Utf8FromPath(targetPath);
        return false;
    }
    fs::path tmpPath = targetPath;
    tmpPath += ".vtsgrad_tmp";
    {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            outError = "Cannot create temp file: " + Utf8FromPath(tmpPath);
            return false;
        }
        ofs.write(reinterpret_cast<const char*>(encoded.data()), static_cast<std::streamsize>(encoded.size()));
        ofs.flush();
        if (!ofs.good()) {
            std::error_code ec;
            fs::remove(tmpPath, ec);
            outError = "Failed writing PNG data to " + Utf8FromPath(tmpPath);
            return false;
        }
    }
#ifdef _WIN32
    if (!MoveFileExW(tmpPath.c_str(), targetPath.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD code = GetLastError();
        std::error_code ec;
        fs::remove(tmpPath, ec);
        outError = "Cannot replace file (Win32 error " + std::to_string(code) + "): " + Utf8FromPath(targetPath);
        return false;
    }
#else
    std::error_code ec;
    fs::rename(tmpPath, targetPath, ec);
    if (ec) {
        std::error_code rmEc;
        fs::remove(tmpPath, rmEc);
        outError = "Cannot replace file: " + ec.message();
        return false;
    }
#endif
    return true;
}

bool CopyFileAtomic(const fs::path& srcPath, const fs::path& dstPath, std::string& outError) {
    std::error_code ec;
    if (!fs::is_regular_file(srcPath, ec)) {
        outError = "Source texture file not found: " + Utf8FromPath(srcPath);
        return false;
    }
    if (dstPath.has_parent_path()) {
        fs::create_directories(dstPath.parent_path(), ec);
    }
    fs::path tmpPath = dstPath;
    tmpPath += ".vtsgrad_tmp";
    fs::copy_file(srcPath, tmpPath, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        outError = "Failed copying temp texture (" + Utf8FromPath(srcPath) + "): " + ec.message();
        return false;
    }
#ifdef _WIN32
    if (!MoveFileExW(tmpPath.c_str(), dstPath.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD code = GetLastError();
        fs::remove(tmpPath, ec);
        outError = "Cannot replace texture file (Win32 error " + std::to_string(code) + "): " + Utf8FromPath(dstPath);
        return false;
    }
#else
    fs::rename(tmpPath, dstPath, ec);
    if (ec) {
        std::error_code rmEc;
        fs::remove(tmpPath, rmEc);
        outError = "Cannot replace texture file: " + ec.message();
        return false;
    }
#endif
    return true;
}

struct AlignedFreeDeleter {
    void operator()(void* p) const {
#ifdef _WIN32
        _aligned_free(p);
#else
        std::free(p);
#endif
    }
};

inline float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }

inline float EdgeFunction(float ax, float ay, float bx, float by, float px, float py) {
    return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

void RasterizeMeshIntoBboxMask(const MeshUvGeometry& geom,
                               int atlasW, int atlasH,
                               int bx0, int by0, int bx1, int by1,
                               std::vector<uint8_t>& outMask,
                               uint8_t fillValue) {
    const int bw = bx1 - bx0;
    const int bh = by1 - by0;
    if (bw <= 0 || bh <= 0 || geom.uvs.empty() || geom.indices.size() < 3) return;
    const float fw = static_cast<float>(atlasW);
    const float fh = static_cast<float>(atlasH);
    const std::size_t triCount = geom.indices.size() / 3;
    const std::size_t vCount = geom.uvs.size();

    for (std::size_t t = 0; t < triCount; ++t) {
        const uint16_t i0 = geom.indices[t * 3 + 0];
        const uint16_t i1 = geom.indices[t * 3 + 1];
        const uint16_t i2 = geom.indices[t * 3 + 2];
        if (i0 >= vCount || i1 >= vCount || i2 >= vCount) continue;

        float x0 = geom.uvs[i0][0] * fw;
        float y0 = (1.0f - geom.uvs[i0][1]) * fh;
        float x1 = geom.uvs[i1][0] * fw;
        float y1 = (1.0f - geom.uvs[i1][1]) * fh;
        float x2 = geom.uvs[i2][0] * fw;
        float y2 = (1.0f - geom.uvs[i2][1]) * fh;

        float area = EdgeFunction(x0, y0, x1, y1, x2, y2);
        if (std::fabs(area) < 1e-7f) continue;
        if (area < 0.0f) {
            std::swap(x1, x2);
            std::swap(y1, y2);
            area = -area;
        }

        const int minX = std::max(bx0, static_cast<int>(std::floor(std::min({x0, x1, x2}))));
        const int maxX = std::min(bx1 - 1, static_cast<int>(std::ceil(std::max({x0, x1, x2}))));
        const int minY = std::max(by0, static_cast<int>(std::floor(std::min({y0, y1, y2}))));
        const int maxY = std::min(by1 - 1, static_cast<int>(std::ceil(std::max({y0, y1, y2}))));
        if (minX > maxX || minY > maxY) continue;

        const float eps = -1e-4f * area;
        for (int py = minY; py <= maxY; ++py) {
            const float cy = static_cast<float>(py) + 0.5f;
            uint8_t* row = outMask.data() + static_cast<std::size_t>(py - by0) * bw;
            for (int px = minX; px <= maxX; ++px) {
                const float cx = static_cast<float>(px) + 0.5f;
                if (EdgeFunction(x1, y1, x2, y2, cx, cy) < eps) continue;
                if (EdgeFunction(x2, y2, x0, y0, cx, cy) < eps) continue;
                if (EdgeFunction(x0, y0, x1, y1, cx, cy) < eps) continue;
                row[px - bx0] = fillValue;
            }
        }
    }
}

void DilateMaskProtected(std::vector<uint8_t>& mask,
                         const std::vector<uint8_t>& otherMask,
                         int bw, int bh, int dilatePx) {
    if (dilatePx <= 0 || bw <= 0 || bh <= 0) return;
    std::vector<uint8_t> scratch(mask.size(), 0);
    for (int step = 0; step < dilatePx; ++step) {
        const bool diag = (step % 2 == 0);
        scratch = mask;
        for (int y = 0; y < bh; ++y) {
            const int y0 = std::max(0, y - 1);
            const int y1 = std::min(bh - 1, y + 1);
            for (int x = 0; x < bw; ++x) {
                const std::size_t idx = static_cast<std::size_t>(y) * bw + x;
                if (mask[idx] != 0 || otherMask[idx] != 0) continue;
                bool hit = false;
                if (x > 0 && mask[idx - 1] != 0) hit = true;
                else if (x + 1 < bw && mask[idx + 1] != 0) hit = true;
                else if (y > 0 && mask[idx - bw] != 0) hit = true;
                else if (y + 1 < bh && mask[idx + bw] != 0) hit = true;
                else if (diag) {
                    for (int ny = y0; ny <= y1 && !hit; ++ny) {
                        for (int nx = std::max(0, x - 1); nx <= std::min(bw - 1, x + 1); ++nx) {
                            if (mask[static_cast<std::size_t>(ny) * bw + nx] != 0) {
                                hit = true;
                                break;
                            }
                        }
                    }
                }
                if (hit) scratch[idx] = 255;
            }
        }
        mask.swap(scratch);
    }
}

void FeatherMaskProtected(std::vector<uint8_t>& mask,
                          const std::vector<uint8_t>& otherMask,
                          int bw, int bh, int radius) {
    if (radius <= 0 || bw <= 0 || bh <= 0) return;
    std::vector<uint8_t> tmp(mask.size(), 0);
    const int kSpan = radius * 2 + 1;
    for (int pass = 0; pass < 2; ++pass) {
        for (int y = 0; y < bh; ++y) {
            const std::size_t rowOff = static_cast<std::size_t>(y) * bw;
            int sum = 0;
            for (int dx = -radius; dx <= radius; ++dx) sum += mask[rowOff + std::clamp(dx, 0, bw - 1)];
            for (int x = 0; x < bw; ++x) {
                tmp[rowOff + x] = static_cast<uint8_t>(std::clamp(sum / kSpan, 0, 255));
                sum += static_cast<int>(mask[rowOff + std::clamp(x + radius + 1, 0, bw - 1)]) -
                       static_cast<int>(mask[rowOff + std::clamp(x - radius, 0, bw - 1)]);
            }
        }
        for (int x = 0; x < bw; ++x) {
            int sum = 0;
            for (int dy = -radius; dy <= radius; ++dy) sum += tmp[static_cast<std::size_t>(std::clamp(dy, 0, bh - 1)) * bw + x];
            for (int y = 0; y < bh; ++y) {
                const std::size_t idx = static_cast<std::size_t>(y) * bw + x;
                mask[idx] = otherMask[idx] ? 0 : static_cast<uint8_t>(std::clamp(sum / kSpan, 0, 255));
                sum += static_cast<int>(tmp[static_cast<std::size_t>(std::clamp(y + radius + 1, 0, bh - 1)) * bw + x]) -
                       static_cast<int>(tmp[static_cast<std::size_t>(std::clamp(y - radius, 0, bh - 1)) * bw + x]);
            }
        }
    }
}

inline float PdfLum(float r, float g, float b) { return 0.30f * r + 0.59f * g + 0.11f * b; }

inline void PdfClipColor(float& r, float& g, float& b) {
    const float l = PdfLum(r, g, b);
    const float n = std::min({r, g, b});
    const float x = std::max({r, g, b});
    if (n < 0.0f && (l - n) > 1e-6f) {
        const float k = l / (l - n);
        r = l + (r - l) * k; g = l + (g - l) * k; b = l + (b - l) * k;
    }
    if (x > 1.0f && (x - l) > 1e-6f) {
        const float k = (1.0f - l) / (x - l);
        r = l + (r - l) * k; g = l + (g - l) * k; b = l + (b - l) * k;
    }
}

inline void PdfSetLum(float& r, float& g, float& b, float targetLum) {
    const float d = targetLum - PdfLum(r, g, b);
    r += d; g += d; b += d;
    PdfClipColor(r, g, b);
}

inline float OverlayChan(float b, float s) {
    return (b < 0.5f) ? (2.0f * b * s) : (1.0f - 2.0f * (1.0f - b) * (1.0f - s));
}

inline float SoftLightChan(float b, float s) {
    if (s <= 0.5f) return b - (1.0f - 2.0f * s) * b * (1.0f - b);
    const float d = (b <= 0.25f) ? (((16.0f * b - 12.0f) * b + 4.0f) * b) : std::sqrt(std::max(0.0f, b));
    return b + (2.0f * s - 1.0f) * (d - b);
}

inline void BlendRgb(GradientBlendMode mode,
                     float br, float bg, float bb,
                     float sr, float sg, float sb,
                     float& outR, float& outG, float& outB) {
    switch (mode) {
    case GradientBlendMode::Normal: outR = sr; outG = sg; outB = sb; return;
    case GradientBlendMode::Color: outR = sr; outG = sg; outB = sb; PdfSetLum(outR, outG, outB, PdfLum(br, bg, bb)); return;
    case GradientBlendMode::Overlay: outR = OverlayChan(br, sr); outG = OverlayChan(bg, sg); outB = OverlayChan(bb, sb); return;
    case GradientBlendMode::SoftLight: outR = SoftLightChan(br, sr); outG = SoftLightChan(bg, sg); outB = SoftLightChan(bb, sb); return;
    case GradientBlendMode::Multiply: outR = br * sr; outG = bg * sg; outB = bb * sb; return;
    case GradientBlendMode::Screen: outR = 1.0f - (1.0f - br) * (1.0f - sr); outG = 1.0f - (1.0f - bg) * (1.0f - sg); outB = 1.0f - (1.0f - bb) * (1.0f - sb); return;
    case GradientBlendMode::HardLight: outR = OverlayChan(sr, br); outG = OverlayChan(sg, bg); outB = OverlayChan(sb, bb); return;
    }
    outR = sr; outG = sg; outB = sb;
}

uint64_t FnvMix(uint64_t h, uint64_t v) { h ^= v; return h * 1099511628211ull; }
uint64_t FnvStr(uint64_t h, const std::string& s) {
    for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
    return FnvMix(h, 0xffull);
}

void DownscaleStraightRgba(const uint8_t* src, int sw, int sh, int dw, int dh, std::vector<uint8_t>& out) {
    out.resize(static_cast<std::size_t>(dw) * dh * 4u);
    const float sxScale = static_cast<float>(sw) / static_cast<float>(dw);
    const float syScale = static_cast<float>(sh) / static_cast<float>(dh);
    for (int y = 0; y < dh; ++y) {
        const int sy0 = std::clamp(static_cast<int>(y * syScale), 0, sh - 1);
        const int sy1 = std::clamp(static_cast<int>((y + 1) * syScale), sy0 + 1, sh);
        for (int x = 0; x < dw; ++x) {
            const int sx0 = std::clamp(static_cast<int>(x * sxScale), 0, sw - 1);
            const int sx1 = std::clamp(static_cast<int>((x + 1) * sxScale), sx0 + 1, sw);
            uint32_t sumR = 0, sumG = 0, sumB = 0, sumA = 0, weightRgb = 0, count = 0;
            for (int sy = sy0; sy < sy1; ++sy) {
                const uint8_t* row = src + (static_cast<std::size_t>(sy) * sw + sx0) * 4u;
                for (int sx = sx0; sx < sx1; ++sx, row += 4) {
                    const uint32_t a = row[3];
                    sumR += row[0] * a;
                    sumG += row[1] * a;
                    sumB += row[2] * a;
                    sumA += a;
                    weightRgb += a;
                    ++count;
                }
            }
            uint8_t* dst = out.data() + (static_cast<std::size_t>(y) * dw + x) * 4u;
            if (weightRgb > 0) {
                dst[0] = static_cast<uint8_t>(sumR / weightRgb);
                dst[1] = static_cast<uint8_t>(sumG / weightRgb);
                dst[2] = static_cast<uint8_t>(sumB / weightRgb);
                dst[3] = static_cast<uint8_t>(sumA / std::max(1u, count));
            } else {
                dst[0] = dst[1] = dst[2] = dst[3] = 0;
            }
        }
    }
}

} // namespace

void AtlasEngine::Unload() {
    model3Path_.clear();
    modelDir_.clear();
    modelName_.clear();
    consentAccepted_ = false;
    usingBackupAsBase_ = false;
    compositionDirty_ = true;
    atlases_.clear();
    atlasPixels_.clear();
    meshes_.clear();
    meshById_.clear();
    partGroups_.clear();
    layers_.clear();
    maskCache_.clear();
    ++revision_;
}

bool AtlasEngine::LoadModelFromModel3Json(const std::string& model3JsonPath, std::string& outError) {
    outError.clear();
    std::error_code ec;
    const fs::path absPath = fs::absolute(PathFromUtf8(model3JsonPath), ec).lexically_normal();
    if (ec || !fs::is_regular_file(absPath, ec)) {
        outError = "Model file not found: " + model3JsonPath;
        return false;
    }

    const std::string normPath = Utf8FromPath(absPath);
    const bool sameModel = (normPath == model3Path_);

    std::vector<uint8_t> model3Bytes;
    if (!ReadFileBytes(absPath, model3Bytes, outError)) return false;

    Json j;
    try {
        j = Json::parse(model3Bytes.begin(), model3Bytes.end());
    } catch (const std::exception& e) {
        outError = std::string("Invalid .model3.json: ") + e.what();
        return false;
    }
    if (!j.contains("FileReferences") || !j["FileReferences"].is_object()) {
        outError = "Missing FileReferences in .model3.json";
        return false;
    }
    const auto& refs = j["FileReferences"];
    const std::string mocRel = refs.value("Moc", "");
    if (mocRel.empty()) {
        outError = "Missing FileReferences.Moc in .model3.json";
        return false;
    }
    const fs::path modelDir = absPath.parent_path();
    const fs::path mocPath = (modelDir / PathFromUtf8(mocRel)).lexically_normal();

    std::vector<uint8_t> mocRaw;
    if (!ReadFileBytes(mocPath, mocRaw, outError)) return false;

    std::unique_ptr<void, AlignedFreeDeleter> mocMem(
#ifdef _WIN32
        _aligned_malloc(mocRaw.size(), csmAlignofMoc)
#else
        std::aligned_alloc(csmAlignofMoc, ((mocRaw.size() + csmAlignofMoc - 1) / csmAlignofMoc) * csmAlignofMoc)
#endif
    );
    if (!mocMem) {
        outError = "Out of memory allocating aligned moc3 buffer";
        return false;
    }
    std::memcpy(mocMem.get(), mocRaw.data(), mocRaw.size());
    if (!csmHasMocConsistency(mocMem.get(), static_cast<unsigned int>(mocRaw.size()))) {
        outError = "Invalid or corrupted .moc3 file: " + Utf8FromPath(mocPath);
        return false;
    }
    csmMoc* moc = csmReviveMocInPlace(mocMem.get(), static_cast<unsigned int>(mocRaw.size()));
    if (!moc) {
        outError = "Failed to revive Cubism moc3: " + Utf8FromPath(mocPath);
        return false;
    }
    const unsigned int modelSize = csmGetSizeofModel(moc);
    if (modelSize == 0) {
        outError = "Cubism model size is zero";
        return false;
    }
    std::unique_ptr<void, AlignedFreeDeleter> modelMem(
#ifdef _WIN32
        _aligned_malloc(modelSize, csmAlignofModel)
#else
        std::aligned_alloc(csmAlignofModel, ((modelSize + csmAlignofModel - 1) / csmAlignofModel) * csmAlignofModel)
#endif
    );
    if (!modelMem) {
        outError = "Out of memory allocating Cubism model buffer";
        return false;
    }
    csmModel* model = csmInitializeModelInPlace(moc, modelMem.get(), modelSize);
    if (!model) {
        outError = "Failed to initialize Cubism model";
        return false;
    }

    // Optional .cdi3.json Part display names
    std::unordered_map<std::string, std::string> partDisplayNames;
    std::string stemName = Utf8FromPath(absPath.stem());
    if (stemName.ends_with(".model3")) stemName.resize(stemName.size() - 7);
    const std::string cdiRel = refs.value("DisplayInfo", "");
    const fs::path cdiPath = cdiRel.empty()
        ? (modelDir / PathFromUtf8(stemName + ".cdi3.json"))
        : (modelDir / PathFromUtf8(cdiRel));
    if (fs::is_regular_file(cdiPath, ec)) {
        std::vector<uint8_t> cdiBytes;
        std::string ignoredErr;
        if (ReadFileBytes(cdiPath, cdiBytes, ignoredErr)) {
            try {
                const Json cdi = Json::parse(cdiBytes.begin(), cdiBytes.end());
                if (cdi.contains("Parts") && cdi["Parts"].is_array()) {
                    for (const auto& p : cdi["Parts"]) {
                        if (!p.is_object()) continue;
                        const std::string id = p.value("Id", "");
                        const std::string nm = p.value("Name", "");
                        if (!id.empty() && !nm.empty()) partDisplayNames[id] = nm;
                    }
                }
            } catch (...) {}
        }
    }

    // Parse textures list
    std::vector<AtlasInfo> nextAtlases;
    std::vector<AtlasPixels> nextPixels;
    if (!refs.contains("Textures") || !refs["Textures"].is_array() || refs["Textures"].empty()) {
        outError = "No FileReferences.Textures entries found in .model3.json";
        return false;
    }

    // Prefer original backup as non-destructive editing base if a complete backup already exists.
    const fs::path backupRoot = modelDir / "piylive_texture_backup";
    bool allBackupsPresent = fs::is_directory(backupRoot, ec);
    if (allBackupsPresent) {
        for (const auto& tItem : refs["Textures"]) {
            if (!tItem.is_string()) continue;
            const std::string rel = tItem.get<std::string>();
            const fs::path bPath = (backupRoot / PathFromUtf8(rel)).lexically_normal();
            if (!fs::is_regular_file(bPath, ec)) {
                allBackupsPresent = false;
                break;
            }
        }
    }

    int texIdx = 0;
    for (const auto& tItem : refs["Textures"]) {
        if (!tItem.is_string()) continue;
        const std::string rel = tItem.get<std::string>();
        const fs::path fullTexPath = (modelDir / PathFromUtf8(rel)).lexically_normal();
        const fs::path loadPath = allBackupsPresent
            ? (backupRoot / PathFromUtf8(rel)).lexically_normal()
            : fullTexPath;
        std::vector<uint8_t> imgBytes;
        if (!ReadFileBytes(loadPath, imgBytes, outError)) return false;
        int w = 0, h = 0, ch = 0;
        std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> decoded(
            stbi_load_from_memory(imgBytes.data(), static_cast<int>(imgBytes.size()), &w, &h, &ch, STBI_rgb_alpha),
            &stbi_image_free);
        if (!decoded || w <= 0 || h <= 0) {
            outError = "Failed to decode texture PNG: " + Utf8FromPath(loadPath);
            return false;
        }
        AtlasInfo info;
        info.index = texIdx++;
        info.filePath = Utf8FromPath(fullTexPath);
        info.relativePath = rel;
        info.width = w;
        info.height = h;
        nextAtlases.push_back(std::move(info));

        AtlasPixels pix;
        pix.width = w;
        pix.height = h;
        const std::size_t byteCount = static_cast<std::size_t>(w) * h * 4u;
        pix.originalRgba.assign(decoded.get(), decoded.get() + byteCount);
        pix.workingRgba = pix.originalRgba;
        nextPixels.push_back(std::move(pix));
    }

    // Extract ArtMesh UV geometry from Cubism Core
    const int partCount = csmGetPartCount(model);
    const char** partIds = csmGetPartIds(model);
    const int dCount = csmGetDrawableCount(model);
    const char** dIds = csmGetDrawableIds(model);
    const int* dTexIndices = csmGetDrawableTextureIndices(model);
    const int* dVCounts = csmGetDrawableVertexCounts(model);
    const csmVector2** dUvs = csmGetDrawableVertexUvs(model);
    const int* dICounts = csmGetDrawableIndexCounts(model);
    const unsigned short** dIndices = csmGetDrawableIndices(model);
    const int* dParentParts = csmGetDrawableParentPartIndices(model);

    std::vector<MeshUvGeometry> nextMeshes;
    std::unordered_map<std::string, std::size_t> nextMeshById;
    nextMeshes.reserve(static_cast<std::size_t>(std::max(0, dCount)));

    for (int d = 0; d < dCount; ++d) {
        if (!dIds || !dIds[d] || !dIds[d][0]) continue;
        MeshUvGeometry g;
        g.artMeshId = dIds[d];
        g.drawableIndex = d;
        g.textureIndex = dTexIndices ? dTexIndices[d] : 0;
        if (dParentParts && partIds) {
            const int pIdx = dParentParts[d];
            if (pIdx >= 0 && pIdx < partCount && partIds[pIdx]) {
                g.partId = partIds[pIdx];
                const auto it = partDisplayNames.find(g.partId);
                g.partName = (it != partDisplayNames.end()) ? it->second : g.partId;
            }
        }
        const int vCount = dVCounts ? dVCounts[d] : 0;
        const csmVector2* uvs = (dUvs && vCount > 0) ? dUvs[d] : nullptr;
        if (uvs && vCount > 0) {
            g.uvs.resize(static_cast<std::size_t>(vCount));
            for (int v = 0; v < vCount; ++v) {
                g.uvs[static_cast<std::size_t>(v)] = {uvs[v].X, uvs[v].Y};
                if (v == 0) {
                    g.uvMinU = g.uvMaxU = uvs[v].X;
                    g.uvMinV = g.uvMaxV = uvs[v].Y;
                } else {
                    g.uvMinU = std::min(g.uvMinU, uvs[v].X);
                    g.uvMaxU = std::max(g.uvMaxU, uvs[v].X);
                    g.uvMinV = std::min(g.uvMinV, uvs[v].Y);
                    g.uvMaxV = std::max(g.uvMaxV, uvs[v].Y);
                }
            }
        }
        const int iCount = dICounts ? dICounts[d] : 0;
        const unsigned short* idxs = (dIndices && iCount > 0) ? dIndices[d] : nullptr;
        if (idxs && iCount > 0) {
            g.indices.assign(idxs, idxs + iCount);
        }
        nextMeshById[g.artMeshId] = nextMeshes.size();
        nextMeshes.push_back(std::move(g));
    }

    // Build Part groups
    std::vector<PartGroup> nextParts;
    std::unordered_map<std::string, std::size_t> partIndexMap;
    for (const auto& g : nextMeshes) {
        const std::string key = g.partId.empty() ? "__root__" : g.partId;
        auto it = partIndexMap.find(key);
        if (it == partIndexMap.end()) {
            PartGroup pg;
            pg.partId = g.partId;
            pg.partName = g.partName.empty() ? (g.partId.empty() ? "Default" : g.partId) : g.partName;
            partIndexMap[key] = nextParts.size();
            nextParts.push_back(std::move(pg));
            it = partIndexMap.find(key);
        }
        nextParts[it->second].meshIds.push_back(g.artMeshId);
    }

    // Commit loaded state
    if (!sameModel) {
        consentAccepted_ = false;
        layers_.clear();
        // Pre-populate 1 clean default layer
        GradientMapLayer def;
        def.id = "gml_1";
        def.name = "渐变映射图层 1";
        def.enabled = true;
        def.stops = GetBuiltInPresets().front().stops;
        def.blendMode = GradientBlendMode::Normal;
        def.opacity = 1.0f;
        def.edgeDilatePx = 2;
        def.edgeFeatherPx = 0;
        layers_.push_back(std::move(def));
    }
    model3Path_ = normPath;
    modelDir_ = Utf8FromPath(modelDir);
    modelName_ = stemName;
    usingBackupAsBase_ = allBackupsPresent;
    atlases_ = std::move(nextAtlases);
    atlasPixels_ = std::move(nextPixels);
    meshes_ = std::move(nextMeshes);
    meshById_ = std::move(nextMeshById);
    partGroups_ = std::move(nextParts);
    maskCache_.clear();
    compositionDirty_ = true;
    ++revision_;
    return true;
}

std::string AtlasEngine::GetBackupDirectory() const {
    if (modelDir_.empty()) return {};
    return Utf8FromPath(PathFromUtf8(modelDir_) / "piylive_texture_backup");
}

bool AtlasEngine::HasOriginalBackup() const {
    if (modelDir_.empty() || atlases_.empty()) return false;
    const fs::path root = PathFromUtf8(GetBackupDirectory());
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return false;
    for (const auto& a : atlases_) {
        const fs::path rel = a.relativePath.empty() ? PathFromUtf8(a.filePath).filename() : PathFromUtf8(a.relativePath);
        if (!fs::is_regular_file(root / rel, ec)) return false;
    }
    return true;
}

bool AtlasEngine::CreateOriginalBackup(bool overwriteExisting, std::string& outError) {
    outError.clear();
    if (!IsLoaded()) {
        outError = "当前未加载模型";
        return false;
    }
    const fs::path root = PathFromUtf8(GetBackupDirectory());
    std::error_code ec;
    fs::create_directories(root, ec);
    if (ec) {
        outError = "无法创建备份目录: " + ec.message();
        return false;
    }
    for (const auto& a : atlases_) {
        const fs::path src = PathFromUtf8(a.filePath);
        const fs::path rel = a.relativePath.empty() ? src.filename() : PathFromUtf8(a.relativePath);
        const fs::path dst = root / rel;
        fs::create_directories(dst.parent_path(), ec);
        if (!overwriteExisting && fs::is_regular_file(dst, ec)) continue;
        fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            outError = "备份失败 (" + a.relativePath + "): " + ec.message();
            return false;
        }
    }
    usingBackupAsBase_ = true;
    return true;
}

bool AtlasEngine::ReloadDiskAtlases(std::string& outError) {
    outError.clear();
    if (!IsLoaded()) {
        outError = "当前未加载模型";
        return false;
    }
    for (std::size_t i = 0; i < atlases_.size(); ++i) {
        std::vector<uint8_t> bytes;
        if (!ReadFileBytes(PathFromUtf8(atlases_[i].filePath), bytes, outError)) return false;
        int w = 0, h = 0, ch = 0;
        std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> px(
            stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &ch, STBI_rgb_alpha),
            &stbi_image_free);
        if (!px || w <= 0 || h <= 0) {
            outError = "无法解码贴图: " + atlases_[i].filePath;
            return false;
        }
        atlasPixels_[i].width = w;
        atlasPixels_[i].height = h;
        atlasPixels_[i].originalRgba.assign(px.get(), px.get() + static_cast<std::size_t>(w) * h * 4u);
        atlasPixels_[i].workingRgba = atlasPixels_[i].originalRgba;
        atlasPixels_[i].touched = false;
        atlases_[i].width = w;
        atlases_[i].height = h;
        atlases_[i].touchedByLayers = false;
    }
    maskCache_.clear();
    compositionDirty_ = true;
    ++revision_;
    return true;
}

bool AtlasEngine::RestoreOriginalBackup(std::string& outError) {
    outError.clear();
    if (!HasOriginalBackup()) {
        outError = "未找到原始纹理备份 (piylive_texture_backup)";
        return false;
    }
    const fs::path root = PathFromUtf8(GetBackupDirectory());
    for (const auto& a : atlases_) {
        const fs::path dst = PathFromUtf8(a.filePath);
        const fs::path rel = a.relativePath.empty() ? dst.filename() : PathFromUtf8(a.relativePath);
        if (!CopyFileAtomic(root / rel, dst, outError)) {
            outError = "还原失败 (" + a.relativePath + "): " + outError;
            return false;
        }
    }
    usingBackupAsBase_ = true;
    return ReloadDiskAtlases(outError);
}

void AtlasEngine::SetLayers(std::vector<GradientMapLayer> layers) {
    layers_ = std::move(layers);
    compositionDirty_ = true;
    ++revision_;
}

uint64_t AtlasEngine::ComputeMaskSignature(const GradientMapLayer& layer) const {
    uint64_t h = 14695981039346656037ull;
    h = FnvMix(h, static_cast<uint64_t>(std::clamp(layer.edgeDilatePx, 0, 8)));
    h = FnvMix(h, static_cast<uint64_t>(std::clamp(layer.edgeFeatherPx, 0, 8)));
    for (const auto& id : layer.meshIds) h = FnvStr(h, id);
    for (const auto& a : atlases_) {
        h = FnvMix(h, static_cast<uint64_t>(a.width));
        h = FnvMix(h, static_cast<uint64_t>(a.height));
    }
    return h;
}

const AtlasEngine::LayerMaskCache& AtlasEngine::GetOrBuildMask(const GradientMapLayer& layer) {
    const uint64_t sig = ComputeMaskSignature(layer);
    auto it = maskCache_.find(layer.id);
    if (it != maskCache_.end() && it->second.signature == sig) {
        return it->second;
    }
    LayerMaskCache entry;
    entry.signature = sig;

    const int dilatePx = std::clamp(layer.edgeDilatePx, 0, 8);
    const int featherPx = std::clamp(layer.edgeFeatherPx, 0, 8);
    const int padPx = dilatePx + featherPx + 2;

    std::unordered_set<std::string> selectedSet(layer.meshIds.begin(), layer.meshIds.end());
    std::unordered_map<int, std::vector<const MeshUvGeometry*>> perAtlasSelected;
    for (const auto& id : layer.meshIds) {
        if (const auto* g = FindMesh(id)) {
            if (g->textureIndex >= 0 && static_cast<std::size_t>(g->textureIndex) < atlases_.size()) {
                perAtlasSelected[g->textureIndex].push_back(g);
            }
        }
    }

    for (const auto& [atlasIdx, selectedMeshes] : perAtlasSelected) {
        const int atlasW = atlasPixels_[static_cast<std::size_t>(atlasIdx)].width;
        const int atlasH = atlasPixels_[static_cast<std::size_t>(atlasIdx)].height;
        if (atlasW <= 0 || atlasH <= 0) continue;

        int bx0 = atlasW, by0 = atlasH, bx1 = 0, by1 = 0;
        for (const auto* g : selectedMeshes) {
            bx0 = std::min(bx0, static_cast<int>(std::floor(g->uvMinU * atlasW)));
            bx1 = std::max(bx1, static_cast<int>(std::ceil(g->uvMaxU * atlasW)));
            by0 = std::min(by0, static_cast<int>(std::floor((1.0f - g->uvMaxV) * atlasH)));
            by1 = std::max(by1, static_cast<int>(std::ceil((1.0f - g->uvMinV) * atlasH)));
        }
        bx0 = std::clamp(bx0 - padPx, 0, atlasW);
        by0 = std::clamp(by0 - padPx, 0, atlasH);
        bx1 = std::clamp(bx1 + padPx, 0, atlasW);
        by1 = std::clamp(by1 + padPx, 0, atlasH);
        if (bx1 <= bx0 || by1 <= by0) continue;

        const int bw = bx1 - bx0;
        const int bh = by1 - by0;
        std::vector<uint8_t> selMask(static_cast<std::size_t>(bw) * bh, 0);
        for (const auto* g : selectedMeshes) {
            RasterizeMeshIntoBboxMask(*g, atlasW, atlasH, bx0, by0, bx1, by1, selMask, 255);
        }

        if (dilatePx > 0 || featherPx > 0) {
            std::vector<uint8_t> otherMask(static_cast<std::size_t>(bw) * bh, 0);
            for (const auto& other : meshes_) {
                if (other.textureIndex != atlasIdx || selectedSet.contains(other.artMeshId)) continue;
                const int ox0 = static_cast<int>(std::floor(other.uvMinU * atlasW));
                const int ox1 = static_cast<int>(std::ceil(other.uvMaxU * atlasW));
                const int oy0 = static_cast<int>(std::floor((1.0f - other.uvMaxV) * atlasH));
                const int oy1 = static_cast<int>(std::ceil((1.0f - other.uvMinV) * atlasH));
                if (ox1 < bx0 || ox0 >= bx1 || oy1 < by0 || oy0 >= by1) continue;
                RasterizeMeshIntoBboxMask(other, atlasW, atlasH, bx0, by0, bx1, by1, otherMask, 1);
            }
            if (dilatePx > 0) DilateMaskProtected(selMask, otherMask, bw, bh, dilatePx);
            if (featherPx > 0) FeatherMaskProtected(selMask, otherMask, bw, bh, featherPx);
        }

        CachedAtlasMask cam;
        cam.atlasIndex = atlasIdx;
        cam.bx0 = bx0; cam.by0 = by0; cam.bx1 = bx1; cam.by1 = by1;
        cam.weights = std::move(selMask);
        entry.masks.push_back(std::move(cam));
    }

    auto [inserted, _] = maskCache_.insert_or_assign(layer.id, std::move(entry));
    return inserted->second;
}

void AtlasEngine::SortStops(std::vector<GradientStop>& stops) {
    for (auto& s : stops) {
        s.position = Clamp01(s.position);
        for (float& c : s.color) c = Clamp01(c);
    }
    std::stable_sort(stops.begin(), stops.end(), [](const GradientStop& a, const GradientStop& b) {
        return a.position < b.position;
    });
}

std::array<float, 3> AtlasEngine::SampleGradient(const std::vector<GradientStop>& stops, float t) {
    t = Clamp01(t);
    if (stops.empty()) return {t, t, t};
    if (stops.size() == 1) return stops[0].color;
    if (t <= stops.front().position) return stops.front().color;
    if (t >= stops.back().position) return stops.back().color;
    for (std::size_t i = 0; i + 1 < stops.size(); ++i) {
        const auto& a = stops[i];
        const auto& b = stops[i + 1];
        if (t <= b.position) {
            const float span = b.position - a.position;
            const float u = (span > 1e-6f) ? Clamp01((t - a.position) / span) : 0.0f;
            return {
                a.color[0] + (b.color[0] - a.color[0]) * u,
                a.color[1] + (b.color[1] - a.color[1]) * u,
                a.color[2] + (b.color[2] - a.color[2]) * u
            };
        }
    }
    return stops.back().color;
}

void AtlasEngine::ApplyLayerToBuffer(int width, int height,
                                     const uint8_t* maskBbox,
                                     int bx0, int by0, int bx1, int by1,
                                     const GradientMapLayer& layer,
                                     uint8_t* inoutStraightRgba) {
    if (!maskBbox || !inoutStraightRgba || width <= 0 || height <= 0) return;
    const float opacity = Clamp01(layer.opacity);
    if (opacity <= 1e-4f) return;
    const int bw = bx1 - bx0;
    const int bh = by1 - by0;
    if (bw <= 0 || bh <= 0) return;

    std::vector<GradientStop> sortedStops = layer.stops;
    SortStops(sortedStops);
    if (sortedStops.empty()) sortedStops = {{0.0f, {0, 0, 0}}, {1.0f, {1, 1, 1}}};

    const float shadow = std::clamp(layer.shadowLevel, 0.0f, 0.95f);
    const float highlight = std::clamp(layer.highlightLevel, shadow + 0.02f, 1.0f);
    const float invRange = 1.0f / (highlight - shadow);

    std::array<std::array<float, 3>, 256> lut{};
    for (int i = 0; i < 256; ++i) {
        float t = Clamp01((static_cast<float>(i) / 255.0f - shadow) * invRange);
        if (layer.reverse) t = 1.0f - t;
        lut[static_cast<std::size_t>(i)] = SampleGradient(sortedStops, t);
    }

    constexpr float kInv255 = 1.0f / 255.0f;
    for (int y = by0; y < by1; ++y) {
        const uint8_t* maskRow = maskBbox + static_cast<std::size_t>(y - by0) * bw;
        uint8_t* pxRow = inoutStraightRgba + (static_cast<std::size_t>(y) * width + bx0) * 4u;
        for (int lx = 0; lx < bw; ++lx) {
            const uint8_t mw = maskRow[lx];
            if (mw == 0) continue;
            uint8_t* px = pxRow + static_cast<std::size_t>(lx) * 4u;
            if (px[3] == 0) continue;

            const float br = px[0] * kInv255;
            const float bg = px[1] * kInv255;
            const float bb = px[2] * kInv255;

            const float lumF = Clamp01(0.2126f * br + 0.7152f * bg + 0.0722f * bb) * 255.0f;
            const int idx0 = std::clamp(static_cast<int>(lumF), 0, 255);
            const int idx1 = std::min(idx0 + 1, 255);
            const float frac = lumF - static_cast<float>(idx0);
            const auto& c0 = lut[static_cast<std::size_t>(idx0)];
            const auto& c1 = lut[static_cast<std::size_t>(idx1)];
            const float sr = c0[0] + (c1[0] - c0[0]) * frac;
            const float sg = c0[1] + (c1[1] - c0[1]) * frac;
            const float sb = c0[2] + (c1[2] - c0[2]) * frac;

            float outR = sr, outG = sg, outB = sb;
            BlendRgb(layer.blendMode, br, bg, bb, sr, sg, sb, outR, outG, outB);

            const float w = opacity * (mw * kInv255);
            px[0] = static_cast<uint8_t>(std::lround(Clamp01(br + (outR - br) * w) * 255.0f));
            px[1] = static_cast<uint8_t>(std::lround(Clamp01(bg + (outG - bg) * w) * 255.0f));
            px[2] = static_cast<uint8_t>(std::lround(Clamp01(bb + (outB - bb) * w) * 255.0f));
        }
    }
}

bool AtlasEngine::EnsureComposed(std::string& outError) {
    outError.clear();
    if (!IsLoaded()) {
        outError = "当前未加载模型";
        return false;
    }
    if (!compositionDirty_) return true;
    for (std::size_t i = 0; i < atlasPixels_.size(); ++i) {
        atlasPixels_[i].workingRgba = atlasPixels_[i].originalRgba;
        atlasPixels_[i].touched = false;
        atlases_[i].touchedByLayers = false;
    }
    for (const auto& layer : layers_) {
        if (!layer.enabled || layer.meshIds.empty() || layer.opacity <= 1e-4f) continue;
        const auto& maskEntry = GetOrBuildMask(layer);
        for (const auto& m : maskEntry.masks) {
            if (m.atlasIndex < 0 || static_cast<std::size_t>(m.atlasIndex) >= atlasPixels_.size()) continue;
            auto& buf = atlasPixels_[static_cast<std::size_t>(m.atlasIndex)];
            ApplyLayerToBuffer(buf.width, buf.height, m.weights.data(),
                               m.bx0, m.by0, m.bx1, m.by1, layer, buf.workingRgba.data());
            buf.touched = true;
            atlases_[static_cast<std::size_t>(m.atlasIndex)].touchedByLayers = true;
        }
    }
    compositionDirty_ = false;
    return true;
}

bool AtlasEngine::EncodeAtlasPreviewPng(int atlasIndex, bool edited, int maxPreviewSide,
                                        std::vector<uint8_t>& outPng, std::string& outError) {
    outError.clear();
    if (!IsLoaded() || atlasIndex < 0 || static_cast<std::size_t>(atlasIndex) >= atlasPixels_.size()) {
        outError = "Atlas index out of range";
        return false;
    }
    if (edited && !EnsureComposed(outError)) return false;
    const auto& buf = atlasPixels_[static_cast<std::size_t>(atlasIndex)];
    const uint8_t* src = (edited && buf.touched) ? buf.workingRgba.data() : buf.originalRgba.data();

    if (maxPreviewSide > 0 && (buf.width > maxPreviewSide || buf.height > maxPreviewSide)) {
        const float scale = static_cast<float>(maxPreviewSide) / static_cast<float>(std::max(buf.width, buf.height));
        const int dw = std::max(1, static_cast<int>(std::lround(buf.width * scale)));
        const int dh = std::max(1, static_cast<int>(std::lround(buf.height * scale)));
        std::vector<uint8_t> small;
        DownscaleStraightRgba(src, buf.width, buf.height, dw, dh, small);
        if (!EncodeRgbaToPng(dw, dh, small.data(), 1, outPng)) {
            outError = "Failed to encode preview PNG";
            return false;
        }
        return true;
    }
    if (!EncodeRgbaToPng(buf.width, buf.height, src, 1, outPng)) {
        outError = "Failed to encode preview PNG";
        return false;
    }
    return true;
}

bool AtlasEngine::EncodeComposedThumbnailPng(int maxSide, std::vector<uint8_t>& outPng, std::string& outError) {
    outPng.clear();
    outError.clear();
    if (!IsLoaded()) {
        outError = "当前未加载模型";
        return false;
    }
    const auto affected = GetAffectedAtlasIndices();
    const int atlasIdx = affected.empty() ? 0 : affected.front();
    return EncodeAtlasPreviewPng(atlasIdx, true, maxSide > 0 ? maxSide : 256, outPng, outError);
}

bool AtlasEngine::SaveAffectedAtlases(bool autoBackupIfMissing,
                                      std::vector<std::string>& outSavedRelativePaths,
                                      std::string& outError) {
    outSavedRelativePaths.clear();
    outError.clear();
    if (!IsLoaded()) {
        outError = "当前未加载模型";
        return false;
    }
    compositionDirty_ = true;
    if (!EnsureComposed(outError)) return false;

    const auto affected = GetAffectedAtlasIndices();
    if (affected.empty()) {
        outError = "当前没有启用的渐变映射图层或未选择目标 Mesh";
        return false;
    }
    if (autoBackupIfMissing && !HasOriginalBackup()) {
        if (!CreateOriginalBackup(false, outError)) return false;
    }
    for (int idx : affected) {
        const auto& info = atlases_[static_cast<std::size_t>(idx)];
        const auto& buf = atlasPixels_[static_cast<std::size_t>(idx)];
        if (!WritePngAtomic(PathFromUtf8(info.filePath), buf.width, buf.height, buf.workingRgba.data(), outError)) {
            return false;
        }
        outSavedRelativePaths.push_back(info.relativePath.empty() ? info.filePath : info.relativePath);
    }
    return true;
}

bool AtlasEngine::SaveComposedAtlasesToDir(const std::string& targetRootDir,
                                           std::vector<std::string>& outSavedRelativePaths,
                                           std::string& outError) {
    outSavedRelativePaths.clear();
    outError.clear();
    if (!IsLoaded()) {
        outError = "当前未加载模型";
        return false;
    }
    compositionDirty_ = true;
    if (!EnsureComposed(outError)) return false;

    const auto affected = GetAffectedAtlasIndices();
    if (affected.empty()) {
        outError = "当前没有启用的渐变映射图层或未选择目标 Mesh（如需原图可直接使用内置「原始纹理」）";
        return false;
    }

    const fs::path root = PathFromUtf8(targetRootDir);
    std::error_code ec;
    fs::create_directories(root, ec);
    if (ec) {
        outError = "无法创建纹理集目录: " + ec.message();
        return false;
    }

    for (int idx : affected) {
        const auto& info = atlases_[static_cast<std::size_t>(idx)];
        const auto& buf = atlasPixels_[static_cast<std::size_t>(idx)];
        const fs::path rel = info.relativePath.empty()
            ? PathFromUtf8(info.filePath).filename()
            : PathFromUtf8(info.relativePath);
        const fs::path dst = (root / rel).lexically_normal();
        if (dst.has_parent_path()) {
            fs::create_directories(dst.parent_path(), ec);
            if (ec) {
                outError = "无法创建纹理集子目录: " + ec.message();
                return false;
            }
        }
        if (!WritePngAtomic(dst, buf.width, buf.height, buf.workingRgba.data(), outError)) {
            return false;
        }
        outSavedRelativePaths.push_back(info.relativePath.empty() ? Utf8FromPath(rel) : info.relativePath);
    }
    return true;
}

bool AtlasEngine::ApplyAtlasFilesFromDir(const std::string& presetAtlasesDir,
                                         bool restoreUntouchedFromBackup,
                                         std::vector<std::string>& outAppliedRelativePaths,
                                         std::string& outError) {
    outAppliedRelativePaths.clear();
    outError.clear();
    if (!IsLoaded()) {
        outError = "当前未加载模型";
        return false;
    }
    // Always safeguard original unedited textures before swapping live files.
    if (!HasOriginalBackup()) {
        if (!CreateOriginalBackup(false, outError)) return false;
    }

    const fs::path presetRoot = PathFromUtf8(presetAtlasesDir);
    const fs::path backupRoot = PathFromUtf8(GetBackupDirectory());
    std::error_code ec;
    int appliedFromPreset = 0;

    for (const auto& info : atlases_) {
        const fs::path dst = PathFromUtf8(info.filePath);
        const fs::path rel = info.relativePath.empty() ? dst.filename() : PathFromUtf8(info.relativePath);
        const fs::path presetSrc = (presetRoot / rel).lexically_normal();
        if (fs::is_regular_file(presetSrc, ec)) {
            if (!CopyFileAtomic(presetSrc, dst, outError)) {
                return false;
            }
            outAppliedRelativePaths.push_back(info.relativePath.empty() ? Utf8FromPath(rel) : info.relativePath);
            ++appliedFromPreset;
        } else if (restoreUntouchedFromBackup) {
            const fs::path backupSrc = (backupRoot / rel).lexically_normal();
            if (fs::is_regular_file(backupSrc, ec)) {
                if (!CopyFileAtomic(backupSrc, dst, outError)) {
                    return false;
                }
            }
        }
    }

    if (appliedFromPreset == 0) {
        outError = "该纹理集目录中未找到匹配的贴图 PNG 文件";
        return false;
    }
    return true;
}

std::vector<std::string> AtlasEngine::HitTestMeshesAtUv(int atlasIndex, float u, float v) const {
    std::vector<std::string> hits;
    for (const auto& g : meshes_) {
        if (g.textureIndex != atlasIndex) continue;
        if (u < g.uvMinU || u > g.uvMaxU || v < g.uvMinV || v > g.uvMaxV) continue;
        const std::size_t triCount = g.indices.size() / 3;
        const std::size_t vCount = g.uvs.size();
        bool inside = false;
        for (std::size_t t = 0; t < triCount; ++t) {
            const uint16_t i0 = g.indices[t * 3 + 0];
            const uint16_t i1 = g.indices[t * 3 + 1];
            const uint16_t i2 = g.indices[t * 3 + 2];
            if (i0 >= vCount || i1 >= vCount || i2 >= vCount) continue;
            float x0 = g.uvs[i0][0], y0 = g.uvs[i0][1];
            float x1 = g.uvs[i1][0], y1 = g.uvs[i1][1];
            float x2 = g.uvs[i2][0], y2 = g.uvs[i2][1];
            float area = EdgeFunction(x0, y0, x1, y1, x2, y2);
            if (std::fabs(area) < 1e-9f) continue;
            if (area < 0.0f) { std::swap(x1, x2); std::swap(y1, y2); area = -area; }
            const float eps = -1e-4f * area;
            if (EdgeFunction(x1, y1, x2, y2, u, v) >= eps &&
                EdgeFunction(x2, y2, x0, y0, u, v) >= eps &&
                EdgeFunction(x0, y0, x1, y1, u, v) >= eps) {
                inside = true;
                break;
            }
        }
        if (inside) hits.push_back(g.artMeshId);
    }
    return hits;
}

const MeshUvGeometry* AtlasEngine::FindMesh(const std::string& meshId) const {
    const auto it = meshById_.find(meshId);
    if (it == meshById_.end()) return nullptr;
    return &meshes_[it->second];
}

std::vector<int> AtlasEngine::GetAffectedAtlasIndices() const {
    std::unordered_set<int> s;
    for (const auto& layer : layers_) {
        if (!layer.enabled || layer.opacity <= 1e-4f) continue;
        for (const auto& id : layer.meshIds) {
            if (const auto* g = FindMesh(id)) {
                if (g->textureIndex >= 0 && static_cast<std::size_t>(g->textureIndex) < atlases_.size()) {
                    s.insert(g->textureIndex);
                }
            }
        }
    }
    std::vector<int> out(s.begin(), s.end());
    std::sort(out.begin(), out.end());
    return out;
}

const std::vector<GradientPreset>& AtlasEngine::GetBuiltInPresets() {
    static const std::vector<GradientPreset> kPresets = {
        {"sakura_gold", "樱花粉金", "Sakura Gold", {
            {0.00f, {0.20f, 0.08f, 0.19f}}, {0.48f, {0.93f, 0.47f, 0.65f}},
            {0.82f, {0.99f, 0.78f, 0.78f}}, {1.00f, {1.00f, 0.96f, 0.88f}},
        }},
        {"cyber_neon", "赛博霓虹", "Cyber Neon", {
            {0.00f, {0.06f, 0.04f, 0.22f}}, {0.42f, {0.62f, 0.12f, 0.78f}},
            {0.78f, {0.10f, 0.82f, 0.96f}}, {1.00f, {0.92f, 1.00f, 1.00f}},
        }},
        {"sunset_glow", "落日余晖", "Sunset Glow", {
            {0.00f, {0.16f, 0.07f, 0.26f}}, {0.40f, {0.82f, 0.24f, 0.34f}},
            {0.75f, {0.99f, 0.62f, 0.26f}}, {1.00f, {1.00f, 0.95f, 0.76f}},
        }},
        {"ice_silver", "冰月银蓝", "Moon Silver", {
            {0.00f, {0.07f, 0.13f, 0.26f}}, {0.45f, {0.32f, 0.56f, 0.82f}},
            {0.80f, {0.75f, 0.89f, 0.98f}}, {1.00f, {0.97f, 0.99f, 1.00f}},
        }},
        {"emerald_forest", "森灵翡翠", "Emerald Forest", {
            {0.00f, {0.05f, 0.15f, 0.14f}}, {0.45f, {0.12f, 0.54f, 0.44f}},
            {0.80f, {0.58f, 0.88f, 0.64f}}, {1.00f, {0.94f, 0.99f, 0.88f}},
        }},
        {"obsidian_gold", "黑金流光", "Obsidian Gold", {
            {0.00f, {0.05f, 0.05f, 0.07f}}, {0.35f, {0.26f, 0.20f, 0.12f}},
            {0.72f, {0.85f, 0.66f, 0.28f}}, {1.00f, {1.00f, 0.94f, 0.72f}},
        }},
        {"wisteria_dream", "紫藤梦境", "Wisteria Dream", {
            {0.00f, {0.12f, 0.08f, 0.25f}}, {0.45f, {0.48f, 0.34f, 0.82f}},
            {0.80f, {0.84f, 0.69f, 0.98f}}, {1.00f, {0.98f, 0.94f, 1.00f}},
        }},
        {"vintage_sepia", "复古棕褐", "Vintage Sepia", {
            {0.00f, {0.12f, 0.07f, 0.04f}}, {0.50f, {0.55f, 0.38f, 0.24f}},
            {1.00f, {0.96f, 0.89f, 0.77f}},
        }},
        {"ink_mono", "水墨黑白", "Ink Monochrome", {
            {0.00f, {0.04f, 0.04f, 0.06f}}, {0.50f, {0.48f, 0.50f, 0.54f}},
            {1.00f, {0.96f, 0.97f, 0.98f}},
        }},
    };
    return kPresets;
}

} // namespace vts_grad
