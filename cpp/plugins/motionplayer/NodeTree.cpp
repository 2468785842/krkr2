//
// Build persistent node tree from PSB layer hierarchy.
// Aligned to libkrkr2.so sub_6B4A6C (0x6B4A6C).
//

#include <algorithm>
#include <limits>
#include "FrameDiagnostics.h"
#include "MotionEvaluationTrace.h"
#include "NodeTree.h"
#include "MotionNode.h"
#include "RuntimeSupport.h"
#include "Player.h"
#include "ncbind.hpp"
#include "tjsArray.h"
#include "psbfile/PSBFile.h"

#include "log/TVPLog.h"

namespace motion::detail {

    namespace {

        constexpr size_t maxLayerDepth = 256;
        constexpr size_t maxExpandedLayers = 262144;
        int layerInteger(double value) {
            return value >= std::numeric_limits<int>::min() &&
                    value <= std::numeric_limits<int>::max()
                ? static_cast<int>(value)
                : 0;
        }

        // PSB helper: extract a number from a dictionary key.
        std::optional<double>
        nodeTreePsbNumber(const std::shared_ptr<const PSB::PSBDictionary> &dic,
                          const char *key) {
            if(!dic)
                return std::nullopt;
            auto val = (*dic)[key];
            if(auto number = std::dynamic_pointer_cast<PSB::PSBNumber>(val)) {
                switch(number->numberType) {
                    case PSB::PSBNumberType::Float:
                        return number->getValue<float>();
                    case PSB::PSBNumberType::Double:
                        return number->getValue<double>();
                    case PSB::PSBNumberType::Int:
                        return static_cast<double>(number->getValue<int>());
                    case PSB::PSBNumberType::Long:
                    default:
                        return static_cast<double>(
                            number->getValue<tjs_int64>());
                }
            }
            if(auto boolean = std::dynamic_pointer_cast<PSB::PSBBool>(val)) {
                return boolean->value ? 1.0 : 0.0;
            }
            return std::nullopt;
        }

        // PSB helper: extract a string from a dictionary key.
        std::string
        nodeTreePsbString(const std::shared_ptr<const PSB::PSBDictionary> &dic,
                          const char *key) {
            if(!dic)
                return {};
            if(auto text =
                   std::dynamic_pointer_cast<PSB::PSBString>((*dic)[key])) {
                return text->value;
            }
            return {};
        }

        // PSB helper: extract a list from a dictionary key.
        std::shared_ptr<PSB::PSBList>
        nodeTreePsbList(const std::shared_ptr<const PSB::PSBDictionary> &dic,
                        const char *key) {
            if(!dic)
                return nullptr;
            return std::dynamic_pointer_cast<PSB::PSBList>((*dic)[key]);
        }

        // Check if any frame in frameList has a non-empty "src" in its
        // "content".
        bool checkHasSource(
            const std::shared_ptr<const PSB::PSBDictionary> &node,
            const std::vector<std::shared_ptr<const PSB::PSBDictionary>>
                &rootLayerList,
            bool &direct) {
            direct = true;
            auto frameList = nodeTreePsbList(node, "frameList");
            if(!frameList)
                return false;
            for(int i = 0; i < static_cast<int>(frameList->size()); ++i) {
                auto frame =
                    std::dynamic_pointer_cast<const PSB::PSBDictionary>(
                        (*frameList)[i]);
                if(!frame) {
                    direct = false;
                    frame = resolveLayerDictionaryReference((*frameList)[i],
                                                            rootLayerList);
                }
                if(!frame)
                    continue;
                auto content = std::dynamic_pointer_cast<PSB::PSBDictionary>(
                    (*frame)["content"]);
                if(!content)
                    continue;
                auto srcVal = std::dynamic_pointer_cast<PSB::PSBString>(
                    (*content)["src"]);
                if(srcVal && !srcVal->value.empty())
                    return true;
            }
            return false;
        }

