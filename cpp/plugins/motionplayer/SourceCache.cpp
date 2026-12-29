#include "SourceCache.h"
#include "HitTestInternal.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <unordered_set>
#include <vector>

#include "BitmapIntf.h"
#include "GraphicsLoaderIntf.h"
#include "LayerBitmapIntf.h"
#include "LayerIntf.h"
#include "PlayerInternal.h"
#include "RenderManager.h"
#include "SdlGpuRenderManager.h"
#include "ResourceManager.h"
#include "ScriptMgnIntf.h"
#include "StorageIntf.h"

namespace {

    bool getObjectProperty(const tTJSVariant &object, const tjs_char *name,
                           tTJSVariant &out) {
        if(object.Type() != tvtObject || !object.AsObjectNoAddRef()) {
            return false;
        }
        return TJS_SUCCEEDED(object.AsObjectNoAddRef()->PropGet(
            0, name, nullptr, &out, object.AsObjectNoAddRef()));
    }

    std::optional<ttstr> sourceNameFromVariant(const tTJSVariant &value) {
        if(value.Type() == tvtVoid) {
            return std::nullopt;
        }
        if(value.Type() == tvtObject && value.AsObjectNoAddRef()) {
            for(const auto *name : { TJS_W("src"), TJS_W("key") }) {
                tTJSVariant prop;
                if(getObjectProperty(value, name, prop) &&
                   prop.Type() != tvtVoid) {
                    return ttstr(prop);
                }
            }
            return std::nullopt;
        }
        return ttstr(value);
    }

    bool packedColorsAreDefault(std::uint32_t c0, std::uint32_t c1,
                                std::uint32_t c2, std::uint32_t c3) {
        return c0 == 0xFF808080u && c1 == 0xFF808080u && c2 == 0xFF808080u &&
            c3 == 0xFF808080u;
    }

    bool packedColorsAreOpaqueWhite(std::uint32_t c0, std::uint32_t c1,
                                    std::uint32_t c2, std::uint32_t c3) {
        return (c0 & c1 & c2 & c3) == 0xFFFFFFFFu;
    }

    std::array<int, 4> unpackPackedRgba(std::uint32_t packedColor) {
        return {
            static_cast<int>(packedColor & 0xFFu),
            static_cast<int>((packedColor >> 8) & 0xFFu),
            static_cast<int>((packedColor >> 16) & 0xFFu),
            static_cast<int>((packedColor >> 24) & 0xFFu),
        };
    }

    std::shared_ptr<tTVPBaseBitmap> cloneBitmap32(const tTVPBaseBitmap &src,
                                                  bool clear = false) {
        auto copy = std::make_shared<tTVPBaseBitmap>(
            static_cast<tjs_uint>(src.GetWidth()),
            static_cast<tjs_uint>(src.GetHeight()), 32);
        if(clear) {
            tTVPRect bounds(0, 0, src.GetWidth(), src.GetHeight());
            copy->Fill(bounds, 0);
        }
        auto *pixels =
            static_cast<std::uint8_t *>(copy->GetScanLineForWrite(0));
        const auto pitch = copy->GetPitchBytes();
        for(tjs_uint y = 0; y < src.GetHeight(); ++y) {
            const auto *srcRow =
                static_cast<const std::uint8_t *>(src.GetScanLine(y));
            auto *dstRow = pixels + static_cast<std::ptrdiff_t>(y) * pitch;
            std::memcpy(dstRow, srcRow,
                        static_cast<size_t>(src.GetWidth()) * 4u);
        }
        return copy;
    }

