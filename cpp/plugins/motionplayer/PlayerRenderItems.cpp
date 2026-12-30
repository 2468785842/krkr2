// PlayerRenderItems.cpp — calcBounds and prepared render-item build
// Split from PlayerUpdateLayers.cpp for maintainability.
//
#include "PlayerInternal.h"
#include "CharacterProjection.h"
#include "RenderItemCache.h"
#include "SourceCache.h"
#include "EnvSwitch.h"
#include "Krkr2Profile.h"
#include <limits>
#include <numeric>

using namespace motion::internal;

namespace {
    constexpr size_t separateItemLists = std::numeric_limits<size_t>::max();

    // Detect parent/child Player cycles while merging nested motion render
    // lists.
    thread_local std::unordered_set<motion::Player *>
        gActivePrepareRenderPlayers;

    class PrepareRenderPlayerScope {
    public:
        PrepareRenderPlayerScope() = default;
        PrepareRenderPlayerScope(PrepareRenderPlayerScope &&other) noexcept :
            _player(other._player), _active(other._active) {
            other._active = false;
        }
        bool enter(motion::Player *player) {
            _player = player;
            _active = gActivePrepareRenderPlayers.insert(player).second;
            return _active;
        }
        ~PrepareRenderPlayerScope() {
            if(_player && _active) {
                gActivePrepareRenderPlayers.erase(_player);
            }
        }
        PrepareRenderPlayerScope(const PrepareRenderPlayerScope &) = delete;
        PrepareRenderPlayerScope &
        operator=(const PrepareRenderPlayerScope &) = delete;

    private:
        motion::Player *_player = nullptr;
        bool _active = false;
    };

    inline std::array<std::uint32_t, 4>
    copyPackedColorsFromBytes(const uint8_t (&colorBytes)[16]) {
        std::array<std::uint32_t, 4> packedColors{};
        std::memcpy(packedColors.data(), colorBytes,
                    sizeof(std::uint32_t) * packedColors.size());
        return packedColors;
    }

} // anonymous namespace

namespace motion {

    void Player::calcBounds() {
        // Bounds merging used to recurse through child Players. This is the
        // same post-order walk with explicit frames; each frame keeps the
        // original active-scope entry until the child completes.
        struct BoundsFrame {
            Player *player = nullptr;
            std::unique_ptr<krkr::frame_stats::MotionCallGuard> guard;
            bool haveBounds = false;
            PrepareRenderPlayerScope scope;
            size_t cursor = 1;
            bool insideParticle = false;
            int particleIndex = 0;
        };

        auto mergeBounds = [](BoundsFrame &frame, double minX, double minY,
                              double maxX, double maxY) {
            Player &player = *frame.player;
            if(minX > maxX || minY > maxY) {
                return;
            }
            if(!frame.haveBounds) {
                player._boundsMinX = minX;
                player._boundsMinY = minY;
                player._boundsMaxX = maxX;
                player._boundsMaxY = maxY;
                frame.haveBounds = true;
                return;
            }
            if(minX < player._boundsMinX)
                player._boundsMinX = minX;
            if(minY < player._boundsMinY)
                player._boundsMinY = minY;
            if(maxX > player._boundsMaxX)
                player._boundsMaxX = maxX;
            if(maxY > player._boundsMaxY)
                player._boundsMaxY = maxY;
        };

        std::vector<BoundsFrame> stack;
        const auto enterPlayer = [&](Player *player) -> bool {
            BoundsFrame frame;
            frame.player = player;
            frame.guard = std::make_unique<krkr::frame_stats::MotionCallGuard>(
                krkr::frame_stats::MotionCallKind::CalcBounds, player);
            // Equivalent to sub_6D5164 @ 0x6D5178's `player+544` null gate —
            // without a loaded motion there is no render list to measure.
            if(!player->_runtime || !player->_runtime->activeMotion) {
                player->_boundsMinX = 0.0;
                player->_boundsMinY = 0.0;
                player->_boundsMaxX = 0.0;
                player->_boundsMaxY = 0.0;
                return false;
            }
            if(!frame.scope.enter(player)) {
                return false;
            }

            player->_boundsMinX = 1e308;
            player->_boundsMinY = 1e308;
            player->_boundsMaxX = -1e308;
            player->_boundsMaxY = -1e308;

            for(auto &node : player->_runtime->nodes) {
                node.bounds[0] = 1.0f;
                node.bounds[1] = 1.0f;
                node.bounds[2] = -1.0f;
                node.bounds[3] = -1.0f;

                // Aligned to Player_calcBounds @ 0x6C40B0 (libkrkr2.so):
                //   v30 = 1 << nodeType
                //   v31 = completionType ? 0x1449 : 0x1441
                //   if ((v31 & v30) == 0 || !*(BYTE*)(node+200)) skip
                // The actual native gate is the Path A nodeType mask PLUS
                // renderTreeFlag200 (node+0xC8) — NOT drawFlag (Path B) and
                // NOT drawnThisFrame (node+1944, set by sub_6C2334 but not
                // read here). Port's previous drawFlag/drawnThisFrame reads
                // were both proxies; this is the authoritative gate.
                //
                // NOTE: libkrkr2's calcBounds also has (a) a slot-done byte
                // gate at node+536*slot+344 and (b) recursive handling for
                // nodeType=3 sub-players (0x6C4048) and nodeType=4 particles
                // (0x6C3F08). Port's simplified structure doesn't model those
                // yet; hasSource is the current placeholder for "this node
                // has its own geometry to contribute to the bbox".
                const int visBitmaskCalc =
                    player->_completionType ? 0x1449 : 0x1441;
                if(((1 << node.nodeType) & visBitmaskCalc) == 0 ||
                   !node.renderTreeFlag200) {
                    continue;
                }
                if(!node.hasSource) {
                    continue;
                }

                bool haveNodeBounds = false;
                double minX = 0.0;
                double minY = 0.0;
                double maxX = 0.0;
                double maxY = 0.0;
                auto extendPoint = [&](double x, double y) {
                    if(!haveNodeBounds) {
                        minX = maxX = x;
                        minY = maxY = y;
                        haveNodeBounds = true;
                        return;
                    }
                    if(x < minX)
                        minX = x;
                    if(y < minY)
                        minY = y;
                    if(x > maxX)
                        maxX = x;
                    if(y > maxY)
                        maxY = y;
                };

                if(!node.meshControlPoints.empty()) {
                    for(size_t pi = 0; pi + 1 < node.meshControlPoints.size();
                        pi += 2) {
                        extendPoint(node.meshControlPoints[pi],
                                    node.meshControlPoints[pi + 1]);
                    }
                } else if(node.clipW > 0.0 || node.clipH > 0.0) {
                    for(int ci = 0; ci < 4; ++ci) {
                        extendPoint(node.vertices[ci * 2],
                                    node.vertices[ci * 2 + 1]);
                    }
                } else {
                    extendPoint(node.vertexPosX, node.vertexPosY);
                }

                if(!haveNodeBounds) {
                    continue;
                }

                const std::array<float, 4> expectedBounds = {
                    static_cast<float>(std::floor(minX)),
                    static_cast<float>(std::floor(minY)),
                    static_cast<float>(std::ceil(maxX)),
                    static_cast<float>(std::ceil(maxY))
                };
                node.bounds[0] = expectedBounds[0];
                node.bounds[1] = expectedBounds[1];
                node.bounds[2] = expectedBounds[2];
                node.bounds[3] = expectedBounds[3];
                mergeBounds(frame, node.bounds[0], node.bounds[1],
                            node.bounds[2], node.bounds[3]);
            }

            frame.cursor = 1;
            if(detail::isEmoteLikeMotion(*player->_runtime)) {
                frame.cursor = player->_runtime->nodes.size();
            }
            stack.push_back(std::move(frame));
            return true;
        };

        if(!enterPlayer(this)) {
            return;
        }
        while(!stack.empty()) {
            bool pushedChild = false;
            {
                BoundsFrame &frame = stack.back();
                Player &player = *frame.player;
                auto &nodes = player._runtime->nodes;
                while(!pushedChild) {
                    if(frame.insideParticle) {
                        auto &node = nodes[frame.cursor];
                        const int particleCount = node.getParticleCount();
                        if(frame.particleIndex >= particleCount) {
                            frame.insideParticle = false;
                            frame.particleIndex = 0;
                            ++frame.cursor;
                            continue;
                        }
                        auto *child =
                            node.getParticleChild(frame.particleIndex++);
                        if(!child) {
                            continue;
                        }
                        if(enterPlayer(child)) {
                            pushedChild = true;
                        } else {
                            mergeBounds(frame, child->_boundsMinX,
                                        child->_boundsMinY, child->_boundsMaxX,
                                        child->_boundsMaxY);
                        }
                        continue;
                    }
                    if(frame.cursor >= nodes.size()) {
                        break;
                    }
                    auto &node = nodes[frame.cursor];
                    if(node.nodeType == 3) {
                        frame.cursor += 1;
                        if(auto *child = node.getChildPlayer()) {
                            if(gActivePrepareRenderPlayers.count(child) != 0) {
                                continue;
                            }
                            if(enterPlayer(child)) {
                                pushedChild = true;
                            } else {
                                mergeBounds(frame, child->_boundsMinX,
                                            child->_boundsMinY,
                                            child->_boundsMaxX,
                                            child->_boundsMaxY);
                            }
                        }
                    } else if(node.nodeType == 4) {
                        if(node.getParticleCount() == 0) {
                            ++frame.cursor;
                        } else {
                            frame.insideParticle = true;
                            frame.particleIndex = 0;
                        }
                    } else {
                        ++frame.cursor;
                    }
                }
            }
            if(pushedChild) {
                continue;
            }
            // Frame complete: apply the same zero fallback, release the
            // cycle scope, then merge the child's bounds into its parent.
            BoundsFrame &finished = stack.back();
            Player *completed = finished.player;
            if(!finished.haveBounds) {
                completed->_boundsMinX = 0.0;
                completed->_boundsMinY = 0.0;
                completed->_boundsMaxX = 0.0;
                completed->_boundsMaxY = 0.0;
            }
            stack.pop_back();
            if(!stack.empty()) {
                mergeBounds(stack.back(), completed->_boundsMinX,
                            completed->_boundsMinY, completed->_boundsMaxX,
                            completed->_boundsMaxY);
            }
        }
    }