        MotionParameterEntry *
        resolveParameterEntryForNodeInit(PlayerRuntime &runtime,
                                         MotionNode &node) {
            if(node.parameterizeIndex >= 0 &&
               static_cast<size_t>(node.parameterizeIndex) <
                   runtime.parameterEntries.size()) {
                return &runtime.parameterEntries[static_cast<size_t>(
                    node.parameterizeIndex)];
            }
            if(node.parameterizeIndex >= 0) {
                // 参考 sdl3
                // emotemotion::getTickByIdx（emotefile.cpp:1946-1948） 与
                // emotenode::progress（emotefile.cpp:1264-1271）：索引越界 返回
                // -1，节点 isNeedDraw=false 隐藏，不抛异常。这里保留同
                // 语义——不中止整个 Player 初始化，只标记该节点不可绘制。
                node.parameterEntryMissing = true;
                return nullptr;
            }
            if(runtime.defaultParameterEntryPtr != nullptr) {
                return runtime.defaultParameterEntryPtr;
            }
            return &runtime.defaultParameterEntry;
        }

        void readNodeDefaults(
            MotionNodeDefaults &node,
            const std::shared_ptr<const PSB::PSBDictionary> &psbNode) {
            // "type" → nodeType (node+28)
            // 0=obj, 1=shape, 3=motion, 4=particle, 5=camera, 6=emitter,
            // 7=shapeAABB, 9=camConstraint, 10=anchor, 12=stencilComposite
            if(auto v = nodeTreePsbNumber(psbNode, "type"))
                // A node type is also a bit position in 32-bit render masks.
                node.nodeType = *v >= 0 && *v < 32 ? static_cast<int>(*v) : 31;
            // "coordinate" → coordinateMode (node+24)
            if(auto v = nodeTreePsbNumber(psbNode, "coordinate"))
                node.coordinateMode = layerInteger(*v);

            // "parameterize" → parameter table index (node+8 in libkrkr2.so)
            if(auto v = nodeTreePsbNumber(psbNode, "parameterize"))
                node.parameterizeIndex = layerInteger(*v);
            if(node.nodeType == 0) {
                if(auto v = nodeTreePsbNumber(psbNode, "objTriPriority"))
                    node.objTriPriority = layerInteger(*v);
            }

            // "inheritMask" → inheritFlags (node+40, default 0x1FC)
            if(auto v = nodeTreePsbNumber(psbNode, "inheritMask"))
                node.inheritFlags = layerInteger(*v);

            // "groundCorrection" → bool (node+47)
            if(auto v = nodeTreePsbNumber(psbNode, "groundCorrection"))
                node.groundCorrection = (*v != 0.0);

            // "transformOrder" → 4 ints (node+84..96, default [0,1,2,3]).
            // Only a 4-element list is authoritative, and out-of-range entries
            // keep the default so a bad export cannot scramble the matrix
            // composition order.
            if(auto toList = nodeTreePsbList(psbNode, "transformOrder");
               toList && toList->size() == 4) {
                for(int i = 0; i < 4; ++i) {
                    const auto v =
                        std::dynamic_pointer_cast<PSB::PSBNumber>((*toList)[i]);
                    if(!v) {
                        continue;
                    }
                    double numericValue = 0.0;
                    switch(v->numberType) {
                        case PSB::PSBNumberType::Int:
                            numericValue = v->getValue<int>();
                            break;
                        case PSB::PSBNumberType::Long:
                            numericValue = v->getValue<tjs_int64>();
                            break;
                        case PSB::PSBNumberType::Float:
                            numericValue = v->getValue<float>();
                            break;
                        case PSB::PSBNumberType::Double:
                            numericValue = v->getValue<double>();
                            break;
                    }
                    const int order = layerInteger(numericValue);
                    if(order >= 0 && order <= 3) {
                        node.transformOrder[i] = order;
                    }
                }
            }

            // "meshTransform" → meshType (node+2000, sub_6B3C78 at 0x6B4190)
            if(auto v = nodeTreePsbNumber(psbNode, "meshTransform"))
                node.meshType = layerInteger(*v);
            // "meshSyncChildMask" → meshFlags (node+2004, sub_6B3C78 at
            // 0x6B41B8)
            if(auto v = nodeTreePsbNumber(psbNode, "meshSyncChildMask"))
                node.meshFlags = layerInteger(*v);
            // "meshDivision" → meshDivision (node+2008, sub_6B3C78 at 0x6B41D8)
            if(auto v = nodeTreePsbNumber(psbNode, "meshDivision"))
                node.meshDivision = layerInteger(*v);

            // "stencilType" → stencilType (node+52)
            if(auto v = nodeTreePsbNumber(psbNode, "stencilType"))
                node.stencilTypeBase = layerInteger(*v);

            // "shape" → shapeType (node+32, sub_6B3C78 case 1)
            if(auto v = nodeTreePsbNumber(psbNode, "shape"))
                node.shapeType = layerInteger(*v);

            // "anchor" → anchorType/cameraConstraintType (node+2376, sub_6B3C78
            // case 9)
            if(auto v = nodeTreePsbNumber(psbNode, "anchor"))
                node.anchorType = node.cameraConstraintType = layerInteger(*v);

            // Particle properties (sub_6B3C78 case 4, 0x6B4438..0x6B45E4)
            if(auto v = nodeTreePsbNumber(psbNode, "particle"))
                node.particleType = layerInteger(*v);
            if(auto v = nodeTreePsbNumber(psbNode, "particleMaxNum"))
                node.particleMaxNum = layerInteger(*v);
            if(auto v = nodeTreePsbNumber(psbNode, "particleAccelRatio"))
                node.particleAccelRatio = *v;
            if(auto v = nodeTreePsbNumber(psbNode, "particleInheritAngle"))
                node.particleInheritAngle = (*v != 0.0);
            if(auto v = nodeTreePsbNumber(psbNode, "particleInheritVelocity"))
                node.particleInheritVelocity = layerInteger(*v);
            if(auto v = nodeTreePsbNumber(psbNode, "particleFlyDirection"))
                node.particleFlyDirection = layerInteger(*v);
            if(auto v =
                   nodeTreePsbNumber(psbNode, "particleApplyZoomToVelocity"))
                node.particleApplyZoomToVelocity = layerInteger(*v);
            if(auto v =
                   nodeTreePsbNumber(psbNode, "particleDeleteOutsideScreen"))
                node.particleDeleteOutside = (*v != 0.0);
            if(auto v = nodeTreePsbNumber(psbNode, "particleTriVolume"))
                node.particleTriVolume = (*v != 0.0);
            // Binary: node+2192 is ONE field, used as both accel decay ratio
            // and camera damping. "particleCameraDamping" PSB key overwrites
            // "particleAccelRatio" if both present (same binary offset).
            if(auto v = nodeTreePsbNumber(psbNode, "particleCameraDamping"))
                node.particleAccelRatio = *v;
        }