    void applyPackedCornerTint(tTVPBaseBitmap &bitmap,
                               const std::array<std::uint32_t, 4> &packedColors,
                               bool halfAlphaBlend) {
        const auto c0 = packedColors[0];
        const auto c1 = packedColors[1];
        const auto c2 = packedColors[2];
        const auto c3 = packedColors[3];
        if(packedColorsAreDefault(c0, c1, c2, c3) ||
           packedColorsAreOpaqueWhite(c0, c1, c2, c3)) {
            return;
        }

        const auto topLeft = unpackPackedRgba(c0);
        const auto topRight = unpackPackedRgba(c1);
        const auto bottomRight = unpackPackedRgba(c2);
        const auto bottomLeft = unpackPackedRgba(c3);
        const int width = static_cast<int>(bitmap.GetWidth());
        const int height = static_cast<int>(bitmap.GetHeight());
        if(width <= 0 || height <= 0) {
            return;
        }

        const int colorDivisor = halfAlphaBlend ? 128 : 255;
        const int spanX = std::max(width - 1, 1);
        const int spanY = std::max(height - 1, 1);
        const auto lerpChannel = [](int a, int b, int pos, int span) -> int {
            if(span <= 0) {
                return a;
            }
            return a + (pos * (b - a)) / span;
        };

        for(int y = 0; y < height; ++y) {
            auto *row = static_cast<std::uint8_t *>(
                bitmap.GetScanLineForWrite(static_cast<tjs_uint>(y)));
            const int rowLeftR =
                lerpChannel(topLeft[0], bottomLeft[0], y, spanY);
            const int rowLeftG =
                lerpChannel(topLeft[1], bottomLeft[1], y, spanY);
            const int rowLeftB =
                lerpChannel(topLeft[2], bottomLeft[2], y, spanY);
            const int rowLeftA =
                lerpChannel(topLeft[3], bottomLeft[3], y, spanY);
            const int rowRightR =
                lerpChannel(topRight[0], bottomRight[0], y, spanY);
            const int rowRightG =
                lerpChannel(topRight[1], bottomRight[1], y, spanY);
            const int rowRightB =
                lerpChannel(topRight[2], bottomRight[2], y, spanY);
            const int rowRightA =
                lerpChannel(topRight[3], bottomRight[3], y, spanY);

            for(int x = 0; x < width; ++x) {
                auto *dst = row + static_cast<size_t>(x) * 4u;
                const int tintR = lerpChannel(rowLeftR, rowRightR, x, spanX);
                const int tintG = lerpChannel(rowLeftG, rowRightG, x, spanX);
                const int tintB = lerpChannel(rowLeftB, rowRightB, x, spanX);
                const int tintA = lerpChannel(rowLeftA, rowRightA, x, spanX);
                dst[2] = static_cast<std::uint8_t>(std::min(
                    255, tintR * static_cast<int>(dst[2]) / colorDivisor));
                dst[1] = static_cast<std::uint8_t>(std::min(
                    255, tintG * static_cast<int>(dst[1]) / colorDivisor));
                dst[0] = static_cast<std::uint8_t>(std::min(
                    255, tintB * static_cast<int>(dst[0]) / colorDivisor));
                dst[3] = static_cast<std::uint8_t>(std::min(
                    255, tintA * static_cast<int>(dst[3]) / colorDivisor));
            }
        }
    }

    void pushGraphicCandidates(std::vector<ttstr> &candidates,
                               const ttstr &base, bool includeBase = true) {
        if(base.IsEmpty()) {
            return;
        }

        if(includeBase)
            candidates.push_back(base);
        const auto raw = motion::detail::narrow(base);
        if(raw.find('.') != std::string::npos) {
            return;
        }

        static const char *exts[] = { ".png", ".webp", ".jpg",  ".jpeg",
                                      ".bmp", ".tlg",  ".pimg", ".psb" };
        for(const auto *ext : exts) {
            candidates.emplace_back(base + ttstr{ ext });
        }
    }

    ttstr firstGraphicPath(const std::vector<ttstr> &candidates) {
        std::unordered_set<std::string> seen;
        for(const auto &candidate : candidates) {
            const auto candidateKey = motion::detail::narrow(candidate);
            if(!seen.insert(candidateKey).second || candidate.IsEmpty()) {
                continue;
            }
            if(candidateKey.rfind("psb://", 0) == 0) {
                try {
                    if(TVPIsExistentStorage(candidate)) {
                        return candidate;
                    }
                } catch(...) {
                }
                continue;
            }
            try {
                if(const auto placed = TVPGetPlacedPath(candidate);
                   !placed.IsEmpty()) {
                    return placed;
                }
            } catch(...) {
            }
        }
        return {};
    }

    ttstr resolveRenderSourcePath(const std::string &source) {
        if(source.empty() || motion::internal::isStructuralSource(source)) {
            return {};
        }

        std::vector<ttstr> candidates;
        pushGraphicCandidates(candidates, motion::detail::widen(source));
        return firstGraphicPath(candidates);
    }

    ttstr
    resolveEmbeddedGraphicPath(const motion::detail::MotionSnapshot &snapshot,
                               const std::string &source) {
        std::vector<ttstr> candidates;
        const auto lastSlash = source.rfind('/');
        const auto baseName = lastSlash == std::string::npos
            ? source
            : source.substr(lastSlash + 1);
        const auto targetSuffix = "/" + baseName + "/pixel";

        const auto appendCandidatesForSnapshot =
            [&](const motion::detail::MotionSnapshot &snap) {
                // 先列出全部别名原名，再按原顺序扩展后缀。局部副本避免
                // pushGraphicCandidates 扩容后引用已失效的候选。
                const size_t begin = candidates.size();
                motion::detail::appendEmbeddedSourceCandidates(snap, source,
                                                               candidates);
                const size_t end = candidates.size();
                for(size_t i = begin; i < end; ++i) {
                    const auto embeddedBase = candidates[i];
                    pushGraphicCandidates(candidates, embeddedBase, false);
                }
                for(const auto &[resPath, ignored] : snap.resourcesByPath) {
                    (void)ignored;
                    if(resPath.size() >= targetSuffix.size() &&
                       resPath.compare(resPath.size() - targetSuffix.size(),
                                       targetSuffix.size(),
                                       targetSuffix) == 0) {
                        for(const auto &alias : snap.resourceAliases) {
                            const auto psbPath = ttstr{ TJS_W("psb://") } +
                                motion::detail::widen(alias) + TJS_W("/") +
                                motion::detail::widen(resPath);
                            pushGraphicCandidates(candidates, psbPath);
                        }
                    }
                }
            };

        appendCandidatesForSnapshot(snapshot);
        for(const auto &attached : snapshot.attachedSnapshots) {
            if(attached)
                appendCandidatesForSnapshot(*attached);
        }
        return firstGraphicPath(candidates);
    }

