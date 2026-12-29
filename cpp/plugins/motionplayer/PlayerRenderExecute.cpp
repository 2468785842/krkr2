// PlayerRenderExecute.cpp — render command build and execution
// Split from PlayerRender.cpp for maintainability.
//
#include "PlayerRenderInternal.h"
#include "Krkr2Profile.h"
#include "MotionGpuGeometry.h"
#include "PrivateMotionGLL.h"
#include "SourceCache.h"
#include "RenderItemCache.h"

using namespace motion::internal;
using namespace motion::internal::render_detail;

namespace motion {
    bool Player::buildRenderCommands(tjs_int canvasWidth, tjs_int canvasHeight,
                                     bool localGeometry) {
        KRKR2_ZONE("render.cmd.build");
        // Equivalent to sub_6D5164 @ 0x6D5178's `player+544` null gate —
        // the port has no explicit +544 mirror, so an absent runtime is
        // the canonical "no render list yet" signal.
        if(!_runtime) {
            return false;
        }

        _runtime->preparedRenderItemsTopLevel.clear();
        for(auto &entry : _runtime->preparedRenderItems) {
            // libkrkr2.so sub_6C4E28 works in-place on the render item list
            // built by sub_6C2334. It does not blanket-clear +20/+21 or
            // +216..228: item+19==0 leaves those fields untouched, and failed
            // intersections only write item+21=0. Local execution-only state
            // is reset here; native fields were restored in 0x6C2334 setup.
            entry.builtRect = { 0, 0, 0, 0 };
            entry.leafBuilt = false;
            entry.composedBuilt = false;
            entry.executedDirect = false;
            entry.gpuLocalMesh = false;

            RenderClipRect clipRect;
            const bool drawableGate = entry.drawFlag && !entry.rawFlag16;
            if(!entry.drawFlag) {
                // libkrkr2.so sub_6C4E28 only materializes item+21 and
                // item+216..228 for item+19 entries. Ordinary direct items are
                // clipped and submitted later by sub_6C7440 from item+184..212.
                // Because this branch skips the native writer entirely, keep
                // the restored +21/+216..228 values intact.
            } else if(!drawableGate ||
                      !computeRenderClipRect(entry, canvasWidth, canvasHeight,
                                             clipRect)) {
                entry.rawFlag21 = false;
            } else {
                entry.rawFlag21 = true;
                entry.clipRect = { clipRect.left, clipRect.top, clipRect.right,
                                   clipRect.bottom };
                entry.dirtyRect = entry.clipRect;

                if(localGeometry) {
                    entry.gpuLocalMesh = entry.gpuProjection.surface != nullptr;
                    detail::updateLocalGeometry(
                        entry,
                        static_cast<size_t>(
                            &entry - _runtime->preparedRenderItems.data()),
                        _runtime->sourceCacheNative
                            ? _runtime->sourceCacheNative->revision()
                            : 0,
                        detail::retainRenderItems());
                }
            }

            persistNativeRenderItemFieldLifetime(entry, localGeometry);
            if(entry.topLevelList) {
                _runtime->preparedRenderItemsTopLevel.push_back(&entry);
            }
        }

        const bool ok = !_runtime->preparedRenderItems.empty();
        return ok;
    }