        // Recursively walk PSB layer tree, appending nodes to the Player deque.
        void
        walkTree(const std::shared_ptr<const PSB::PSBDictionary> &psbNode,
                 int parentIdx, PlayerRuntime &runtime,
                 const std::vector<std::shared_ptr<const PSB::PSBDictionary>>
                     &rootLayerList,
                 motion::ResourceManager *resourceManager,
                 motion::Player *ownerPlayer, int parentCompletionType,
                 size_t depth = 0) {
            if(!psbNode)
                return;

            auto &nodes = runtime.nodes;
            if(depth >= maxLayerDepth || nodes.size() > maxExpandedLayers)
                return;
            // Only reject a repeat on this ancestry path. Numeric references
            // to one subtree from siblings are legal and need distinct nodes.
            if(!runtime.layerDependencies) {
                for(int ancestor = parentIdx; ancestor > 0;
                    ancestor = nodes[ancestor].parentIndex)
                    if(nodes[ancestor].psbNode == psbNode)
                        return;
            }
            nodes.emplace_back();
            MotionNode &node = nodes.back();
            node.index = static_cast<int>(nodes.size() - 1);
            node.parentIndex = parentIdx;
            node.psbNode = psbNode;
            const auto index = static_cast<size_t>(node.index);
            const auto &plan = runtime.layerDependencies;
            if(plan &&
               (index >= plan->layers.size() ||
                plan->layers[index].source != psbNode ||
                plan->layers[index].parent != parentIdx))
                runtime.layerDependencies.reset();
            if(resourceManager) {
                node.layerId1 = resourceManager->requireLayerId();
                node.layerId2 = resourceManager->requireLayerId();
            }

            // The layer dictionary is immutable. Only cache its own fields,
            // never the resolution of an index against a snapshot's root list.
            std::shared_ptr<PSB::PSBList> children;
            const auto decode = [&] {
                if(plan)
                    static_cast<MotionNodeDefaults &>(node) =
                        plan->layers[index].defaults;
                else
                    readNodeDefaults(node, psbNode);
                node.layerName = nodeTreePsbString(psbNode, "label");
                node.emoteEditDict =
                    std::dynamic_pointer_cast<PSB::PSBDictionary>(
                        (*psbNode)["emoteEdit"]);
                children = nodeTreePsbList(psbNode, "children");
            };
            PlayerRuntime::CachedNodeDefaults *cached = nullptr;
            if(auto &cache = runtime.reloadNodeDefaults) {
                const auto slot = static_cast<size_t>(node.index - 1);
                if(slot >= cache->size())
                    cache->resize(slot + 1);
                auto &entry = (*cache)[slot];
                if(entry.layer.lock() == psbNode) {
                    static_cast<MotionNodeDefaults &>(node) = entry.defaults;
                    node.layerName = entry.label;
                    node.emoteEditDict = entry.emoteEdit.lock();
                    children = entry.children.lock();
                    if(auto *stats = krkr::frame_stats::current)
                        ++stats->reloadNodeHits;
                } else {
                    decode();
                    entry = { psbNode, node,           {},
                              {},      node.layerName, node.emoteEditDict,
                              children };
                    if(auto *stats = krkr::frame_stats::current)
                        ++stats->reloadNodeMisses;
                }
                cached = &entry;
            } else {
                decode();
            }
            if(!node.layerName.empty())
                runtime.nodeLabelMap[node.layerName] = node.index;
            runtime.physicsAnchorCache.invalidate();
            if(node.nodeType == 3) {
                runtime.motionSubNodeIndices.push_back(node.index);
            }
            if(node.nodeType == 3 || node.nodeType == 4) {
                runtime.parameterChildNodeIndices.push_back(node.index);
            }

            node.parameterEntry =
                resolveParameterEntryForNodeInit(runtime, node);
            node.stencilType = node.stencilTypeBase;
            // Check if any frame has a source image
            if(cached && cached->directHasSource) {
                node.hasSource = *cached->directHasSource;
            } else {
                bool direct;
                node.hasSource = checkHasSource(psbNode, rootLayerList, direct);
                if(cached && direct)
                    cached->directHasSource = node.hasSource;
            }
            const bool emoteLikeMotion = detail::isEmoteLikeMotion(runtime) ||
                !runtime.parameterEntries.empty();
            if(emoteLikeMotion && node.hasSource && node.stencilType == 0) {
                // e-mote PSB（type=0）常把 stencilType 写成 0；sub_6BD8DC 中 0
                // 会判不可见。 参考 sdl3：有 content 的图层应参与绘制。
                node.stencilTypeBase = 1;
                node.stencilType = 1;
            }

            // === TJS↔Native bridge: create child objects (sub_6B3C78 case 3/4)
            // ===
            if(node.nodeType == 3) {
                // Aligned to sub_6B3C78 case 3 (0x6B43A4..0x6B43B0):
                // when the owning Player has completionType != 0, bit-2 of the
                // node's stencilType is cleared so the nested MotionPlayer
                // sub-node renders as an independent item rather than being
                // composited through the parent alpha-mask.
                //   6B43A4 LDRB W8, [X20,#0x444]   ; player.completionType
                //   6B43A8 CBZ  W8, 6B43B4         ; skip when zero
                //   6B43AC AND  W8, W0, #~4        ; stencilType & ~4
                //   6B43B0 STR  W8, [X19,#0x34]    ; write back
                if(parentCompletionType != 0) {
                    node.stencilType &= ~4;
                }

                // Aligned to sub_6B3C78 case 3 (0x6B43C0..0x6B46E0):
                // operator new(0x568) → Player constructor → sub_6F1794 (NCB
                // CreateAdaptor) → store as tTJSVariant at node+1912.
                using PlayerAdaptor = ncbInstanceAdaptor<Player>;
                auto *childNative = new Player(
                    resourceManager ? *resourceManager : ResourceManager{},
                    ownerPlayer);
                if(auto *dispatch = PlayerAdaptor::CreateAdaptor(childNative)) {
                    node.childPlayerVar = tTJSVariant(dispatch, dispatch);
                    dispatch->Release();
                } else {
                    delete childNative;
                }
                if(ownerPlayer) {
                    ownerPlayer->inheritChildPlayerState(node);
                }
            } else if(node.nodeType == 4) {
                // Aligned to sub_6B3C78 case 4 (0x6B45D8..0x6B45E4):
                // sub_704CB8 (TJSCreateArrayObject) → store at node+2296.
                if(auto *array = TJSCreateArrayObject()) {
                    node.particleArrayVar = tTJSVariant(array, array);
                    array->Release();
                }
            }

            const int thisIdx = node.index;

            // Recurse into "children" — entries may be inline dicts or indices
            // into the root layerList (参考 sdl3 emotenode constructor).
            if(children) {
                for(int i = 0; i < static_cast<int>(children->size()); ++i) {
                    auto child = resolveLayerDictionaryReference((*children)[i],
                                                                 rootLayerList);
                    if(!child) {
                        continue;
                    }
                    walkTree(child, thisIdx, runtime, rootLayerList,
                             resourceManager, ownerPlayer, parentCompletionType,
                             depth + 1);
                }
            }
        }

    } // anonymous namespace