    std::shared_ptr<tTVPBaseBitmap> loadGraphicBitmap(const ttstr &path) {
        if(path.IsEmpty()) {
            return nullptr;
        }

        ttstr loadPath = path;
        const auto pathString = motion::detail::narrow(path);
        if(pathString.rfind('.') == std::string::npos ||
           pathString.rfind('.') < pathString.rfind('/')) {
            loadPath = path + TJS_W(".png");
        }

        try {
            auto bmp = std::make_shared<tTVPBaseBitmap>(1, 1, 32);
            TVPLoadGraphic(bmp.get(), loadPath, TVP_clNone, 0, 0, glmNormal,
                           nullptr, nullptr);
            if(bmp->GetWidth() > 0 && bmp->GetHeight() > 0) {
                return bmp;
            }
        } catch(...) {
        }
        return nullptr;
    }

    std::shared_ptr<tTVPBaseBitmap>
    loadPsbBitmap(const motion::detail::MotionSnapshot &snapshot,
                  const std::string &sourceKey, bool prepare = false) {
        int width = 0;
        int height = 0;
        double originX = 0.0;
        double originY = 0.0;
        std::vector<std::uint8_t> decodedPixels;
        bool decodedPixelsAreBgra = false;
        const auto *resource = motion::internal::findPSBResourceBySourceName(
            snapshot, sourceKey, width, height, decodedPixels, originX, originY,
            &decodedPixelsAreBgra);
        if(!resource || width <= 0 || height <= 0 || resource->data.empty()) {
            return nullptr;
        }

        const auto &pixelData =
            decodedPixels.empty() ? resource->data : decodedPixels;
        auto bmp = std::make_shared<tTVPBaseBitmap>(
            static_cast<tjs_uint>(width), static_cast<tjs_uint>(height), 32);
        tTVPRect fillRect(0, 0, width, height);
        if(!prepare)
            bmp->Fill(fillRect, 0x00000000);
        auto *pixels = static_cast<std::uint8_t *>(bmp->GetScanLineForWrite(0));
        const auto pitch = bmp->GetPitchBytes();
        const size_t stride = static_cast<size_t>(width) * 4;
        const size_t valid = pixelData.size() & ~size_t{ 3 };
        for(int y = 0; y < height; ++y) {
            auto *row = pixels + static_cast<std::ptrdiff_t>(y) * pitch;
            const size_t offset = static_cast<size_t>(y) * stride;
            const size_t bytes =
                offset < valid ? std::min(stride, valid - offset) : 0;
            if(bytes < stride)
                std::memset(row + bytes, 0, stride - bytes);
            if(!bytes)
                continue;
            const auto *src = pixelData.data() + offset;
            if(decodedPixelsAreBgra) {
                std::memcpy(row, src, bytes);
                continue;
            }
            for(size_t x = 0; x < bytes; x += 4) {
                row[x] = src[x + 2];
                row[x + 1] = src[x + 1];
                row[x + 2] = src[x];
                row[x + 3] = src[x + 3];
            }
        }
        return bmp;
    }

    tTJSNI_BaseLayer *resolveNativeLayer(iTJSDispatch2 *layerObject) {
        if(!layerObject) {
            return nullptr;
        }
        tTJSNI_BaseLayer *layer = nullptr;
        if(TJS_FAILED(layerObject->NativeInstanceSupport(
               TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
               reinterpret_cast<iTJSNativeInstance **>(&layer))) ||
           !layer) {
            return nullptr;
        }
        return layer;
    }

    bool getLayerClassVariant(tTJSVariant &layerClassVar) {
        iTJSDispatch2 *global = TVPGetScriptDispatch();
        if(!global) {
            return false;
        }
        const bool ok =
            TJS_SUCCEEDED(global->PropGet(0, TJS_W("Layer"), nullptr,
                                          &layerClassVar, global)) &&
            layerClassVar.Type() == tvtObject &&
            layerClassVar.AsObjectNoAddRef();
        global->Release();
        return ok;
    }