    Player *
    Player::continueAppendPreparedRenderItems(detail::PlayerRuntime *pool,
                                              size_t subtreeBegin) {
        auto &state = _runtime->renderPrepareState;
        if(state.finished) {
            return nullptr;
        }
        if(!state.initialized) {
            state = {};
            if(!_runtime->activeMotion) {
                state.finished = true;
                return nullptr;
            }
            // Aligned to sub_6C2334 top: clear every node's drawnThisFrame
            // (node+1944) before rebuilding mainList, so downstream consumers
            // like calcBounds see only nodes that entered this frame's list.
            for(auto &node : _runtime->nodes) {
                node.drawnThisFrame = false;
            }
            state.initialized = true;
        }

        const bool separate = subtreeBegin == separateItemLists;
        auto &entries = separate ? _runtime->preparedRenderItems
                                 : pool->preparedRenderItems;
        const size_t firstItem = separate ? 0 : subtreeBegin;
        auto &nodes = _runtime->nodes;
        bool emoteLikePrepare = detail::isEmoteLikeMotion(*_runtime);
        const bool inheritedFlag18 = _renderItemInheritedFlag18;
        // 与 updateLayersPhase3_Visibility 一致：emote 须含 nodeType
        // 11（icon/口型）。
        const int bitmask = emoteLikePrepare ? 6153 : 6145;
        const auto &dam = _runtime->drawAffineMatrix;
        auto &requiredGroupNodeIndices = state.requiredGroupNodeIndices;
        const auto isLocalPreparedItem =
            [runtime = _runtime.get()](
                const detail::PlayerRuntime::PreparedRenderItem &entry)
            -> bool {
            return entry.nativeLifetimeOwner == nullptr ||
                entry.nativeLifetimeOwner == runtime;
        };
        const auto tryGetLocalNode =
            [&nodes](int nodeIndex) -> const detail::MotionNode * {
            if(nodeIndex < 0 ||
               static_cast<size_t>(nodeIndex) >= nodes.size()) {
                return nullptr;
            }
            return &nodes[static_cast<size_t>(nodeIndex)];
        };
        auto climbVisibleAncestorChain = [&](int startNodeIndex, auto &&visit) {
            int ancestorIndex = startNodeIndex;
            for(int guard = 0; ancestorIndex >= 0 && guard < 256; ++guard) {
                const detail::MotionNode *ancestorNode =
                    tryGetLocalNode(ancestorIndex);
                if(!ancestorNode) {
                    break;
                }
                visit(ancestorIndex, *ancestorNode);
                const int nextIndex = ancestorNode->visibleAncestorIndex;
                if(nextIndex == ancestorIndex) {
                    break;
                }
                ancestorIndex = nextIndex;
            }
        };
        auto transformPoint = [&](float x, float y) -> tTVPPointD {
            return { dam[0] * static_cast<double>(x) +
                         dam[2] * static_cast<double>(y) + dam[4],
                     dam[1] * static_cast<double>(x) +
                         dam[3] * static_cast<double>(y) + dam[5] };
        };
        constexpr std::array<float, 4> kInvalidPreparedPaintBox = { 1.0f, 1.0f,
                                                                    -1.0f,
                                                                    -1.0f };
        auto restoreNativeFieldLifetime =
            [&](detail::PlayerRuntime::PreparedRenderItem &entry) {
                entry.nativeLifetimeOwner = _runtime.get();
                entry.nativeOwner = _runtime;
                entry.nativeLifetimeKey = entry.nodeIndex;
                const auto it =
                    _runtime->renderItemNativeFieldLifetimeByNode.find(
                        entry.nativeLifetimeKey);
                if(it == _runtime->renderItemNativeFieldLifetimeByNode.end()) {
                    entry.previous.valid = false;
                    entry.localCorners = {};
                    entry.localMeshPoints.clear();
                    return;
                }
                entry.rawFlag20 = it->second.rawFlag20;
                entry.rawFlag21 = it->second.rawFlag21;
                entry.clipRect = it->second.clipRect;
                entry.dirtyRect = it->second.dirtyRect;
                if(const auto &pending = it->second.deferredMesh) {
                    entry.previous.valid = false;
                    if(!entry.drawFlag && entry.rawFlag21) {
                        entry.localCorners = it->second.localCorners;
                        entry.localMeshPoints.resize(pending->size());
                        for(size_t i = 0; i + 1 < pending->size(); i += 2) {
                            entry.localMeshPoints[i] =
                                (*pending)[i] - 0.5f - entry.clipRect[0];
                            entry.localMeshPoints[i + 1] =
                                (*pending)[i + 1] - 0.5f - entry.clipRect[1];
                        }
                    }
                    return;
                }
                if(!entry.previous.valid ||
                   entry.localCorners != it->second.localCorners ||
                   entry.localMeshPoints != it->second.localMeshPoints) {
                    entry.previous.valid = false;
                    entry.localCorners = it->second.localCorners;
                    entry.localMeshPoints = it->second.localMeshPoints;
                }
            };
        auto updatePaintBox =
            [](detail::PlayerRuntime::PreparedRenderItem &entry, double x,
               double y, bool firstPoint) {
                const float fx = static_cast<float>(x);
                const float fy = static_cast<float>(y);
                if(firstPoint) {
                    entry.paintBox = { fx, fy, fx, fy };
                    return;
                }
                if(fx < entry.paintBox[0])
                    entry.paintBox[0] = fx;
                if(fy < entry.paintBox[1])
                    entry.paintBox[1] = fy;
                if(fx > entry.paintBox[2])
                    entry.paintBox[2] = fx;
                if(fy > entry.paintBox[3])
                    entry.paintBox[3] = fy;
            };

        if(!state.firstPassDone) {
            for(size_t i = 0; i < nodes.size(); ++i) {
                auto &node = _runtime->nodes[i];
                if(!node.accumulated.active)
                    continue;
                if(!node.forceVisible &&
                   (((1 << node.nodeType) & bitmask) == 0)) {
                    continue;
                }
                if(!node.hasSource || node.interpolatedCache.src.empty())
                    continue;

                // libkrkr2.so sub_6C2334 (0x6C2334):
                // leaf items always take node+1952->1904 as their parent item
                // pointer, allocating that synthetic ancestor item on demand
                // even when the ancestor itself has no source-backed render
                // item.
                if(node.visibleAncestorIndex >= 0 &&
                   node.visibleAncestorIndex != node.index &&
                   tryGetLocalNode(node.visibleAncestorIndex) != nullptr) {
                    requiredGroupNodeIndices.insert(node.visibleAncestorIndex);
                }

                if(const detail::MotionNode *ancestorNode =
                       tryGetLocalNode(node.visibleAncestorIndex)) {
                    climbVisibleAncestorChain(
                        ancestorNode->visibleAncestorIndex,
                        [&](int ancestorIndex,
                            const detail::MotionNode &ancestor) {
                            const bool isSpecialCompositeParent =
                                ancestor.nodeType == 12 &&
                                (ancestor.stencilType & 4) != 0;
                            if(isSpecialCompositeParent) {
                                requiredGroupNodeIndices.insert(ancestorIndex);
                            }
                        });
                }
            }


            state.firstPassDone = true;
        }

        auto requestChildPrepare = [&](Player *child, bool nodePriorDraw,
                                       size_t nodeIndex) -> Player * {
            if(!child || !child->_runtime) {
                return nullptr;
            }
            if(gActivePrepareRenderPlayers.count(child) != 0) {
                G_PluginLog.warn("prepareRenderItems: skip cyclic child Player "
                                 "motion={}",
                                 child->_runtime->activeMotion
                                     ? child->_runtime->activeMotion->path
                                     : std::string("<none>"));
                return nullptr;
            }
            state.childInherited = _renderItemInheritedFlag18 || nodePriorDraw;
            state.pendingChild = child;
            state.pendingNodeIndex = nodeIndex;
            state.awaitingChild = true;
            return child;
        };

        if(state.awaitingChild) {
            Player *child = state.pendingChild;
            state.awaitingChild = false;
            state.pendingChild = nullptr;
            if(separate && child && child->_runtime) {
                auto &childEntries = child->_runtime->preparedRenderItems;
                if(!childEntries.empty()) {
                    const auto &parentNode = nodes[state.pendingNodeIndex];
                    entries.insert(
                        entries.end(),
                        std::make_move_iterator(childEntries.begin()),
                        std::make_move_iterator(childEntries.end()));
                    if(auto *agg = detail::motionDebugAggregate()) {
                        const auto &childAcc = child->_runtime->nodes.empty()
                            ? detail::MotionNode::AccumulatedState{}
                            : child->_runtime->nodes[0].accumulated;
                        const auto &first = childEntries.front();
                        agg->note(
                            "merge " +
                                parentNode.interpolatedCache.src.substr(0, 40),
                            fmt::format(
                                "nodePos=({:.1f},{:.1f}) "
                                "nodeM=[{:.3f},{:.3f},{:.3f},{:.3f}] "
                                "childRootPos=({:.1f},{:.1f}) n={} "
                                "firstBox=[{:.1f},{:.1f},{:.1f},{:.1f}] "
                                "firstSrc={}",
                                parentNode.accumulated.posX,
                                parentNode.accumulated.posY,
                                parentNode.accumulated.m11,
                                parentNode.accumulated.m12,
                                parentNode.accumulated.m21,
                                parentNode.accumulated.m22, childAcc.posX,
                                childAcc.posY,
                                static_cast<int>(childEntries.size()),
                                first.paintBox[0], first.paintBox[1],
                                first.paintBox[2], first.paintBox[3],
                                first.sourceKey.substr(0, 40)));
                    }
                    childEntries.clear();
                }
            }
        }

        auto buildOwnEntry = [&](size_t i) -> void {
            const auto &node = nodes[i];
            // blank/layout/shape/motion 是结构源，不是可绘制 icon：sdl3
            // checkDrawStatus 对它们 isIcon=false，draw() 直接跳过。若当图片
            // 源处理，meshTransform 变形驱动节点会被送进 MeshCopy/AffineBlt
            // 并因 bp 网格坐标问题触发 NaN/拒绝。
            const bool hasOwnSource = node.hasSource &&
                !node.interpolatedCache.src.empty() &&
                !isStructuralSource(node.interpolatedCache.src);
            const bool needsGroupEntry =
                requiredGroupNodeIndices.find(static_cast<int>(i)) !=
                requiredGroupNodeIndices.end();
            // Type 12 is included in both visibility masks. Whether it is a
            // synthetic composite parent depends on its content and stencil.
            const bool specialCompositeParent =
                node.nodeType == 12 && (node.stencilType & 4) != 0;
            const bool syntheticParentOnly = needsGroupEntry && !hasOwnSource &&
                (specialCompositeParent ||
                 (!node.forceVisible &&
                  (((1 << node.nodeType) & bitmask) == 0)));
            if(!needsGroupEntry && !node.forceVisible &&
               (((1 << node.nodeType) & bitmask) == 0)) {
                return;
            }
            if(!hasOwnSource && !needsGroupEntry)
                return;

            static const std::string emptyKey;
            auto entry = detail::acquireRenderItem(
                *pool, *_runtime, static_cast<int>(i), node.layerId1,
                node.layerId2,
                hasOwnSource ? node.interpolatedCache.src : emptyKey);
            entry.hasOwnSource = hasOwnSource;
            entry.groupOnly = !hasOwnSource && needsGroupEntry;
            entry.topLevelList = true;
            entry.groupList = false;
            entry.selfSeedChildList = false;
            if(hasOwnSource) {
                if(entry.sourceKey.empty())
                    entry.sourceKey = node.interpolatedCache.src;
                entry.srcRef = _runtime->sourceCacheNative
                    ? _runtime->sourceCacheNative->findPreparedSource(
                          entry.sourceKey)
                    : findSource(detail::widen(entry.sourceKey));
            }
            // Aligned to sub_6D5164 -> sub_6C2334:
            // top-level build uses arg4=0, so render-item draw flag becomes
            // node+1960 ? 1 : node+1961. node+1961 is the post-build
            // stencilComposite mask-layer reference flag.
            entry.drawFlag = node.drawFlag ||
                node.stencilCompositeMaskReferenced || needsGroupEntry;
            restoreNativeFieldLifetime(entry);
            entry.rawFlag16 = node.renderTreeFlag201;
            const int skipTypeBitmask =
                emoteLikePrepare ? 6153 : (_preview ? 1097 : 1089);
            entry.skipFlag0 = ((skipTypeBitmask & (1 << node.nodeType)) == 0);
            entry.skipFlag1 = !(inheritedFlag18 || (node.priorDraw != 0));
            // libkrkr2.so sub_6C2334 copies player+1012 straight into item+248.
            // Keep that variant explicit in the local render item instead of
            // folding it away completely.
            entry.contextVariant = _findMotionContextVariant;
            entry.layerId = node.layerId1;
            entry.layerId2 = node.layerId2;

            if(syntheticParentOnly) {
                // libkrkr2.so sub_6C2334 (0x6C2334):
                // when a leaf item references node+1952->1904, the ancestor
                // item is allocated as a zero-initialized 0x1B0 container.
                // It is not populated from the ancestor node's viewport/parent
                // chain at allocation time. Keep the local synthetic parent as
                // a neutral container and let child union/build steps fill it.
                entry.blendMode = 0;
                entry.paintBox = { 1.0f, 1.0f, -1.0f, -1.0f };
                entry.viewport = { 1.0f, 1.0f, -1.0f, -1.0f };
                entry.hasViewport = false;
                entry.visibleAncestorIndex = -1;
                if(specialCompositeParent) {
                    // libkrkr2.so 0x6C3740..0x6C37E4:
                    // special type12 parents are inserted into the auxiliary
                    // render list (a3) and seeded into their own item+24 child
                    // vector. They are not inserted into the main top-level
                    // list at this point.
                    entry.topLevelList = false;
                    entry.groupList = true;
                    entry.selfSeedChildList = true;
                }
            } else {
                // Aligned to libkrkr2.so sub_6C2334 (0x6C2334):
                // render item +0x40 stores node accumulated posZ (node+0x5F8),
                // while coordinateMode and objTriPriority are copied into
                // separate integer fields (+0xEC/+0xF0).
                entry.sortKey = node.accumulated.posZ;
                entry.blendMode = node.accumulated.blendMode;
                entry.packedColors = copyPackedColorsFromBytes(node.colorBytes);
                entry.opacity = node.accumulated.opacity;
                entry.stencilComposite = node.stencilType;
                entry.coordinateMode = node.coordinateMode;
                entry.objTriPriority = node.objTriPriority;
                entry.visibleAncestorIndex = node.visibleAncestorIndex;
                entry.meshType = emoteLikePrepare
                    ? (node.surfaceMeshActive ? 1 : 0)
                    : node.meshType;
                entry.meshDivX = node.meshDivX;
                entry.meshDivY = node.meshDivY;
                entry.surfaceMaskRefs = node.surfaceMaskRefs;
                pool->preparedHasSurfaceMasks |=
                    hasOwnSource && !entry.surfaceMaskRefs.empty();
                // 参考 sdl3 emotenode::progress（emotefile.cpp:1359-1414、
                // 1526-1568）：到底是网格变形还是仿射四边形，由当前帧有没有
                // 贝塞尔控制点（`mesh.bp`，sdl3 的 frame->hasbp → isNeedBp）
                // 决定，PSB 的 `meshTransform` 只是能力上限。本移植在网格几何
                // 不可用（无控制点 / 网格未细分）时仍保留 meshType=1|2，三个
                // 拷贝分支便全不满足、copied=false、item 被 skipCopy 掉：图层
                // SetVisible(true) 但位图为空。这正是 face_mouth、
                // face_eyebrow_l/r、face_nose、face_eye_mabuta_l/r 在框正确、
                // renderable=1 的情况下仍不显示的原因。回退成仿射四边形
                // （corners 已按顶点/包围盒填好）与该帧的 sdl3 行为一致。
                if(entry.meshType != 0 &&
                   (node.meshControlPoints.empty() || entry.meshDivX < 2 ||
                    entry.meshDivY < 2)) {
                    entry.meshType = 0;
                }
            }

            bool havePaintBox = false;
            if(hasOwnSource && node.clipW > 0.0 && node.clipH > 0.0) {
                // Paint bounds, CPU grid and GPU program must refer to the
                // same sample. Script getters always read node.vertices.
                const float *corners = node.visualMeshHeld
                    ? node.surfaceMeshCacheVertices.data()
                    : node.vertices;
                for(int ci = 0; ci < 4; ++ci) {
                    const auto pt =
                        transformPoint(corners[ci * 2], corners[ci * 2 + 1]);
                    entry.corners[ci * 2] = static_cast<float>(pt.x);
                    entry.corners[ci * 2 + 1] = static_cast<float>(pt.y);
                    updatePaintBox(entry, pt.x, pt.y, !havePaintBox);
                    havePaintBox = true;
                }
            }

            if(hasOwnSource && !node.meshControlPoints.empty()) {
                if(emoteLikePrepare && node.surfaceMeshActive &&
                   node.gpuSurface && node.surfaceMeshCacheValid &&
                   node.meshControlPoints == node.surfaceMeshCachePoints) {
                    entry.gpuProjection.surface = node.gpuSurface;
                    entry.gpuProjection.affine = dam;
                }
                if(!pool->characterProjections ||
                   !pool->characterProjections->project(
                       _runtime, i, dam, entry.projectedMesh, entry.paintBox,
                       havePaintBox)) {
                    entry.meshPoints.resize(node.meshControlPoints.size());
                    for(size_t pi = 0; pi + 1 < node.meshControlPoints.size();
                        pi += 2) {
                        const auto pt =
                            transformPoint(node.meshControlPoints[pi],
                                           node.meshControlPoints[pi + 1]);
                        entry.meshPoints[pi] = static_cast<float>(pt.x);
                        entry.meshPoints[pi + 1] = static_cast<float>(pt.y);
                        updatePaintBox(entry, pt.x, pt.y, !havePaintBox);
                        havePaintBox = true;
                    }
                }
            }

            if(!havePaintBox && hasOwnSource &&
               node.bounds[2] >= node.bounds[0] &&
               node.bounds[3] >= node.bounds[1]) {
                const auto p0 = transformPoint(node.bounds[0], node.bounds[1]);
                const auto p1 = transformPoint(node.bounds[2], node.bounds[1]);
                const auto p2 = transformPoint(node.bounds[2], node.bounds[3]);
                const auto p3 = transformPoint(node.bounds[0], node.bounds[3]);
                // AffineCopy 只消费 corners，所以包围盒回退必须同时填
                // corners；否则四点退化为全 0，图层 SetVisible(true) 但位图
                // 留空。
                entry.corners = {
                    static_cast<float>(p0.x), static_cast<float>(p0.y),
                    static_cast<float>(p1.x), static_cast<float>(p1.y),
                    static_cast<float>(p2.x), static_cast<float>(p2.y),
                    static_cast<float>(p3.x), static_cast<float>(p3.y)
                };
                entry.paintBox = {
                    static_cast<float>(std::floor(
                        std::min(std::min(p0.x, p1.x), std::min(p2.x, p3.x)))),
                    static_cast<float>(std::floor(
                        std::min(std::min(p0.y, p1.y), std::min(p2.y, p3.y)))),
                    static_cast<float>(std::ceil(
                        std::max(std::max(p0.x, p1.x), std::max(p2.x, p3.x)))),
                    static_cast<float>(std::ceil(
                        std::max(std::max(p0.y, p1.y), std::max(p2.y, p3.y))))
                };
                havePaintBox = true;
            }

            if(!havePaintBox) {
                // libkrkr2.so sub_6C2334 initializes item+200..212 from
                // node+1936 when present, otherwise from xmmword_14D7C60.
                // That default is {1,1,-1,-1}, i.e. an invalid rect sentinel,
                // not a point box at vertexPos. Group-only items rely on this
                // invalid sentinel so the later child-union pass can replace
                // the parent paintBox with the first real child bounds instead
                // of being permanently anchored at (0,0).
                entry.paintBox = kInvalidPreparedPaintBox;
            } else {
                entry.paintBox = {
                    static_cast<float>(std::floor(entry.paintBox[0])),
                    static_cast<float>(std::floor(entry.paintBox[1])),
                    static_cast<float>(std::ceil(entry.paintBox[2])),
                    static_cast<float>(std::ceil(entry.paintBox[3]))
                };
            }

            if(!syntheticParentOnly && node.parentClipIndex >= 0 &&
               node.parentClipIndex < static_cast<int>(nodes.size())) {
                const auto &clipNode = nodes[node.parentClipIndex];
                if(clipNode.shapeAABB[2] >= clipNode.shapeAABB[0] &&
                   clipNode.shapeAABB[3] >= clipNode.shapeAABB[1]) {
                    const auto p0 = transformPoint(clipNode.shapeAABB[0],
                                                   clipNode.shapeAABB[1]);
                    const auto p1 = transformPoint(clipNode.shapeAABB[2],
                                                   clipNode.shapeAABB[1]);
                    const auto p2 = transformPoint(clipNode.shapeAABB[2],
                                                   clipNode.shapeAABB[3]);
                    const auto p3 = transformPoint(clipNode.shapeAABB[0],
                                                   clipNode.shapeAABB[3]);
                    entry.viewport = {
                        static_cast<float>(std::min(std::min(p0.x, p1.x),
                                                    std::min(p2.x, p3.x))),
                        static_cast<float>(std::min(std::min(p0.y, p1.y),
                                                    std::min(p2.y, p3.y))),
                        static_cast<float>(std::max(std::max(p0.x, p1.x),
                                                    std::max(p2.x, p3.x))),
                        static_cast<float>(std::max(std::max(p0.y, p1.y),
                                                    std::max(p2.y, p3.y)))
                    };
                    entry.hasViewport = true;
                }
            }

            // Aligned to sub_6C2334 mainList enqueue: this node is now in
            // the Path A render list; mark it so downstream consumers
            // (e.g. calcBounds) can distinguish Path A presence from the
            // Path B drawFlag.
            _runtime->nodes[i].drawnThisFrame = true;

            entries.push_back(std::move(entry));
        };

        static const bool mergeChildMotions =
            std::getenv("KRKR2_MOTION_DISABLE_CHILD_MERGE") == nullptr;
        while(true) {
            if(state.nodeIndex >= nodes.size()) {
                break;
            }
            if(state.insideParticle) {
                auto &node = nodes[state.nodeIndex];
                const int particleCount = node.getParticleCount();
                if(state.particleIndex >= particleCount) {
                    state.insideParticle = false;
                    state.particleIndex = 0;
                    state.nodeChildrenReady = false;
                    buildOwnEntry(state.nodeIndex);
                    ++state.nodeIndex;
                    continue;
                }
                auto *child = node.getParticleChild(state.particleIndex++);
                if(!child) {
                    continue;
                }
                if(auto *request = requestChildPrepare(
                       child, node.priorDraw != 0, state.nodeIndex)) {
                    return request;
                }
                continue;
            }
            if(state.nodeChildrenReady) {
                state.nodeChildrenReady = false;
                buildOwnEntry(state.nodeIndex);
                ++state.nodeIndex;
                continue;
            }
            auto &node = nodes[state.nodeIndex];
            if(!node.accumulated.active) {
                ++state.nodeIndex;
                continue;
            }
            if(!_preview && mergeChildMotions) {
                if(node.nodeType == 3) {
                    if(auto *child = node.getChildPlayer()) {
                        if(auto *request = requestChildPrepare(
                               child, node.priorDraw != 0, state.nodeIndex)) {
                            state.nodeChildrenReady = true;
                            return request;
                        }
                    }
                } else if(node.nodeType == 4) {
                    if(node.getParticleCount() > 0) {
                        state.insideParticle = true;
                        state.particleIndex = 0;
                        continue;
                    }
                }
            }
            buildOwnEntry(state.nodeIndex);
            ++state.nodeIndex;
        }
        if(firstItem < entries.size()) {
            // Node indices are local, dense slots. Keep the first entry,
            // matching emplace even when multiple items share a node.
            std::vector<size_t> entryIndexByNode(_runtime->nodes.size(),
                                                 entries.size());
            for(size_t i = firstItem; i < entries.size(); ++i) {
                const auto node = static_cast<size_t>(entries[i].nodeIndex);
                if(isLocalPreparedItem(entries[i]) &&
                   node < entryIndexByNode.size() &&
                   entryIndexByNode[node] == entries.size())
                    entryIndexByNode[node] = i;
            }

            auto unionPaintBox =
                [](detail::PlayerRuntime::PreparedRenderItem &parent,
                   const detail::PlayerRuntime::PreparedRenderItem &child) {
                    if(child.paintBox[2] < child.paintBox[0] ||
                       child.paintBox[3] < child.paintBox[1]) {
                        return;
                    }
                    if(parent.paintBox[2] < parent.paintBox[0] ||
                       parent.paintBox[3] < parent.paintBox[1]) {
                        parent.paintBox = child.paintBox;
                        return;
                    }
                    parent.paintBox[0] =
                        std::min(parent.paintBox[0], child.paintBox[0]);
                    parent.paintBox[1] =
                        std::min(parent.paintBox[1], child.paintBox[1]);
                    parent.paintBox[2] =
                        std::max(parent.paintBox[2], child.paintBox[2]);
                    parent.paintBox[3] =
                        std::max(parent.paintBox[3], child.paintBox[3]);
                };

            for(size_t i = firstItem; i < entries.size(); ++i) {
                const auto &childEntry = entries[i];
                if(!isLocalPreparedItem(childEntry)) {
                    continue;
                }
                for(int ancestorIndex = childEntry.visibleAncestorIndex;
                    ancestorIndex >= 0;) {
                    if(!tryGetLocalNode(ancestorIndex)) {
                        break;
                    }
                    const auto parent = entryIndexByNode[ancestorIndex];
                    if(parent == entries.size())
                        break;
                    auto &parentEntry = entries[parent];
                    const auto *ancestorNode = &_runtime->nodes[ancestorIndex];
                    unionPaintBox(parentEntry, childEntry);
                    const int nextAncestorIndex =
                        ancestorNode->visibleAncestorIndex;
                    if(nextAncestorIndex == ancestorIndex) {
                        break;
                    }
                    ancestorIndex = nextAncestorIndex;
                }
            }
        }
        state.finished = true;
        return nullptr;
    }