    void compileLayerDependencies(const MotionSnapshot &snapshot,
                                  MotionDependencies &dependencies) {
        // Limit expansion of repeated numeric subtrees in unused clips. A
        // clip that cannot be compiled still uses the ordinary live walk.
        size_t budget = maxExpandedLayers;
        const auto compile =
            [&](const auto &roots) -> std::shared_ptr<const LayerDependencies> {
            if(roots.empty() || !budget)
                return {};
            auto plan = std::make_shared<LayerDependencies>();
            plan->layers.emplace_back(); // Player's synthetic root
            std::unordered_set<const PSB::PSBDictionary *> path;
            const auto visit = [&](const auto &self, const auto &dict,
                                   int parent) -> bool {
                if(!dict)
                    return true;
                if(!budget || path.size() >= maxLayerDepth ||
                   !path.insert(dict.get()).second)
                    return false;
                --budget;
                const size_t index = plan->layers.size();
                auto &entry = plan->layers.emplace_back();
                entry.source = dict;
                entry.parent = parent;
                readNodeDefaults(entry.defaults, dict);
                const auto &defaults = entry.defaults;
                const int slot = std::max(-1, defaults.parameterizeIndex);
                plan->consumers[slot].push_back(index);
                // Static means local authored input only. Unknown or
                // indirect inputs never justify pruning other nodes.
                const auto frames = nodeTreePsbList(dict, "frameList");
                const bool indirect = defaults.nodeType != 0 ||
                    defaults.groundCorrection || (*dict)["emoteEdit"] ||
                    (*dict)["expression"] ||
                    ((*dict)["parameterize"] &&
                     !nodeTreePsbNumber(dict, "parameterize"));
                plan->hasIndirectInputs |= indirect;
                const bool dynamic =
                    indirect || slot >= 0 || (frames && frames->size() > 1);
                (dynamic ? plan->dynamicNodes : plan->staticNodes)
                    .push_back(index);
                if(const auto children = nodeTreePsbList(dict, "children")) {
                    for(const auto &value : *children) {
                        const auto child = resolveLayerDictionaryReference(
                            value, snapshot.layerList);
                        if(!self(self, child, static_cast<int>(index)))
                            return false;
                    }
                }
                // Recursion can reallocate the vector.
                plan->layers[index].end = plan->layers.size();
                path.erase(dict.get());
                return true;
            };
            for(const auto &root : roots) {
                if(!visit(visit, root, 0))
                    return {};
            }
            plan->layers.front().end = plan->layers.size();
            return plan;
        };
        dependencies.rootLayers = compile(snapshot.layerList);
        dependencies.clipLayers.reserve(snapshot.clipList.size());
        for(const auto &clip : snapshot.clipList)
            dependencies.clipLayers.push_back(clip.layerList.empty()
                                                  ? dependencies.rootLayers
                                                  : compile(clip.layerList));
    }