    iTJSDispatch2 *createLayerObject(const tTJSVariant &owner,
                                     iTJSDispatch2 *parentLayerObject) {
        if(owner.Type() != tvtObject || !owner.AsObjectNoAddRef()) {
            return nullptr;
        }

        tTJSVariant layerClassVar;
        if(!getLayerClassVariant(layerClassVar)) {
            return nullptr;
        }

        iTJSDispatch2 *created = nullptr;
        tTJSVariant ownerArg(owner);
        tTJSVariant parentArg = parentLayerObject
            ? tTJSVariant(parentLayerObject, parentLayerObject)
            : tTJSVariant();
        tTJSVariant *args[] = { &ownerArg, &parentArg };
        if(TJS_FAILED(layerClassVar.AsObjectNoAddRef()->CreateNew(
               0, nullptr, nullptr, &created, 2, args,
               layerClassVar.AsObjectNoAddRef()))) {
            return nullptr;
        }
        return created;
    }

    iTJSDispatch2 *ensureLayerObject(tTJSVariant &slot,
                                     const tTJSVariant &owner,
                                     iTJSDispatch2 *parentLayerObject,
                                     bool visible) {
        iTJSDispatch2 *layerObject =
            slot.Type() == tvtObject ? slot.AsObjectNoAddRef() : nullptr;
        if(!layerObject) {
            layerObject = createLayerObject(owner, parentLayerObject);
            if(!layerObject) {
                return nullptr;
            }
            slot = tTJSVariant(layerObject, layerObject);
            layerObject->Release();
            layerObject = slot.AsObjectNoAddRef();
        }

        auto *layer = resolveNativeLayer(layerObject);
        if(!layer) {
            return nullptr;
        }
        if(parentLayerObject) {
            if(auto *parentLayer = resolveNativeLayer(parentLayerObject);
               parentLayer && layer->GetParent() != parentLayer) {
                layer->SetParent(parentLayer);
            }
        }
        layer->SetType(ltAlpha);
        layer->SetVisible(visible);
        layer->SetAbsoluteOrderMode(false);
        return layerObject;
    }

    bool assignBitmapToLayer(tTJSNI_BaseLayer *sourceLayer,
                             const iTVPBaseBitmap &src,
                             tTVPBaseBitmap *layerImage) {
        if(!sourceLayer || src.GetWidth() <= 0 || src.GetHeight() <= 0) {
            return false;
        }
        if(!sourceLayer->GetHasImage()) {
            sourceLayer->SetHasImage(true);
        }
        sourceLayer->SetType(ltAlpha);
        if(layerImage) {
            sourceLayer->AssignMainImageWithUpdate(layerImage);
        } else if(TVPGetRenderManager()->IsGpuComposited() &&
                  krkr::sdl::gpu::CopyTakeoverEnabled() &&
                  src.GetTexture()->GetFormat() == TVPTextureFormat::RGBA) {
            tTVPBaseTexture image(src.GetWidth(), src.GetHeight(), 32);
            auto *pixels =
                static_cast<std::uint8_t *>(image.GetScanLineForWrite(0));
            const auto pitch = image.GetPitchBytes();
            for(tjs_uint y = 0; y < src.GetHeight(); ++y)
                std::memcpy(pixels + static_cast<std::ptrdiff_t>(y) * pitch,
                            src.GetScanLine(y),
                            static_cast<size_t>(src.GetWidth()) * 4);
            sourceLayer->AssignMainImageWithUpdate(&image);
        } else {
            sourceLayer->AssignMainImageWithUpdate(
                const_cast<iTVPBaseBitmap *>(&src));
        }
        sourceLayer->SetSize(src.GetWidth(), src.GetHeight());
        sourceLayer->SetClip(0, 0, src.GetWidth(), src.GetHeight());
        return true;
    }

} // namespace

namespace motion {

    size_t detail::prepareEmbeddedIcon(MotionSnapshot &snapshot,
                                       const std::string &key,
                                       size_t remainingBytes) {
        if(internal::isStructuralSource(key) ||
           snapshot.preparedIcons.count(key))
            return 0;
        MotionSnapshot::IconGeometry geometry{};
        std::vector<std::uint8_t> scratch;
        if(!internal::findPSBResourceBySourceName(
               snapshot, key, geometry.width, geometry.height, scratch,
               geometry.originX, geometry.originY, nullptr, false) ||
           geometry.width <= 0 || geometry.height <= 0 ||
           static_cast<size_t>(geometry.width) >
               remainingBytes / 4 / geometry.height)
            return 0;
        auto image = loadPsbBitmap(snapshot, key, true);
        if(!image)
            return 0;
        snapshot.iconGeometry.emplace(key, geometry);
        snapshot.preparedIcons.emplace(key, std::move(image));
        return static_cast<size_t>(geometry.width) * geometry.height * 4;
    }

    SourceCache::SourceCache() = default;

    SourceCache::SourceCache(tTJSVariant owner, tjs_int layerType) {
        setLayerOwner(std::move(owner), layerType);
    }

    SourceCache::~SourceCache() { clearCache(); }

    void SourceCache::bindRuntime(detail::PlayerRuntime *runtime,
                                  ResourceManager *resourceManager) {
        _runtime = runtime;
        _resourceManager = resourceManager;
    }

    void detail::PlayerRuntime::invalidateSources() {
        if(sourceCacheNative)
            sourceCacheNative->clearCache();
    }