    bool Player::finishPreparedRenderItems(bool savedInheritedFlag18) {
        const auto isLocalPreparedItem =
            [runtime = _runtime.get()](
                const detail::PlayerRuntime::PreparedRenderItem &entry)
            -> bool {
            return entry.nativeLifetimeOwner == nullptr ||
                entry.nativeLifetimeOwner == runtime;
        };
        const auto tryGetLocalNode =
            [this](int nodeIndex) -> const detail::MotionNode * {
            if(!_runtime || nodeIndex < 0 ||
               static_cast<size_t>(nodeIndex) >= _runtime->nodes.size()) {
                return nullptr;
            }
            return &_runtime->nodes[static_cast<size_t>(nodeIndex)];
        };
        auto &items = _runtime->preparedRenderItems;
        const size_t end = items.size();
        // 先稳定排序索引，再按置换环
        // 搬移一次完整命令，避免反复复制 TJS 引用和网格容器。此时还没有
        // 建立本层的 parentItem/childItems 指针；索引缓冲随即复用为 next。
        std::vector<size_t> next(end);
        const auto less = [](const auto &a, const auto &b) {
            return a.sortKey < b.sortKey;
        };
        if(std::any_of(items.begin(), items.end(), [](const auto &item) {
               return std::isnan(item.sortKey);
           })) {
            std::stable_sort(items.begin(), items.end(), less);
        } else if(!std::is_sorted(items.begin(), items.end(), less)) {
            std::iota(next.begin(), next.end(), size_t{ 0 });
            std::stable_sort(next.begin(), next.end(), [&](size_t a, size_t b) {
                return less(items[a], items[b]);
            });
            for(size_t start = 0; start < end; ++start) {
                if(next[start] == start)
                    continue;
                auto saved = std::move(items[start]);
                size_t dst = start;
                while(next[dst] != start) {
                    const auto src = next[dst];
                    items[dst] = std::move(items[src]);
                    next[dst] = dst;
                    dst = src;
                }
                items[dst] = std::move(saved);
                next[dst] = dst;
            }
        }
        struct NodeItems {
            size_t first;
            size_t child;
        };
        std::vector<NodeItems> byNode(
            items.empty() ? 0 : _runtime->nodes.size(), NodeItems{ end, end });
        // Prepend in reverse sorted order so each composite sees exactly
        // the same candidates as the original forward scan.
        std::fill(next.begin(), next.end(), end);
        for(size_t i = end; i-- > 0;) {
            auto &item = items[i];
            item.parentItem = nullptr;
            item.childItems.clear();
            if(item.selfSeedChildList)
                item.childItems.push_back(&item);
            if(!isLocalPreparedItem(item))
                continue;
            const auto node = static_cast<size_t>(item.nodeIndex);
            if(node < byNode.size())
                byNode[node].first = i;
            const auto parent = static_cast<size_t>(item.visibleAncestorIndex);
            if(parent < byNode.size() && parent != node) {
                next[i] = byNode[parent].child;
                byNode[parent].child = i;
            }
        }
        // Aligned to libkrkr2.so sub_6C2334: item+264 (parentItem) is written
        // in exactly two places — Branch A for nodeType=3 sub-player wrappers
        // (0x6c2b28) and the type12 composite aggregation branch (0x6c2654).
        // Normal type0 / type1 / type2 layers — including transform-only
        // parents like yuzulogo's `slide` nodes — **never** see their item+264
        // populated by the binary, so their visibleAncestor chain stays at the
        // render command level only (item+24 children vector is untouched).
        //
        // The previous generic "assign parentItem for any visibleAncestor" loop
        // caused moji_y/u/z/... to inherit `hasRenderParent=true` from their
        // slide parents, which the top-level execute filter at
        // PlayerRender.cpp:1851 then skipped — leaving the letters unrendered
        // despite correct updateLayers data. The type12 composite case is
        // handled further below at the selfSeedChildList loop, which matches
        // Branch 0x6C3740..0x6C3924 / sub_6F3424.

        // Align to 0x6C3800..0x6C3924 and sub_6F3424:
        // under a special type12 composite parent, nodeType 0 children are
        // appended directly; nodeType 3 children append directly only in
        // preview mode, otherwise their child vector is spliced into the
        // parent's child vector.
        for(auto &parentItem : _runtime->preparedRenderItems) {
            if(!parentItem.selfSeedChildList ||
               !isLocalPreparedItem(parentItem)) {
                continue;
            }
            const auto parent = static_cast<size_t>(parentItem.nodeIndex);
            if(parent >= byNode.size())
                continue;
            for(size_t i = byNode[parent].child; i != end; i = next[i]) {
                auto &candidate = items[i];
                const detail::MotionNode *candidateNode =
                    tryGetLocalNode(candidate.nodeIndex);
                if(!candidateNode) {
                    G_PluginLog.warn(
                        "prepareRenderItems: skip composite candidate "
                        "nodeIndex={} (nodes.size={})",
                        candidate.nodeIndex, _runtime->nodes.size());
                    continue;
                }
                if(candidateNode->nodeType == 0) {
                    candidate.parentItem = &parentItem;
                    parentItem.childItems.push_back(&candidate);
                    continue;
                }
                if(candidateNode->nodeType != 3) {
                    continue;
                }
                if(_preview) {
                    candidate.parentItem = &parentItem;
                    parentItem.childItems.push_back(&candidate);
                } else {
                    for(auto *grandChild : candidate.childItems) {
                        if(!grandChild) {
                            continue;
                        }
                        grandChild->parentItem = &parentItem;
                        parentItem.childItems.push_back(grandChild);
                    }
                }
            }
        }

        // Branch A — aligned to sub_6C2334 @ 0x6C2B28 (libkrkr2.so).
        // nodeType=3 sub-player wrappers get their item+264 (parentItem)
        // populated with the visibleAncestor's PreparedRenderItem pointer,
        // forming the sub-player ancestor chain that sub_6C7440 reads to
        // decide direct vs composed render path. This is distinct from the
        // type12 composite aggregation above (item+24 children collection).
        // Only fill when parentItem is still nullptr so the type12 composite
        // writes above remain authoritative for their covered cases. See
        // analysis/RenderPipeline_Path_A_ImplRef.md §7.3.
        for(auto &entry : _runtime->preparedRenderItems) {
            if(entry.parentItem != nullptr || !isLocalPreparedItem(entry)) {
                continue;
            }
            const detail::MotionNode *entryNode =
                tryGetLocalNode(entry.nodeIndex);
            if(!entryNode) {
                continue;
            }
            if(entryNode->nodeType != 3) {
                continue;
            }
            const int va = entry.visibleAncestorIndex;
            if(va < 0) {
                continue;
            }
            if(static_cast<size_t>(va) < byNode.size() &&
               byNode[va].first != end)
                entry.parentItem = &items[byNode[va].first];
        }


        _renderItemInheritedFlag18 = savedInheritedFlag18;
        const bool ok = !_runtime->preparedRenderItems.empty();
        return ok;
    }