    bool Player::executeLayerRenderCommands(iTJSDispatch2 *renderLayerObject,
                                            bool skipUpdate) {
        KRKR2_ZONE("render.cmd.execute");
        if(!renderLayerObject || !_runtime || !_runtime->activeMotion) {
            return false;
        }

        auto *renderLayer = resolveNativeLayer(renderLayerObject);
        if(!renderLayer) {
            renderLayer = resolvePrivateMotionGLLNative(renderLayerObject);
        }
        iTJSDispatch2 *scratchOwner = resolveMainWindowOwnerObject();
        iTJSDispatch2 *scratchParent = resolveMainWindowPrimaryLayerObject();
        if(scratchParent && !resolveNativeLayer(scratchParent)) {
            if(auto *resolved = tryResolveLayerDispatch(
                   tTJSVariant(scratchParent, scratchParent))) {
                scratchParent = resolved;
            }
        }
        if(!scratchParent) {
            scratchParent = renderLayerObject;
        }
        if(scratchParent && !resolveNativeLayer(scratchParent)) {
            scratchParent = renderLayerObject;
        }
        if(!renderLayer) {
            return false;
        }

        using PreparedRenderItem = detail::PlayerRuntime::PreparedRenderItem;

        tTJSVariant layerClassObject;
        if(!getLayerClassDispatchVariant(layerClassObject)) {
            return false;
        }

        struct ResolvedSourceObject {
            tTJSVariant object;
            iTJSDispatch2 *layerObject = nullptr;
            tTJSNI_BaseLayer *layer = nullptr;
            iTVPBaseBitmap *image = nullptr;
            tjs_int width = 0;
            tjs_int height = 0;
        };

        auto resolveSourceObject =
            [&](const PreparedRenderItem &item) -> ResolvedSourceObject {
            ResolvedSourceObject resolved;
            if(item.sourceKey.empty() || !_runtime->sourceCacheNative) {
                return resolved;
            }

            resolved.object =
                _runtime->sourceCacheNative->loadPreparedRenderSource(
                    item.sourceKey, item.srcRef, item.blendMode,
                    item.packedColors, scratchOwner, scratchParent);
            if(resolved.object.Type() != tvtObject ||
               !resolved.object.AsObjectNoAddRef()) {
                return resolved;
            }

            resolved.layerObject = resolved.object.AsObjectNoAddRef();
            resolved.layer = resolveNativeLayer(resolved.layerObject);
            resolved.image =
                resolved.layer ? resolved.layer->GetMainImage() : nullptr;
            if(resolved.image) {
                resolved.width =
                    static_cast<tjs_int>(resolved.image->GetWidth());
                resolved.height =
                    static_cast<tjs_int>(resolved.image->GetHeight());
            }

            return resolved;
        };

        const int playerStencilType = _maskMode;
        auto ensureLeafItemLayer =
            [&](PreparedRenderItem &item) -> iTJSDispatch2 * {
            const tjs_int stateLayerId = item.layerId;
            if(stateLayerId == 0) {
                return ensureReusableLayerObject(
                    item.leafLayer, scratchOwner, scratchParent,
                    static_cast<tTVPLayerType>(ltAlpha), false);
            }

            auto &state = _runtime->renderLayerStates[stateLayerId];
            if(!state.initialized) {
                state.layerId = stateLayerId;
                state.absolute = _runtime->nextLayerAbsolute++;
                state.hitThreshold = 256;
                state.initialized = true;
                if(item.nodeIndex >= 0 &&
                   item.nodeIndex < static_cast<int>(_runtime->nodes.size())) {
                    const auto &node = _runtime->nodes[item.nodeIndex];
                    state.layerGetter =
                        getLayerGetter(detail::widen(node.layerName));
                }
            }

            auto *layerObject = ensureReusableLayerObject(
                state.layerObject, scratchOwner, scratchParent,
                static_cast<tTVPLayerType>(ltAlpha), false);
            if(!layerObject) {
                return nullptr;
            }
            item.rawFlag20 = true;
            persistNativeRenderItemFieldLifetime(item);

            setObjectIntProperty(layerObject, TJS_W("absolute"),
                                 state.absolute);
            setObjectIntProperty(layerObject, TJS_W("hitThreshold"),
                                 state.hitThreshold);

            state.clipRect = { static_cast<float>(item.clipRect[0]),
                               static_cast<float>(item.clipRect[1]),
                               static_cast<float>(item.clipRect[2]),
                               static_cast<float>(item.clipRect[3]) };
            state.worldRect = { item.corners[0], item.corners[1],
                                item.corners[4], item.corners[5] };
            state.localRect = { item.localCorners[0], item.localCorners[1],
                                item.localCorners[4], item.localCorners[5] };
            state.packedColors = item.packedColors;
            state.isDirty = true;

            item.leafLayer = state.layerObject;
            return layerObject;
        };
        auto ensureComposedItemLayer =
            [&](PreparedRenderItem &item) -> iTJSDispatch2 * {
            return ensureReusableLayerObject(
                item.composedLayer, scratchOwner, scratchParent,
                static_cast<tTVPLayerType>(ltAlpha), false);
        };
        auto renderItemSourceToLayer =
            [&](PreparedRenderItem &item, iTJSDispatch2 *targetLayerObject,
                tTJSNI_BaseLayer *targetLayer, iTVPBaseBitmap *srcImage,
                const tTVPRect &sourceRect) -> bool {
            if(!targetLayerObject || !targetLayer) {
                return false;
            }
            const int clipWidth = item.clipRect[2] - item.clipRect[0];
            const int clipHeight = item.clipRect[3] - item.clipRect[1];
            if(clipWidth <= 0 || clipHeight <= 0) {
                return false;
            }
            if(!prepareLayerForRender(targetLayerObject, clipWidth, clipHeight,
                                      0x00000000)) {
                return false;
            }
            if(!srcImage || srcImage->GetWidth() <= 0 ||
               srcImage->GetHeight() <= 0) {
                return true;
            }
            if(item.meshType == 0) {
                const auto localPts =
                    buildAffineTrianglePoints(item.localCorners, 0.0f, 0.0f);
                if(!gpu::AffineCopy(
                       *targetLayer, *srcImage, localPts.data(), sourceRect,
                       motionStretchType() != stNearest, _clearEnabled))
                    targetLayer->AffineCopy(localPts.data(), srcImage,
                                            sourceRect, motionStretchType(),
                                            _clearEnabled);
            } else {
                if(item.localMeshPoints.empty() || item.meshDivX < 2 ||
                   item.meshDivY < 2) {
                    return false;
                }
                auto localMeshPoints =
                    buildMeshPoints(item.localMeshPoints, 0.0f, 0.0f);
                static const krkr::mesh::Projection directGrid{};
                krkr::mesh::DrawScope meshScope(
                    localMeshPoints.data(),
                    item.gpuLocalMesh ? item.gpuProjection : directGrid,
                    item.clipRect[0], item.clipRect[1]);
                // PlayerUpdateGeometry 已细分 Bezier 曲面，类型 1/2
                // 都按网格拷贝。
                if(item.meshType != 1 && item.meshType != 2)
                    return false;
                if(!gpu::MeshCopy(*targetLayer, *srcImage, localMeshPoints,
                                  item.meshDivX, item.meshDivY, sourceRect,
                                  motionStretchType() != stNearest,
                                  _clearEnabled)) {
                    targetLayer->MeshCopy(localMeshPoints.data(), item.meshDivX,
                                          item.meshDivY, srcImage, sourceRect,
                                          motionStretchType(), _clearEnabled);
                }
            }
            return true;
        };
        auto chooseItemOutputLayerObject =
            [&](PreparedRenderItem &item) -> iTJSDispatch2 * {
            const bool preferLeafLayer = (item.stencilComposite & 4) == 0;
            if(!preferLeafLayer && item.composedLayer.Type() == tvtObject) {
                return item.composedLayer.AsObjectNoAddRef();
            }
            if(item.leafLayer.Type() == tvtObject) {
                return item.leafLayer.AsObjectNoAddRef();
            }
            if(item.composedLayer.Type() == tvtObject) {
                return item.composedLayer.AsObjectNoAddRef();
            }
            return nullptr;
        };
        auto computeTargetLayerClip = [&](const PreparedRenderItem &item,
                                          RenderClipRect &outRect,
                                          bool &hasViewportClip) -> bool {
            hasViewportClip = false;
            if(item.hasViewport && item.viewport[2] >= item.viewport[0] &&
               item.viewport[3] >= item.viewport[1]) {
                const float clipLeft =
                    std::max(item.paintBox[0], floorf(item.viewport[0]));
                const float clipTop =
                    std::max(item.paintBox[1], floorf(item.viewport[1]));
                const float clipRight =
                    std::min(item.paintBox[2], ceilf(item.viewport[2]));
                const float clipBottom =
                    std::min(item.paintBox[3], ceilf(item.viewport[3]));
                if(clipLeft > clipRight || clipTop > clipBottom) {
                    return false;
                }

                const int left = static_cast<int>(clipLeft);
                const int top = static_cast<int>(clipTop);
                const int width = static_cast<int>(clipRight - clipLeft);
                const int height = static_cast<int>(clipBottom - clipTop);
                outRect = {
                    left,
                    top,
                    left + width,
                    top + height,
                };
                hasViewportClip = true;
                return true;
            }

            outRect = {
                0,
                0,
                renderLayer ? static_cast<int>(renderLayer->GetWidth()) : 0,
                renderLayer ? static_cast<int>(renderLayer->GetHeight()) : 0,
            };
            return true;
        };
        auto applyTargetLayerClip =
            [&](const PreparedRenderItem &item) -> bool {
            RenderClipRect outRect;
            bool hasViewportClip = false;
            if(!computeTargetLayerClip(item, outRect, hasViewportClip)) {
                return false;
            }

            // libkrkr2.so Player_renderToCanvas_guess @ 0x6C77C4..0x6C78DC:
            // set target Layer clip before both direct and composed output. The
            // later operateAffine call still receives the full source rect.
            if(hasViewportClip) {
                renderLayer->SetClip(outRect.left, outRect.top,
                                     outRect.right - outRect.left,
                                     outRect.bottom - outRect.top);
            } else {
                renderLayer->ResetClip();
            }

            return true;
        };

        // Only top-level, childless items can take the direct path.
        ResolvedSourceObject directSource;
        auto buildItemOutput = [&](auto &&self,
                                   PreparedRenderItem *itemPtr) -> bool {
            if(!itemPtr) {
                return false;
            }
            auto &item = *itemPtr;
            if(item.executedDirect || item.leafBuilt || item.composedBuilt) {
                return true;
            }
            const bool hasChildren = !item.childItems.empty();
            const bool useDirectRenderPath =
                shouldUseDirectRenderPath(item, _clearEnabled) &&
                !hasChildren && item.parentItem == nullptr && !item.skipFlag0 &&
                !item.rawFlag16 && !(_preview && item.skipFlag1) &&
                item.opacity > 0;

            const int clipWidth = item.clipRect[2] - item.clipRect[0];
            const int clipHeight = item.clipRect[3] - item.clipRect[1];
            if(!useDirectRenderPath) {
                if(item.rawFlag21 && (clipWidth <= 0 || clipHeight <= 0)) {
                    return false;
                }
                if(!item.rawFlag21) {
                    return false;
                }
            }

            auto source = resolveSourceObject(item);
            const bool hasSourceBitmap =
                source.image && source.width > 0 && source.height > 0;
            if(!hasSourceBitmap && item.childItems.empty()) {
                return false;
            }

            const tTVPRect sourceRect(0, 0, hasSourceBitmap ? source.width : 0,
                                      hasSourceBitmap ? source.height : 0);

            if(useDirectRenderPath) {
                RenderClipRect directTargetRect;
                bool hasViewportClip = false;
                if(!computeTargetLayerClip(item, directTargetRect,
                                           hasViewportClip)) {
                    return false;
                }
                directSource = std::move(source);
                item.executedDirect = true;
                item.builtRect = {
                    directTargetRect.left,
                    directTargetRect.top,
                    directTargetRect.right,
                    directTargetRect.bottom,
                };
                return true;
            }
            if(!item.rawFlag21) {
                return false;
            }

            iTJSDispatch2 *leafLayerObject = ensureLeafItemLayer(item);
            auto *leafLayer = resolveNativeLayer(leafLayerObject);
            if(!leafLayerObject || !leafLayer) {
                return false;
            }

            if(!renderItemSourceToLayer(item, leafLayerObject, leafLayer,
                                        source.image, sourceRect)) {
                return false;
            }
            item.leafBuilt = true;
            item.builtRect = item.clipRect;

            bool hasBuiltChildren = false;
            for(auto *childItem : item.childItems) {
                hasBuiltChildren = self(self, childItem) || hasBuiltChildren;
            }

            if(!hasBuiltChildren) {
                return true;
            }

            iTJSDispatch2 *composedLayerObject = ensureComposedItemLayer(item);
            auto *composedLayer = resolveNativeLayer(composedLayerObject);
            if(!composedLayerObject || !composedLayer) {
                return false;
            }

            if(!prepareLayerForRender(composedLayerObject, clipWidth,
                                      clipHeight, 0x00000000)) {
                return false;
            }
            if(item.leafBuilt) {
                const auto localRect = localRectFromItem(item);
                composedLayer->CopyRect(0, 0, leafLayer->GetMainImage(),
                                        nullptr, localRect);
            }

            for(auto *childPtr : item.childItems) {
                if(!childPtr) {
                    continue;
                }
                auto &child = *childPtr;
                if(!child.rawFlag21 || child.rawFlag16) {
                    continue;
                }
                if((item.stencilComposite & 4) != 0) {
                    auto *childMaskLayerObject =
                        child.leafLayer.Type() == tvtObject
                        ? child.leafLayer.AsObjectNoAddRef()
                        : nullptr;
                    if(!childMaskLayerObject) {
                        continue;
                    }
                    const int childWidth =
                        child.builtRect[2] - child.builtRect[0];
                    const int childHeight =
                        child.builtRect[3] - child.builtRect[1];
                    if(childWidth <= 0 || childHeight <= 0) {
                        continue;
                    }
                    applyMotionAlphaMask(composedLayerObject,
                                         child.builtRect[0] - item.clipRect[0],
                                         child.builtRect[1] - item.clipRect[1],
                                         childMaskLayerObject, 0, 0, childWidth,
                                         childHeight, 64, playerStencilType,
                                         item.stencilComposite);
                    continue;
                }

                auto *childOutputLayerObject =
                    chooseItemOutputLayerObject(child);
                auto *childOutputLayer =
                    resolveNativeLayer(childOutputLayerObject);
                if(!childOutputLayerObject || !childOutputLayer) {
                    continue;
                }
                const auto childLocalRect = localRectFromItem(child);
                const auto childBlendMode =
                    resolveBlendOperationMode(child.blendMode);
                const auto childOpacity =
                    static_cast<tjs_int>(std::clamp(child.opacity, 0, 255));
                if(childOpacity <= 0) {
                    continue;
                }
                auto *childImage = childOutputLayer->GetMainImage();
                const auto x = child.builtRect[0] - item.clipRect[0];
                const auto y = child.builtRect[1] - item.clipRect[1];
                if(!childImage ||
                   !gpu::OperateRect(*composedLayer, x, y, *childImage,
                                     childLocalRect, childBlendMode,
                                     childOpacity))
                    composedLayer->OperateRect(x, y, childImage, childLocalRect,
                                               childBlendMode, childOpacity);
            }

            item.composedBuilt = true;
            return true;
        };

        struct ClipScope {
            tTJSNI_BaseLayer *layer;
            ~ClipScope() { layer->ResetClip(); }
        } resetClip{ renderLayer };
        for(auto *itemPtr : _runtime->preparedRenderItemsTopLevel) {
            if(!itemPtr) {
                continue;
            }
            auto &item = *itemPtr;

            const auto blendMode = resolveBlendOperationMode(item.blendMode);
            const auto opa =
                static_cast<tjs_int>(std::clamp(item.opacity, 0, 255));
            if(opa <= 0) {
                continue;
            }

            // libkrkr2.so 0x6C7440 reads item+17/item+16 first, then updates
            // target Layer clip, and only then applies the preview item+18
            // gate.
            if(item.skipFlag0) {
                continue;
            }
            if(item.rawFlag16) {
                continue;
            }
            if(!applyTargetLayerClip(item)) {
                continue;
            }
            if(_preview && item.skipFlag1) {
                continue;
            }
            // An auxiliary stencil group has no top-level output of its own.
            if(item.parentItem && !item.parentItem->groupList) {
                continue;
            }
            if(!buildItemOutput(buildItemOutput, &item)) {
                continue;
            }

            try {
                if(item.executedDirect) {
                    const auto &source = directSource;
                    if(!source.image || source.width <= 0 ||
                       source.height <= 0) {
                        continue;
                    }
                    const tTVPRect sourceRect(0, 0, source.width,
                                              source.height);
                    if(item.meshType == 0) {
                        if(!source.layerObject || !source.layer) {
                            continue;
                        }
                        const auto worldPts = buildAffineTrianglePoints(
                            item.corners, -0.5f, -0.5f);
                        const tjs_error operateResult = callLayerOperateAffine(
                            layerClassObject, renderLayerObject,
                            worldPts.data(), source.object, sourceRect,
                            blendMode, opa, motionStretchType());
                        if(TJS_FAILED(operateResult)) {
                            continue;
                        }
                    } else {
                        if(item.worldPoints().empty() || item.meshDivX < 2 ||
                           item.meshDivY < 2) {
                            continue;
                        }
                        auto worldMeshPoints =
                            buildMeshPoints(item.worldPoints(), -0.5f, -0.5f);
                        if(item.meshType != 1 && item.meshType != 2)
                            continue;
                        if(_clearEnabled ||
                           !gpu::OperateMesh(
                               *renderLayer, *source.image, worldMeshPoints,
                               item.meshDivX, item.meshDivY, sourceRect,
                               blendMode, opa,
                               motionStretchType() != stNearest)) {
                            renderLayer->OperateMesh(
                                worldMeshPoints.data(), item.meshDivX,
                                item.meshDivY, source.image, sourceRect,
                                blendMode, opa, motionStretchType(),
                                _clearEnabled);
                        }
                    }
                    continue;
                }

                auto *outputLayerObject = chooseItemOutputLayerObject(item);
                auto *outputLayer = resolveNativeLayer(outputLayerObject);
                if(!outputLayerObject || !outputLayer) {
                    continue;
                }

                const auto localRect = localRectFromItem(item);
                auto *output = outputLayer->GetMainImage();
                if(!output ||
                   !gpu::OperateRect(*renderLayer, item.clipRect[0],
                                     item.clipRect[1], *output, localRect,
                                     blendMode, opa))
                    renderLayer->OperateRect(item.clipRect[0], item.clipRect[1],
                                             output, localRect, blendMode, opa);
            } catch(const eTJS &) {
            } catch(...) {
            }
        }

        // libkrkr2.so Player_renderToCanvas_guess @ 0x6C8FCC resets the target
        // Layer clip once the top-level render-item walk is complete.
        if(!skipUpdate) {
            renderLayer->Update(false);
        }
        return true;
    }

} // namespace motion