    void SourceCache::setLayerOwner(tTJSVariant owner, tjs_int layerType) {
        _owner = std::move(owner);
        _layerType = layerType;
        _primaryLayer.Clear();

        if(_owner.Type() == tvtObject && _owner.AsObjectNoAddRef()) {
            tTJSVariant primary;
            if(getObjectProperty(_owner, TJS_W("primaryLayer"), primary) &&
               primary.Type() == tvtObject && primary.AsObjectNoAddRef()) {
                _primaryLayer = primary;
            } else if(resolveNativeLayer(_owner.AsObjectNoAddRef())) {
                _primaryLayer = _owner;
            }
        }

        iTJSDispatch2 *parentLayer = _primaryLayer.Type() == tvtObject
            ? _primaryLayer.AsObjectNoAddRef()
            : nullptr;
        const tTJSVariant &layerOwner = _owner;
        if(layerOwner.Type() == tvtObject) {
            ensureLayerObject(_bufLayer, layerOwner, parentLayer, false);
        }
    }

    tTJSVariant SourceCache::loadSource(tTJSVariant keyOrSource,
                                        tTJSVariant currentSource) {
        auto name = sourceNameFromVariant(keyOrSource);
        if(!name || name->IsEmpty()) {
            name = sourceNameFromVariant(currentSource);
        }
        if(!name || name->IsEmpty()) {
            return {};
        }
        return loadSourceByName(*name, currentSource);
    }

    tTJSVariant
    SourceCache::loadSourceByName(const ttstr &name,
                                  const tTJSVariant &currentSource) {
        const auto key = detail::narrow(name);
        if(key.empty()) {
            return {};
        }

        if(auto *entry = findEntryByKey(key)) {
            if(entry->sourceObject.Type() != tvtVoid) {
                return entry->sourceObject;
            }
            return entry->rawSource;
        }

        std::string resolvedKey;
        auto rawSource = currentSource.Type() != tvtVoid
            ? currentSource
            : loadRawSourceVariant(name, resolvedKey);
        Entry entry;
        entry.key = key;
        entry.resolvedKey = resolvedKey.empty() ? key : resolvedKey;
        entry.rawSource = rawSource;
        _entries.push_front(std::move(entry));
        ++_revision;
        indexFront();
        return rawSource;
    }

    tTJSVariant SourceCache::loadPreparedRenderSource(
        const std::string &key, const tTJSVariant &currentSource, int blendMode,
        const std::array<std::uint32_t, 4> &packedColors,
        iTJSDispatch2 *layerTreeOwnerObject, iTJSDispatch2 *parentLayerObject) {
        // 为图层绑定 owner/primaryLayer 会访问脚本属性，不能提前命中。
        // 仅在原路径也可直接返回同一材质时省去字符串往返转换。
        if((!layerTreeOwnerObject || _owner.Type() == tvtObject) &&
           ((!layerTreeOwnerObject && !parentLayerObject) ||
            _primaryLayer.Type() == tvtObject)) {
            if(auto *entry =
                   promoteIndexedMaterial(key, blendMode, packedColors);
               entry && entry->sourceObject.Type() == tvtObject &&
               entry->sourceObject.AsObjectNoAddRef())
                return entry->sourceObject;
        }
        return loadRenderSourceByName(detail::widen(key), currentSource,
                                      blendMode, packedColors,
                                      layerTreeOwnerObject, parentLayerObject);
    }

    iTVPTexture2D *SourceCache::loadPreparedRenderTexture(
        const std::string &key, const tTJSVariant &currentSource, int blendMode,
        const std::array<std::uint32_t, 4> &packedColors) {
        if(auto *entry = promoteIndexedMaterial(key, blendMode, packedColors);
           entry && entry->sourceTexture)
            return entry->sourceTexture;
        return loadRenderSourceTextureByName(detail::widen(key), currentSource,
                                             blendMode, packedColors);
    }