    bool Player::prepareRenderItems(bool inheritedFlag18) {
        KRKR2_ZONE("render.items.prepare");
        if(!_runtime)
            return false;
        // 合并时子列表总是紧邻追加，随后清空。直接写入根列表的连续区间，
        // 每个 Frame 只认自己的起点，同一个子 Player 重复出现也互不影响。
        // 调试日志会读取每个子列表的首项，保留原有逐层构建路径。
        static const bool flatItems =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_FLAT_ITEMS", true);
        const bool flat = flatItems && !detail::motionDebugAggregate();
        struct Frame {
            Player *player;
            size_t begin = separateItemLists;
            PrepareRenderPlayerScope active;
            std::optional<krkr::frame_stats::MotionCallGuard> prepareGuard;
            std::optional<krkr::frame_stats::MotionCallGuard> appendGuard;
            std::shared_ptr<detail::PlayerRuntime> runtime;
            std::array<double, 6> affine;
            bool savedInherited;
            explicit Frame(Player *p) :
                player(p), runtime(p->_runtime),
                affine(runtime->drawAffineMatrix),
                savedInherited(p->_renderItemInheritedFlag18) {}
            ~Frame() {
                player->_renderItemInheritedFlag18 = savedInherited;
                runtime->drawAffineMatrix = affine;
            }
        };
        std::deque<Frame> stack;
        const auto pushFrame = [&](Player *player, bool inherited) {
            auto &frame = stack.emplace_back(player);
            if(!frame.active.enter(player))
                return false;
            if(krkr::frame_stats::current)
                frame.prepareGuard.emplace(
                    krkr::frame_stats::MotionCallKind::PrepareRenderItems,
                    player);
            player->_renderItemInheritedFlag18 = inherited;
            if(player == this)
                detail::retireRenderItems(*_runtime);
            else {
                frame.runtime->drawAffineMatrix = _runtime->drawAffineMatrix;
                frame.runtime->preparedRenderItems.clear();
            }
            if(krkr::frame_stats::current)
                frame.appendGuard.emplace(krkr::frame_stats::MotionCallKind::
                                              AppendPreparedRenderItems,
                                          player);
            frame.runtime->renderPrepareState = {};
            if(flat)
                frame.begin = _runtime->preparedRenderItems.size();
            return true;
        };
        if(!pushFrame(this, inheritedFlag18))
            return false;
        _runtime->preparedHasSurfaceMasks = false;
        static const bool cacheEnabled =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_PROJECTION_CACHE", true);
        static const bool parallel = krkr::sdl::EnvSwitchEnabled(
            "KRKR2_MOTION_PARALLEL_CHARACTERS", true);
        auto *pool = _runtime.get();
        if(cacheEnabled) {
            if(!pool->characterProjections)
                pool->characterProjections =
                    std::make_shared<detail::CharacterProjectionCache>();
            pool->characterProjections->begin(pool->drawAffineMatrix, parallel);
        }
        auto &items = pool->preparedRenderItems;
        std::vector<std::pair<size_t, size_t>> childRanges;
        const auto restoreChildOrder = [&] {
            for(const auto &[first, end] : childRanges)
                std::stable_sort(items.begin() + first, items.begin() + end,
                                 [](const auto &a, const auto &b) {
                                     return a.sortKey < b.sortKey;
                                 });
        };
        try {
            while(!stack.empty()) {
                auto &frame = stack.back();
                if(auto *child =
                       frame.player->continueAppendPreparedRenderItems(
                           pool, frame.begin)) {
                    if(!pushFrame(
                           child,
                           frame.runtime->renderPrepareState.childInherited))
                        return false;
                    continue;
                }
                frame.appendGuard.reset();
                if(stack.size() == 1)
                    break;
                if(!flat) {
                    frame.player->finishPreparedRenderItems(
                        frame.savedInherited);
                } else if(items.size() > frame.begin + 1) {
                    childRanges.emplace_back(frame.begin, items.size());
                }
                stack.pop_back();
            }
        } catch(...) {
            // 已成功并入的兄弟子树应保留各自原有的深度顺序。再恢复
            // 异常处尚未并入父列表的子树及其 TJS 引用归属。
            restoreChildOrder();
            for(auto it = stack.rbegin();
                it != stack.rend() && it->player != this; ++it) {
                if(it->begin >= items.size())
                    continue;
                const auto first = items.begin() + it->begin;
                it->runtime->preparedRenderItems.assign(
                    std::make_move_iterator(first),
                    std::make_move_iterator(items.end()));
                items.erase(first, items.end());
            }
            throw;
        }
        // 每个父级都会清掉子级刚建好的 parentItem/childItems。只在根
        // 建一次。稳定排序保留相同深度的遍历顺序，唯一例外是不可排序的
        // NaN，此时按原后序补齐子列表排序，再走原根列表排序。
        if(!childRanges.empty() &&
           std::any_of(items.begin(), items.end(), [](const auto &item) {
               return std::isnan(item.sortKey);
           }))
            restoreChildOrder();
        const bool result =
            finishPreparedRenderItems(stack.back().savedInherited);
        stack.pop_back();
        if(pool->characterProjections)
            pool->characterProjections->finish();
        pool->retiredRenderItems.clear();
        pool->retiredByOrder.clear();
        return result;
    }