    void buildNodeTree(PlayerRuntime &runtime, const MotionSnapshot &snapshot,
                       const std::string &clipLabel,
                       motion::ResourceManager *resourceManager,
                       motion::Player *ownerPlayer, int parentCompletionType) {

        krkr::frame_stats::Timer treeTimer(&krkr::frame_stats::Counters::tree);
        const size_t nodesBefore = runtime.nodes.size();
        auto &trace = MotionEvaluationTrace::instance();
        const std::uint64_t shapeBefore =
            trace.enabled() ? playerTreeShape(runtime) : 0;
        const auto traceEnd = [&](const char *detailText) {
            if(trace.enabled()) {
                trace.treeEvent(
                    "buildNodeTree", runtime.debugPlayerId,
                    runtime.debugParentPlayerId, currentMotionPhase(),
                    currentMotionSlot().empty() ? clipLabel
                                                : currentMotionSlot(),
                    0, nodesBefore, runtime.nodes.size(), shapeBefore,
                    playerTreeShape(runtime), clipLabel, detailText);
            }
        };
        ensureRootNode(runtime);
        runtime.nodes.front().index = 0;
        runtime.nodes.front().parentIndex = -1;

        // Determine which layer set to use: current clip content first, then
        // fall back to snapshot root-level layers. This matches libkrkr2.so
        // using player+528 as the active motion/clip content object before
        // reading its "layer" property in Player_buildNodeTree (0x6B51F0).
        const std::vector<std::shared_ptr<const PSB::PSBDictionary>>
            *layerList = nullptr;
        runtime.layerDependencies =
            snapshot.dependencies ? snapshot.dependencies->rootLayers : nullptr;
        runtime.dirtyPrediction.reset();

        if(!clipLabel.empty()) {
            auto it = snapshot.clipIndexByLabel.find(clipLabel);
            if(it != snapshot.clipIndexByLabel.end()) {
                int idx = it->second;
                if(runtime.activeClip && idx >= 0 &&
                   static_cast<size_t>(idx) < snapshot.clipList.size() &&
                   &snapshot.clipList[idx] != runtime.activeClip) {
                    for(size_t i = 0; i < snapshot.clipList.size(); ++i) {
                        if(&snapshot.clipList[i] == runtime.activeClip &&
                           snapshot.clipList[i].label == clipLabel) {
                            idx = static_cast<int>(i);
                            break;
                        }
                    }
                }
                if(idx >= 0 &&
                   idx < static_cast<int>(snapshot.clipList.size()) &&
                   !snapshot.clipList[static_cast<size_t>(idx)]
                        .layerList.empty()) {
                    layerList =
                        &snapshot.clipList[static_cast<size_t>(idx)].layerList;
                    runtime.layerDependencies = snapshot.dependencies &&
                            static_cast<size_t>(idx) <
                                snapshot.dependencies->clipLayers.size()
                        ? snapshot.dependencies
                              ->clipLayers[static_cast<size_t>(idx)]
                        : nullptr;
                }
            }
        }

        if(!layerList || layerList->empty()) {
            layerList = &snapshot.layerList;
        }

        if(!layerList || layerList->empty()) {
            runtime.layerDependencies.reset();
            runtime.treeBuilt = true;
            traceEnd("empty-layer-list");
            return;
        }

        // Aligned to Player_buildNodeTree_recursive(player, 0, layerArray) at
        // 0x6B4A6C: iterate the PSB "layer" array by index; every element
        // becomes an independent node (no name-based dedup). Parent for all
        // top-level layers is the synthetic root at index 0.
        for(const auto &layerDict : *layerList) {
            if(!layerDict)
                continue;
            walkTree(layerDict, 0, runtime, snapshot.layerList, resourceManager,
                     ownerPlayer, parentCompletionType);
        }
        if(runtime.layerDependencies &&
           runtime.layerDependencies->layers.size() != runtime.nodes.size())
            runtime.layerDependencies.reset();

        // Aligned to Player_buildNodeTree post-pass (0x6B51F0..0x6B55AC):
        // type==12 nodes with stencilType bit 2 set walk
        // "stencilCompositeMaskLayerList", resolve label→node, and set
        // node+1961 on the referenced mask layers.
        for(auto &node : runtime.nodes) {
            if(node.nodeType != 12 || (node.stencilType & 4) == 0 ||
               !node.psbNode) {
                continue;
            }
            auto maskLayers =
                nodeTreePsbList(node.psbNode, "stencilCompositeMaskLayerList");
            if(!maskLayers) {
                continue;
            }
            for(int i = 0; i < static_cast<int>(maskLayers->size()); ++i) {
                auto label =
                    std::dynamic_pointer_cast<PSB::PSBString>((*maskLayers)[i]);
                if(!label || label->value.empty()) {
                    continue;
                }
                node.stencilCompositeMaskLayerList.push_back(label->value);
                auto it = runtime.nodeLabelMap.find(label->value);
                if(it == runtime.nodeLabelMap.end()) {
                    continue;
                }
                auto &target = runtime.nodes[static_cast<size_t>(it->second)];
                if(target.nodeType == 0 || target.nodeType == 3) {
                    target.stencilCompositeMaskReferenced = true;
                }
            }
        }

        if(auto *stats = krkr::frame_stats::current)
            stats->builtNodes += static_cast<unsigned>(runtime.nodes.size());
        const std::uint64_t shapeAfterBuild = playerTreeShape(runtime);
        const bool structureChanged =
            runtime.lastTreeShapeAtBuild != shapeAfterBuild;
        // A forced child reload can repeat every tick. Keep the full trace,
        // but only repeat the diagnostic when the clip or tree changes.
        if(!runtime.reloadNodeDefaults || structureChanged ||
           runtime.lastTreeLogMotion.lock().get() != &snapshot ||
           runtime.lastTreeLogClip != clipLabel) {
            G_PluginLog.debug(
                "buildNodeTree: clipLabel='{}', rootLayers={}, {} nodes built",
                clipLabel, layerList->size(), runtime.nodes.size());
            runtime.lastTreeLogMotion = runtime.activeMotion;
            runtime.lastTreeLogClip = clipLabel;
        }
        if(runtime.lastTreeShapeAtBuild != 0 &&
           runtime.lastTreeShapeAtBuild != shapeAfterBuild) {
            ++runtime.evaluationGeneration.topology;
        }
        if(structureChanged) {
            ++evaluationInputVersion(runtime.inputVersions,
                                     EvaluationInputKind::Structure);
            ++runtime.resultEpoch;
            runtime.evaluationResultKind = EvaluationResultKind::Invalid;
            runtime.resultFingerprintValid = false;
        }
        runtime.indexedNodeTypes = 0;
        for(size_t i = 1; i < runtime.nodes.size(); ++i) {
            const auto type = static_cast<unsigned>(runtime.nodes[i].nodeType);
            if(type < 32)
                runtime.indexedNodeTypes |= 1u << type;
        }
        runtime.allChildrenBoundAtBuild =
            std::all_of(runtime.motionSubNodeIndices.begin(),
                        runtime.motionSubNodeIndices.end(), [&](int i) {
                            return runtime.nodes[i].getChildPlayer() != nullptr;
                        });
        runtime.indexedNodeCount = runtime.nodes.size();
        runtime.lastTreeShapeAtBuild = shapeAfterBuild;
        runtime.treeBuilt = true;
        traceEnd("built");
    }

} // namespace motion::detail