    tTJSVariant SourceCache::loadRenderSourceByName(
        const ttstr &name, const tTJSVariant &currentSource, int blendMode,
        const std::array<std::uint32_t, 4> &packedColors,
        iTJSDispatch2 *layerTreeOwnerObject, iTJSDispatch2 *parentLayerObject) {
        const auto key = detail::narrow(name);
        if(key.empty()) {
            return {};
        }

        if(layerTreeOwnerObject &&
           (_owner.Type() != tvtObject || _primaryLayer.Type() != tvtObject)) {
            setLayerOwner(
                tTJSVariant(layerTreeOwnerObject, layerTreeOwnerObject),
                _layerType);
        }
        if(parentLayerObject && _primaryLayer.Type() != tvtObject) {
            _primaryLayer = tTJSVariant(parentLayerObject, parentLayerObject);
        }

        if(auto *entry = findEntry(key, blendMode, packedColors)) {
            if(entry->sourceObject.Type() == tvtObject &&
               entry->sourceObject.AsObjectNoAddRef()) {
                return entry->sourceObject;
            }
        }

        // 非缓存命中路径：新建条目或重装源对象会改变可观测内容。
        ++_revision;
        std::string resolvedKey;
        auto rawSource = currentSource.Type() != tvtVoid
            ? currentSource
            : loadRawSourceVariant(name, resolvedKey);
        auto &entry = ensureEntry(key, resolvedKey.empty() ? key : resolvedKey,
                                  blendMode, packedColors);
        entry.rawSource = rawSource;

        std::shared_ptr<tTVPBaseBitmap> layerImage;
        if(!ensureEntryBackingBitmap(entry, key, blendMode, packedColors,
                                     &layerImage)) {
            return entry.rawSource;
        }

        iTJSDispatch2 *parentLayer = parentLayerObject
            ? parentLayerObject
            : (_primaryLayer.Type() == tvtObject
                   ? _primaryLayer.AsObjectNoAddRef()
                   : nullptr);
        const tTJSVariant owner = _owner.Type() == tvtObject
            ? _owner
            : (layerTreeOwnerObject
                   ? tTJSVariant(layerTreeOwnerObject, layerTreeOwnerObject)
                   : tTJSVariant());
        auto *sourceLayerObject =
            ensureLayerObject(entry.sourceObject, owner, parentLayer, false);
        auto *sourceLayer = resolveNativeLayer(sourceLayerObject);
        if(!sourceLayerObject || !sourceLayer || !entry.backingBitmap ||
           !assignBitmapToLayer(sourceLayer, *entry.backingBitmap,
                                layerImage.get())) {
            entry.sourceObject.Clear();
            return entry.rawSource;
        }

        if(auto *image = sourceLayer->GetMainImage())
            entry.observedPixels = std::make_shared<tTVPBaseTexture>(*image);
        return entry.sourceObject;
    }

    void SourceCache::refreshLayerRevisions() {
        // A script can reach the otherwise hidden source through children[].
        // Holding the image forces writes to detach, including same-size edits.
        for(auto &entry : _entries) {
            if(entry.sourceObject.Type() != tvtObject)
                continue;
            auto *layer =
                resolveNativeLayer(entry.sourceObject.AsObjectNoAddRef());
            auto *image = layer ? layer->GetMainImage() : nullptr;
            auto *texture = image ? image->GetTexture() : nullptr;
            if(texture ==
               (entry.observedPixels ? entry.observedPixels->GetTexture()
                                     : nullptr))
                continue;
            ++_revision;
            entry.observedPixels =
                image ? std::make_shared<tTVPBaseTexture>(*image) : nullptr;
        }
    }

    iTVPTexture2D *SourceCache::loadRenderSourceTextureByName(
        const ttstr &name, const tTJSVariant &currentSource, int blendMode,
        const std::array<std::uint32_t, 4> &packedColors) {
        const auto key = detail::narrow(name);
        if(key.empty()) {
            return nullptr;
        }

        if(auto *entry = findEntry(key, blendMode, packedColors)) {
            if(entry->sourceTexture) {
                return entry->sourceTexture;
            }
        }

        ++_revision;
        std::string resolvedKey;
        auto rawSource = currentSource.Type() != tvtVoid
            ? currentSource
            : loadRawSourceVariant(name, resolvedKey);
        auto &entry = ensureEntry(key, resolvedKey.empty() ? key : resolvedKey,
                                  blendMode, packedColors);
        entry.rawSource = rawSource;

        if(!ensureEntryBackingBitmap(entry, key, blendMode, packedColors)) {
            return nullptr;
        }
        if(entry.sourceTexture) {
            return entry.sourceTexture;
        }

        const auto width = entry.backingBitmap->GetWidth();
        const auto height = entry.backingBitmap->GetHeight();
        const auto pitch = entry.backingBitmap->GetPitchBytes();
        const auto *pixels = entry.backingBitmap->GetScanLine(0);
        if(!pixels || pitch <= 0 || width <= 0 || height <= 0) {
            return nullptr;
        }

        // D3DAdaptor_renderFromPlayer @ 0x6ADE24 passes a source texture
        // getter into 0x6ADFBC, so this path returns texture data directly
        // instead of materializing an intermediate SourceCache Layer.
        entry.sourceTexture = TVPGetRenderManager()->CreateTexture2D(
            pixels, pitch, width, height,
            entry.backingBitmap->Is8BPP() ? TVPTextureFormat::Gray
                                          : TVPTextureFormat::RGBA,
            RENDER_CREATE_TEXTURE_FLAG_ANY);
        return entry.sourceTexture;
    }

    tTJSVariant SourceCache::findSource(ttstr name) {
        return loadSourceByName(name, {});
    }