    void Player::applyPreparedRenderItemTranslateOffsets() {
        if(!_runtime) {
            return;
        }

        // Aligned to libkrkr2.so Player_applyTranslateOffset (0x6D5264):
        // normal path adds cameraOffset to prepared render items here.
        // Root position is already baked into node state during updateLayers.
        const double ofsX = static_cast<double>(_cameraOffsetX);
        const double ofsY = static_cast<double>(_cameraOffsetY);
        if(ofsX == 0.0 && ofsY == 0.0)
            return;
        for(auto &entry : _runtime->preparedRenderItems) {
            for(size_t ci = 0; ci < entry.corners.size(); ci += 2) {
                entry.corners[ci] = static_cast<float>(
                    static_cast<double>(entry.corners[ci]) + ofsX);
                entry.corners[ci + 1] = static_cast<float>(
                    static_cast<double>(entry.corners[ci + 1]) + ofsY);
            }
            entry.paintBox[0] = static_cast<float>(
                static_cast<double>(entry.paintBox[0]) + ofsX);
            entry.paintBox[1] = static_cast<float>(
                static_cast<double>(entry.paintBox[1]) + ofsY);
            entry.paintBox[2] = static_cast<float>(
                static_cast<double>(entry.paintBox[2]) + ofsX);
            entry.paintBox[3] = static_cast<float>(
                static_cast<double>(entry.paintBox[3]) + ofsY);
            if(entry.hasViewport) {
                entry.viewport[0] = static_cast<float>(
                    static_cast<double>(entry.viewport[0]) + ofsX);
                entry.viewport[1] = static_cast<float>(
                    static_cast<double>(entry.viewport[1]) + ofsY);
                entry.viewport[2] = static_cast<float>(
                    static_cast<double>(entry.viewport[2]) + ofsX);
                entry.viewport[3] = static_cast<float>(
                    static_cast<double>(entry.viewport[3]) + ofsY);
            }
            auto &projection = entry.gpuProjection;
            if(projection.translated)
                projection.surface.reset();
            projection.cameraX = ofsX;
            projection.cameraY = ofsY;
            projection.translated = true;
            const auto &points = entry.worldPoints();
            entry.meshPoints.resize(points.size());
            for(size_t pi = 0; pi + 1 < points.size(); pi += 2) {
                entry.meshPoints[pi] =
                    static_cast<float>(static_cast<double>(points[pi]) + ofsX);
                entry.meshPoints[pi + 1] = static_cast<float>(
                    static_cast<double>(points[pi + 1]) + ofsY);
            }
            entry.projectedMesh.reset();
        }
    }

} // namespace motion