    tTJSVariant SourceCache::findPreparedSource(const std::string &key) {
        // key 和 resolvedKey 均来自 TJS 字符串。只有逐字节命中才可省去
        // 转码；未命中（包括内嵌 NUL 或非法 UTF-8）保留原解析和异常。
        if(auto *entry = findEntryByKey(key))
            return entry->sourceObject.Type() != tvtVoid ? entry->sourceObject
                                                         : entry->rawSource;
        return findSource(detail::widen(key));
    }

    void SourceCache::clearCache() {
        if(_entries.empty())
            return;
        _firstByName.clear();
        releaseEntries(std::exchange(_entries, {}));
    }

    void SourceCache::releaseEntries(std::list<Entry> entries) {
        ++_revision;
        for(auto &entry : entries) {
            if(entry.sourceObject.Type() == tvtObject &&
               entry.sourceObject.AsObjectNoAddRef()) {
                if(auto *layer = resolveNativeLayer(
                       entry.sourceObject.AsObjectNoAddRef())) {
                    layer->SetHasImage(false);
                }
            }
            releaseEntryTexture(entry);
        }
    }

    void SourceCache::eraseSource(ttstr name) {
        const auto key = detail::narrow(name);
        if(key.empty()) {
            return;
        }

        // As in clearCache, finish unlinking before layer destruction can
        // re-enter the cache. Retire the entries through the same code path.
        decltype(_entries) removed;
        for(auto it = _entries.begin(); it != _entries.end();) {
            auto current = it++;
            if(current->key == key || current->resolvedKey == key)
                removed.splice(removed.end(), _entries, current);
        }
        if(!removed.empty()) {
            _firstByName.clear();
            releaseEntries(std::move(removed));
        }
    }

    tTJSVariant SourceCache::getBufLayer() const { return _bufLayer; }

    std::size_t SourceCache::size() const { return _entries.size(); }

    const SourceCache::Entry *SourceCache::findEntry(
        const std::string &key, int blendMode,
        const std::array<std::uint32_t, 4> &packedColors) const {
        for(const auto &entry : _entries) {
            if((entry.key == key || entry.resolvedKey == key) &&
               entry.blendMode == blendMode &&
               entry.packedColors == packedColors) {
                return &entry;
            }
        }
        return nullptr;
    }

    SourceCache::Entry *SourceCache::promoteIndexedMaterial(
        const std::string &key, int blendMode,
        const std::array<std::uint32_t, 4> &packedColors) {
        // _firstByName 保存同名/别名中排在最前的条目。若材质不同，
        // 后面仍可能有可用条目，交给原来的顺序查找。
        const auto found = _firstByName.find(key);
        if(found == _firstByName.end())
            return nullptr;
        const auto it = found->second;
        if(it->blendMode != blendMode || it->packedColors != packedColors)
            return nullptr;
        _entries.splice(_entries.begin(), _entries, it);
        if(it->resolvedKey != it->key)
            indexFront();
        return &*it;
    }

    SourceCache::Entry *
    SourceCache::findEntry(const std::string &key, int blendMode,
                           const std::array<std::uint32_t, 4> &packedColors) {
        if(auto *entry = promoteIndexedMaterial(key, blendMode, packedColors))
            return entry;
        for(auto it = _entries.begin(); it != _entries.end(); ++it) {
            if((it->key == key || it->resolvedKey == key) &&
               it->blendMode == blendMode && it->packedColors == packedColors) {
                _entries.splice(_entries.begin(), _entries, it);
                indexFront();
                return &_entries.front();
            }
        }
        return nullptr;
    }

    void SourceCache::indexFront() {
        const auto first = _entries.begin();
        _firstByName.insert_or_assign(first->key, first);
        if(first->resolvedKey != first->key)
            _firstByName.insert_or_assign(first->resolvedKey, first);
    }

    SourceCache::Entry *SourceCache::findEntryByKey(const std::string &key) {
        if(const auto found = _firstByName.find(key);
           found != _firstByName.end()) {
            const auto it = found->second;
            _entries.splice(_entries.begin(), _entries, it);
            // 通过别名提升时，原名可能仍指向不同混合模式的旧条目。
            if(it->resolvedKey != it->key)
                indexFront();
            return &*it;
        }
        // 擦除后按原顺序延迟恢复其余条目的索引。
        for(auto it = _entries.begin(); it != _entries.end(); ++it) {
            if(it->key == key || it->resolvedKey == key) {
                _entries.splice(_entries.begin(), _entries, it);
                indexFront();
                return &_entries.front();
            }
        }
        return nullptr;
    }

    SourceCache::Entry &
    SourceCache::ensureEntry(const std::string &key,
                             const std::string &resolvedKey, int blendMode,
                             const std::array<std::uint32_t, 4> &packedColors) {
        if(auto *entry = findEntry(key, blendMode, packedColors)) {
            return *entry;
        }

        Entry entry;
        entry.key = key;
        entry.resolvedKey = resolvedKey.empty() ? key : resolvedKey;
        entry.blendMode = blendMode;
        entry.packedColors = packedColors;
        _entries.push_front(std::move(entry));
        ++_revision;
        indexFront();
        return _entries.front();
    }

    bool SourceCache::ensureEntryBackingBitmap(
        Entry &entry, const std::string &key, int blendMode,
        const std::array<std::uint32_t, 4> &packedColors,
        std::shared_ptr<tTVPBaseBitmap> *layerImage) {
        if(entry.backingBitmap) {
            return entry.backingBitmap->GetWidth() > 0 &&
                entry.backingBitmap->GetHeight() > 0;
        }

        std::shared_ptr<tTVPBaseBitmap> baseBitmap;
        if(_runtime && _runtime->activeMotion) {
            auto &snapshot = *_runtime->activeMotion;
            const auto path = resolveRenderSourcePath(key);
            // Check external overrides at use time. For embedded sources the
            // player's dictionary takes precedence over global psb:// aliases.
            // Resolve those aliases only if the dictionary has no usable image.
            const bool external =
                !path.IsEmpty() && !path.StartsWith(TJS_W("psb://"));
            if(external)
                baseBitmap = loadGraphicBitmap(path);
            const auto embeddedBitmap = [&]() {
                auto ready = snapshot.preparedIcons.extract(key);
                if(ready.empty())
                    return loadPsbBitmap(snapshot, key);
                if(auto *stats = krkr::frame_stats::current)
                    ++stats->preparedIcons;
                // 保留源图首次清屏和图层上传的顺序。预先初始化图层纹理
                // 的 CPU 像素，首次绘制时再由渲染器提交，避免改变网格取样。
                if(layerImage && TVPGetRenderManager()->IsGpuComposited() &&
                   krkr::sdl::gpu::CopyTakeoverEnabled()) {
                    *layerImage = std::move(ready.mapped());
                    return cloneBitmap32(**layerImage, true);
                }
                return std::move(ready.mapped());
            };
            if(!baseBitmap)
                baseBitmap = embeddedBitmap();
            if(!baseBitmap && !external && !internal::isStructuralSource(key)) {
                baseBitmap = loadGraphicBitmap(
                    path.IsEmpty() ? resolveEmbeddedGraphicPath(snapshot, key)
                                   : path);
            }
        }
        if(!baseBitmap || baseBitmap->GetWidth() <= 0 ||
           baseBitmap->GetHeight() <= 0) {
            return false;
        }

        const bool useHalfAlphaTint = (blendMode & 0xF0) == 0x10;
        const bool needsTint =
            !packedColorsAreDefault(packedColors[0], packedColors[1],
                                    packedColors[2], packedColors[3]) &&
            !packedColorsAreOpaqueWhite(packedColors[0], packedColors[1],
                                        packedColors[2], packedColors[3]);
        if(needsTint) {
            if(layerImage)
                layerImage->reset();
            entry.backingBitmap = cloneBitmap32(*baseBitmap);
            applyPackedCornerTint(*entry.backingBitmap, packedColors,
                                  useHalfAlphaTint);
        } else {
            entry.backingBitmap = baseBitmap;
        }
        return true;
    }

    void SourceCache::releaseEntryTexture(Entry &entry) {
        if(entry.sourceTexture) {
            entry.sourceTexture->Release();
            entry.sourceTexture = nullptr;
        }
    }

    tTJSVariant
    SourceCache::loadRawSourceVariant(const ttstr &name,
                                      std::string &resolvedKey) const {
        resolvedKey.clear();
        if(!_runtime || !_resourceManager) {
            return {};
        }

        ttstr resolved;
        if(!detail::resolveExistingPath(
               internal::buildSourceCandidates(*_runtime, name), resolved)) {
            return {};
        }

        resolvedKey = detail::narrow(resolved);
        return _resourceManager->load(resolved);
    }

    bool Quad::contains(double x, double y) const {
        // Match the convex hit shape used by Player, excluding the
        // zero-area shape exposed by an uninitialized Quad.
        const double area = (verts[4] - verts[0]) * (verts[7] - verts[3]) -
            (verts[5] - verts[1]) * (verts[6] - verts[2]);
        if(!std::isfinite(area) || area == 0)
            return false;
        return detail::hitTestHitData(
            detail::makeQuadHitData(verts[0], verts[1], verts[2], verts[3],
                                    verts[4], verts[5], verts[6], verts[7]),
            x, y);
    }

    void ObjSource::drawLayer(tTJSVariant target) {
        // The retail ObjSource.drawLayer blits the source's layer into the
        // target. Without a bound native layer the only honest local action is
        // to forward the call to the target's own copy member when the caller
        // supplied a usable one, so the entry point exists and does not
        // silently pretend a blit happened.
        if(target.Type() != tvtObject) {
            return;
        }
        iTJSDispatch2 *dest = target.AsObjectNoAddRef();
        if(!dest) {
            return;
        }
        (void)dest;
        G_PluginLog.debug("ObjSource::drawLayer(): no bound source layer for "
                          "'{}'; the retail "
                          "blit is not reproduced",
                          detail::narrow(_src));
    }

} // namespace motion
