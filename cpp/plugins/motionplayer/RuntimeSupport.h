//
// Internal helpers for motionplayer/emoteplayer runtime state.
//
#pragma once
#include "../../core/common/MotionMesh.h"

#include <cstdlib>

#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <spdlog/fmt/fmt.h>

#include "tjs.h"
#include "psbfile/PSBFile.h"
#include "BlinkControl.h"
#include "EmoteTween.h"
#include "FrameDiagnostics.h"
#include "PhysicsControl.h"
#include "MotionNode.h"

class tTVPBaseBitmap;

namespace motion {
    class SourceCache;
    class Player;
} // namespace motion

namespace motion::detail {

    struct CharacterProjectionCache;
    struct CharacterSamples;

    struct VariableFrameInfo {
        std::string label;
        double value = 0.0;
    };

    struct VariableControllerBinding {
        int type = -1;
        int index = -1;
        std::string source;
        std::string role;
    };

    // One eye controller that blinks on its own; see BlinkControl.h.
    struct EyeBlinkBinding {
        std::string label;
        double openFrame = 0.0;
        BlinkConfig blink;
    };

    // Unlabeled hit test: does (x, y) fall inside the rect scaled by the root
    // node? Same inclusive bounds the EmotePlayer facade uses for contains();
    // non-positive extents yield an empty range and return false.
    bool pointInsideScaledRect(double x, double y, double left, double top,
                               double width, double height);

    struct SelectorControlOption {
        std::string label;
        double offValue = 0.0;
        double onValue = 0.0;
    };

    struct SelectorControlBinding {
        std::string label;
        std::vector<SelectorControlOption> options;
    };

    struct FixedControllerOutputBinding {
        std::string label;
        int type = -1;
        int index = -1;
        std::string role;
    };

    struct ClampControlBinding {
        int type = 0;
        std::string varLr;
        std::string varUd;
        double minValue = 0.0;
        double maxValue = 0.0;
    };

    struct TimelineControlFrame {
        double time = 0.0;
        bool isTypeZero = true;
        float value = 0.0f;
        double easingWeight = 1.0;
        bool hasContent = false;
        double easing = 0.0;
    };

    struct TimelineControlTrack {
        std::string label;
        // Aligned to libkrkr2.so sub_66FC5C byte at track+8:
        // set when label is present in instantVariableList (player+0x4F8).
        bool instantVariable = false;
        std::vector<TimelineControlFrame> frames;
        // 装载期预计算。帧按时间非递减时，sample 用二分查找定位当前键；
        // lastContentBefore[i] 是索引 i 之前最后一个有内容键的索引。
        bool sortedByTime = false;
        std::vector<int> lastContentBefore;

        std::optional<double> sample(double time, double initialValue) const;
        void prepareSampleIndex();
    };

    struct TimelineControlBinding {
        std::string label;
        double loopBegin = -1.0;
        double loopEnd = -1.0;
        double lastTime = -1.0;
        std::vector<TimelineControlTrack> tracks;

        bool loops() const { return loopBegin >= 0.0 && loopEnd > loopBegin; }
    };

    struct TimelineControlKeyframe {
        float value = 0.0f;
        float duration = 0.0f;
        float weight = 1.0f;
    };

    struct TimelineControlAnimatorState {
        std::deque<TimelineControlKeyframe> queue;
        bool active = false;
        float currentValue = 0.0f;
        float startValue = 0.0f;
        float targetValue = 0.0f;
        float progress = 1.0f;
        float duration = 0.0f;
        float weight = 1.0f;
    };

    // Runtime-owned parameter entry. Aligned to libkrkr2.so's 56-byte
    // Player+384 parameter table populated inside Player_initNonEmoteMotion
    // (0x6B365C) via sub_6B1718 / sub_6B202C.
    struct MotionParameterEntry {
        std::string id;
        bool discretization = false;
        double rangeBegin = 0.0;
        double rangeEnd = 0.0;
        double rangeScale = 1.0;
        double value = 0.0;
        int mode = 0;
    };

    struct MotionClip {
        std::string label;
        std::string owner;
        bool loop = false;
        double loopTime = -1.0; // from PSB; >=0 means loop restart point
        double totalFrames = 0.0;
        // Primary layer storage — PSB array order, duplicates preserved.
        // Aligned to libkrkr2.so Player_buildNodeTree (0x6B51F0) reading
        // "layer" from Player+528 as a TJS Array iterated by index.
        std::vector<std::shared_ptr<const PSB::PSBDictionary>> layerList;
        std::vector<std::string> sourceCandidates;
        // Raw PSB objects retained for Player_initNonEmoteMotion (0x6B365C).
        // The parameter table is intentionally not cached here; it is rebuilt
        // on each player init to mirror libkrkr2.so ownership/lifetime.
        std::shared_ptr<const PSB::PSBDictionary> motionObject;
        std::shared_ptr<const PSB::PSBDictionary> contentObject;
    };

    struct TimelineState {
        std::string label;
        int flags = 0;
        bool playing = false;
        bool loop = false;
        double loopTime =
            -1.0; // from PSB; >=0 means loop, <0 means stop at end
        double totalFrames = 0.0;
        double currentTime = 0.0;
        double blendRatio = 1.0;
        bool wasPlaying = false; // for edge detection in dispatchEvents
        bool controlInitialized = false;
        double controlLastAppliedTime = 0.0;
        std::vector<int> controlFrameCursor;
        std::vector<float> controlTrackValues;
        std::vector<TimelineControlAnimatorState> controlTrackAnimators;
        TimelineControlAnimatorState blendAnimator;
        bool blendAutoStop = false;
        EmoteTween controlBlend;
        std::unordered_map<std::string, double> controlInitialValues;

        std::optional<double>
        sampleControlTrack(const TimelineControlTrack &track) const {
            const auto it = controlInitialValues.find(track.label);
            return track.sample(currentTime,
                                it != controlInitialValues.end() ? it->second
                                                                 : 0.0);
        }
    };

    // Aligned to libkrkr2.so Player_dispatchEvents (0x6C4490):
    // type=0: onAction(param1, param2), type=1: onSync()
    struct MotionEvent {
        int type = 0;
        std::string param1;
        std::string param2;
    };

    // Preorder matches MotionNode indices, including synthetic root 0.
    // Only resource data is shared. No Player, node or parameter pointers.
    struct LayerDependencies {
        struct Layer {
            std::shared_ptr<const PSB::PSBDictionary> source;
            MotionNodeDefaults defaults;
            int parent = -1;
            size_t end = 0; // exclusive subtree end
        };
        std::vector<Layer> layers;
        std::vector<size_t> staticNodes;
        std::vector<size_t> dynamicNodes;
        // Negative slot means an unmarked node, potentially bound by the
        // active clip's default. Only the instance knows its final binding.
        std::unordered_map<int, std::vector<size_t>> consumers;
        bool hasIndirectInputs = false;
    };

    struct MotionDependencies {
        struct Timeline {
            std::string label;
            bool loop;
            double loopTime;
            double totalFrames;
        };
        std::vector<Timeline> timelines;
        std::unordered_map<std::shared_ptr<const PSB::PSBDictionary>,
                           MotionParameterEntry>
            parameters;
        std::shared_ptr<const LayerDependencies> rootLayers;
        std::vector<std::shared_ptr<const LayerDependencies>> clipLayers;
    };

    struct MotionSnapshot {
        std::string path;
        std::shared_ptr<PSB::PSBFile> file;
        std::shared_ptr<const PSB::PSBDictionary> root;
        std::unordered_map<std::string, std::shared_ptr<const PSB::PSBResource>>
            resourcesByPath;
        // 主线程按源名解析图标。只保留该资源视图的几何值，不持有像素或节点。
        struct IconGeometry {
            int width, height;
            double originX, originY;
        };
        std::unordered_map<std::string, IconGeometry> iconGeometry;
        // Only embedded, untinted icons. No Layer, callback or Player here.
        std::unordered_map<std::string, std::shared_ptr<tTVPBaseBitmap>>
            preparedIcons;
        // Dictionary owns the data. Aliasing C++ handles retain the dictionary
        // without creating a strong reference from the data back to its owner.
        std::weak_ptr<tTJSVariant> module;
        tTJSVariant moduleValue() const {
            const auto value = module.lock();
            return value ? *value : tTJSVariant{};
        }
        std::vector<std::string> mainTimelineLabels;
        std::vector<std::string> diffTimelineLabels;
        // metadata.variableList 是否有实际条目（区别于 controlBindings
        // 追加到 variableLabels 的标签）；参考 prepareFrame 的树 tick 只看它。
        bool hasVariableList = false;
        std::vector<std::string> variableLabels;
        std::unordered_map<std::string, bool> loopTimelines;
        std::unordered_map<std::string, double> timelineLoopTimes;
        std::unordered_map<std::string, double> timelineTotalFrames;
        std::unordered_map<std::string, std::pair<double, double>>
            variableRanges;
        std::unordered_map<std::string, std::vector<VariableFrameInfo>>
            variableFrames;
        std::unordered_map<std::string, VariableControllerBinding>
            controllerBindings;
        std::vector<EyeBlinkBinding> eyeBlinkControls;
        // Swing rules, in PSB order; EmotePhysics copies and integrates them.
        std::vector<BustRule> bustRules;
        std::vector<ChainRule> hairRules;
        std::vector<ChainRule> partsRules;
        std::unordered_set<std::string> instantVariableLabels;
        std::unordered_map<std::string, SelectorControlBinding>
            selectorControls;
        std::vector<FixedControllerOutputBinding> fixedControllerOutputs;
        std::vector<ClampControlBinding> clampControls;
        std::vector<std::string> mirrorVariableMatchList;
        // Primary layer storage — PSB array order, duplicates preserved.
        // Aligned to libkrkr2.so Player_buildNodeTree (0x6B51F0) which reads
        // the "layer" TJS Array from Player+528 and iterates by index.
        std::vector<std::shared_ptr<const PSB::PSBDictionary>> layerList;
        std::vector<std::string> sourceCandidates;
        // Primary clip storage — PSB priority[] order preserved.
        // Aligned to libkrkr2.so Player+548 (motion.priority TJSArray stored at
        // 0x6B37D0) + Player+616 (priority[currentIndex].content at 0x6B38FC).
        // Duplicate clip labels are allowed (index-addressable) but the
        // auxiliary label→index map below resolves name-based lookups using
        // last-wins semantics to mirror Player+24 labelMap behaviour.
        std::vector<MotionClip> clipList;
        std::unordered_map<std::string, int> clipIndexByLabel;
        std::unordered_map<std::string, TimelineControlBinding>
            timelineControlByLabel;
        std::vector<std::string> resourceAliases;
        double width = 0.0;
        double height = 0.0;
        // 参考 sdl3/emotefile::_attach（不编译）: MultiCache 复合 PSB 交叉引用
        std::shared_ptr<MotionSnapshot> primarySnapshot;
        std::vector<std::shared_ptr<MotionSnapshot>> attachedSnapshots;
        std::shared_ptr<const MotionDependencies> dependencies;
    };

    MotionParameterEntry readParameterDefaults(
        const std::shared_ptr<const PSB::PSBDictionary> &dictionary);
    void compileMotionDependencies(MotionSnapshot &snapshot);
    void compileLayerDependencies(const MotionSnapshot &snapshot,
                                  MotionDependencies &dependencies);

    // Aligned to libkrkr2.so Player+1296 std::vector<LabelEntry> written by
    // Player_initVariables (0x6CD750). Each entry is 160 bytes in the binary
    // with these observed writes (offsets relative to entry base):
    //   +0   ttstr name   — from entry["scope"], split by ':' and take the
    //                       right half; empty when no scope / no colon.
    //   +24  ttstr label  — from entry["label"].
    //   +68  u8  flag68=1 — observed default (semantics not yet reversed).
    //   +124 u8  flag124=1 — observed default (semantics not yet reversed).
    // Read paths in the binary have not been fully traced; the struct exists
    // so the eager initialisation sequence can land without drifting further.
    struct VariableLabelEntry {
        ttstr name;
        ttstr label;
        bool flag68 = true;
        bool flag124 = true;
    };

    // Suspended continuation for the MotionSubNode phase. The scheduler
    // stores it in its own task frame; children run updateLayers on the same
    // explicit stack instead of recursing from the parent Player.
    using EvaluationPass = krkr::frame_stats::EvaluationPass;
    struct MotionEvaluationPlan;

    struct MotionSubNodeStepState {
        size_t nodeIndex = 1;
        Player *pendingChild = nullptr;
        tTJSVariant pendingChildOwner;
        const EmotePhysics *savedChildAnchorPass = nullptr;
        // P0-B plan cursor: when planUsable, only the cached motion-child
        // slots are visited. The runtime gate expressions remain unchanged.
        const MotionEvaluationPlan *plan = nullptr;
        int planEntry = -1;
        size_t planCursor = 0;
        int pendingChildEntry = -1;
        bool planUsable = false;
        EvaluationPass pass = EvaluationPass::Final;
        const EmotePhysics *anchorRules = nullptr;
    };

    struct ParticleSystemStepState {
        size_t nodeIndex = 1;
        bool inChildPass = false;
        int particleIndex = 0;
        int particleCount = 0;
        Player *pendingChild = nullptr;
        tTJSVariant pendingChildOwner;
        const EmotePhysics *savedChildAnchorPass = nullptr;
        const MotionEvaluationPlan *plan = nullptr;
        int planEntry = -1;
        size_t planCursor = 0;
        bool planUsable = false;
        EvaluationPass pass = EvaluationPass::Final;
        const EmotePhysics *anchorRules = nullptr;
    };

    struct EvaluationGeneration {
        std::uint64_t topology = 0;
        std::uint64_t resource = 0;
        std::uint64_t physicsRules = 0;
    };

    enum class EvaluationResultKind : std::uint8_t {
        Invalid = 0,
        AnchorOnly = 1,
        Final = 2,
    };

    // P0-C input-version categories. They are independent from transient node
    // flags and from the sticky legacy _emoteDirty latch. Effective versions
    // are compared when deciding whether to reuse a completed Final result.
    enum class EvaluationInputKind : std::uint8_t {
        Structure = 0,
        Resource,
        Timeline,
        Parameter,
        Transform,
        Geometry,
        Visibility,
        Physics,
        Count,
    };
    inline constexpr unsigned kEvaluationInputKindCount =
        static_cast<unsigned>(EvaluationInputKind::Count);

    struct EvaluationInputVersions {
        std::array<std::uint64_t, kEvaluationInputKindCount> values{};
        bool operator==(const EvaluationInputVersions &other) const noexcept {
            return values == other.values;
        }
        bool operator!=(const EvaluationInputVersions &other) const noexcept {
            return !(*this == other);
        }
    };

    inline std::uint64_t &
    evaluationInputVersion(EvaluationInputVersions &versions,
                           EvaluationInputKind kind) noexcept {
        return versions.values[static_cast<size_t>(kind)];
    }

    struct MotionEvaluationPlanEntry {
        // Binding fields. playerId/resourceStamp may change without rebuilding
        // the topology plan (reset+build of the same shape, or a same-shape
        // child Player replacement).
        std::uint64_t playerId = 0;
        int parentEntry = -1;
        int depth = 0;
        int edge = 0; // 0=root, 1=motion child; particle children are dynamic
        int parentNodeIndex = -1; // owning type=3 node in the parent Player
        int siblingOrdinal = 0;
        std::uint64_t treeShape = 0;
        std::uint64_t resourceStamp = 0;
        std::uint64_t physicsStamp = 0;
        // Ordered motion-child entries (indices into plan.entries). Particle
        // children are not frozen into the plan; the scheduler enumerates the
        // live particle array when it inserts dynamic child tasks.
        std::vector<int> motionChildEntries;
        std::vector<int> particleGroupNodeIndices;
    };

    struct MotionEvaluationPlan {
        EvaluationGeneration generation;
        // topologyKey folds only structural fields (parent links, node slots,
        // sibling order, tree shape, particle group indices); player identity
        // and resource/physics generations live in the other keys.
        std::uint64_t topologyKey = 0;
        std::uint64_t resourceKey = 0;
        std::uint64_t physicsKey = 0;
        std::uint64_t shape = 0;
        std::uint64_t resourceStamp = 0;
        std::uint64_t physicsStamp = 0;
        std::vector<MotionEvaluationPlanEntry> entries;
        bool hasParticleGroups = false;
    };

    struct PlayerRuntime {
        std::unordered_map<std::string, std::shared_ptr<MotionSnapshot>>
            motionsByKey;
        // Aligned to libkrkr2.so player+656: SourceCache object variant.
        motion::SourceCache *sourceCacheNative = nullptr;
        tTJSVariant sourceCacheObject;
        void invalidateSources();
        std::shared_ptr<MotionSnapshot> activeMotion;
        std::unordered_map<std::string, TimelineState> timelines;
        std::vector<std::string> playingTimelineLabels;
        std::unordered_map<std::string, tjs_int> layerIdsByName;
        std::unordered_map<tjs_int, std::string> layerNamesById;
        tjs_int nextLayerAbsolute = 1;
        struct LayerRenderState {
            tjs_int layerId = 0;
            bool clipEnabled = true;
            bool initialized = false;
            bool isDirty = false;
            tjs_int absolute = 0;
            tjs_int hitThreshold = 256;
            tTJSVariant layerObject;
            tTJSVariant layerGetter;
            std::array<float, 4> clipRect{ 0.f, 0.f, 0.f, 0.f };
            std::array<float, 4> worldRect{ 0.f, 0.f, 0.f, 0.f };
            std::array<float, 4> localRect{ 0.f, 0.f, 0.f, 0.f };
            std::array<std::uint32_t, 4> packedColors{ 0xFF808080u, 0xFF808080u,
                                                       0xFF808080u,
                                                       0xFF808080u };
        };
        std::unordered_map<tjs_int, LayerRenderState> renderLayerStates;
        std::vector<tTJSVariant> backgrounds;
        std::vector<tTJSVariant> captions;
        std::unordered_map<std::string, bool> disabledSelectorTargets;
        tTJSVariant lastCanvas;
        tTJSVariant lastViewParam;
        // Aligned to libkrkr2.so player+696: internal render layer consumed by
        // sub_6CE7D8 / sub_6CE938 style post-draw update.
        tTJSVariant internalRenderLayer;
        tTJSVariant surfaceMaskAccumLayer;
        // Reusable work layer for sub_6C4E28-style per-item local clipping.
        tTJSVariant scratchWorkLayer;
        std::array<double, 6> drawAffineMatrix{ 1.0, 0.0, 0.0, 1.0, 0.0, 0.0 };
        tjs_int nextLayerId = 1;
        tjs_int clearColor = 0;
        tjs_int width = 0;
        tjs_int height = 0;
        int alphaOpCounter = 0;
        bool resizable = false;
        bool flip = false;
        bool visible = true;
        double opacity = 1.0;
        double slant = 0.0;
        double zoom = 1.0;
        std::vector<MotionEvent> pendingEvents;
        std::vector<MotionParameterEntry> parameterEntries;
        std::unordered_map<std::string, size_t> parameterEntryById;
        MotionParameterEntry defaultParameterEntry;
        MotionParameterEntry *defaultParameterEntryPtr = nullptr;
        int defaultParameterEntryIndex = -1;
        const MotionClip *activeClip = nullptr;
        bool treeBuilt = false;
        const MotionParameterEntry *boundParameterData = nullptr;
        size_t boundParameterCount = 0;
        size_t boundNodeCount = 0;
        // Only the matching order survives a binding pass. Player pointers,
        // particle membership, entry addresses and values are always live.
        struct ParameterBindingIndex {
            struct Entry {
                std::string id;
                size_t next;
            };
            struct Label {
                std::string name;
                size_t full, suffix;
            };
            std::vector<Entry> entries;
            std::vector<Label> labels;
        };
        ParameterBindingIndex parameterBindings, controlBindings;
        // Persistent node tree for updateLayers pipeline. Aligned to
        // libkrkr2.so Player+200 (std::deque of MotionNode). The constructor
        // creates index 0 as the root node; loaded layer trees append real
        // nodes at indices [1,end) during Player_buildNodeTree (0x6B51F0).
        std::deque<MotionNode> nodes;
        std::shared_ptr<CharacterSamples> characterSamples;
        struct CachedFrame {
            std::weak_ptr<const PSB::PSBDictionary> frame;
            MotionNode::ClipSlot decoded;
        };
        // One entry per non-root slot of the last forced build. A replaced
        // layer must miss even if its label, node index and address recur.
        struct CachedNodeDefaults {
            std::weak_ptr<const PSB::PSBDictionary> layer;
            MotionNodeDefaults defaults;
            // At most the two authored E-mote keys. No player overrides,
            // interpolated fields or selection decisions are kept here.
            std::vector<CachedFrame> frames;
            // Numeric frame references depend on the current root list.
            std::optional<bool> directHasSource;
            std::string label;
            std::weak_ptr<const PSB::PSBDictionary> emoteEdit;
            std::weak_ptr<PSB::PSBList> children;
        };
        std::optional<std::vector<CachedNodeDefaults>> reloadNodeDefaults;
        std::weak_ptr<const PSB::PSBDictionary> reloadVariableRoot;
        std::weak_ptr<const MotionSnapshot> lastTreeLogMotion;
        std::string lastTreeLogClip;
        std::shared_ptr<const LayerDependencies> layerDependencies;
        // Shadow prediction only. No evaluation or side effects are skipped.
        struct DirtyPrediction {
            std::vector<std::pair<double, int>> parameters;
            std::vector<unsigned char> nodes;
            EvaluationInputVersions versions;
            EvaluationGeneration generation;
        };
        std::optional<DirtyPrediction> dirtyPrediction;
        // Aligned to libkrkr2.so Player+1296 std::vector<LabelEntry>.
        // Populated eagerly by Player_initVariables (0x6CD750) right after
        // buildNodeTree on the play / setMotion path.
        std::vector<VariableLabelEntry> variableLabelEntries;
        // Node label → index map. Aligned to binary's std::map<ttstr,int> at
        // player+24. Populated during recursive build with last-write-wins
        // assignment, queried by sub_6F2228 equivalent.
        std::map<std::string, int> nodeLabelMap;
        std::vector<int> motionSubNodeIndices;
        // Node order across both child kinds. Particle membership stays live.
        std::vector<int> parameterChildNodeIndices;
        // 锚点缓存按规则标签比较，节点树改动时主动失效。
        // 子播放器按索引动态获取，不能跨运行时复用缓存。
        struct PhysicsAnchorCache {
            struct Hit {
                int ruleIndex = 0;
                int nodeIndex = 0;
            };
            std::vector<std::string> labels;
            std::vector<Hit> hits;
            // Unlike hits, geometry needs every occurrence of a label.
            std::vector<int> closureNodes;
            std::vector<int> cameraNodes;
            bool closureReady = false;
            bool valid = false;
            void invalidate() noexcept { valid = false; }
        };
        PhysicsAnchorCache physicsAnchorCache;
        const PhysicsAnchorCache &
        ensurePhysicsAnchorCache(const EmotePhysics &anchors);
        // Suspended state for prepareRenderItems. One Player owns at most one
        // active prepare pass; a child Player swaps in its own runtime state.
        struct RenderPrepareState {
            bool initialized = false;
            bool childInherited = false;
            bool firstPassDone = false;
            bool awaitingChild = false;
            bool insideParticle = false;
            bool nodeChildrenReady = false;
            bool finished = false;
            size_t nodeIndex = 0;
            int particleIndex = 0;
            Player *pendingChild = nullptr;
            size_t pendingNodeIndex = 0;
            std::unordered_set<int> requiredGroupNodeIndices;
        };
        RenderPrepareState renderPrepareState;
        EvaluationGeneration evaluationGeneration;
        EvaluationResultKind evaluationResultKind =
            EvaluationResultKind::Invalid;
        std::shared_ptr<MotionEvaluationPlan> evaluationPlan;
        std::uint64_t lastTreeShapeAtBuild = 0;
        // 建树后节点序号、类型、父子关系和标签固定。原生子实例仍可能失效。
        size_t indexedNodeCount = 0;
        std::uint32_t indexedNodeTypes = 0;
        bool allChildrenBoundAtBuild = false;
        bool hasNodeIndex() const {
            return treeBuilt && indexedNodeCount &&
                indexedNodeCount == nodes.size();
        }
        bool mayHaveNodeType(unsigned type) const {
            return !hasNodeIndex() || (indexedNodeTypes & (1u << type)) != 0;
        }
        std::uint64_t evaluationTreeShape() const;
        // P0-C input versions and the snapshot consumed by the last completed
        // Final evaluation.
        EvaluationInputVersions inputVersions;
        EvaluationInputVersions resultVersions;
        std::uint64_t resultEpoch = 0;
        std::uint64_t lastResultEpoch = 0;
        std::uint64_t resultSerial = 0;
        std::uint64_t resultStateFingerprint = 0;
        bool resultFingerprintValid = false;
        EvaluationPass activeEvaluationPass = EvaluationPass::Final;
        const EmotePhysics *activeAnchorRules = nullptr;
        // P0-D: nodes that the PhysicsAnchor prepass still needs to update for
        // camera constraints and anchor centers. Empty in Final/full passes.
        std::vector<std::uint8_t> anchorClosureMask;
        bool anchorClosureActive = false;
        bool evaluationInProgress = false;
        bool hasHeldVisualMesh = false;
        // Per-process stable diagnostic identity (creation order), used by
        // opt-in tree/random/evaluation traces and child state dumps.
        std::uint64_t debugPlayerId = 0;
        std::uint64_t debugParentPlayerId = 0;

        // Native render-item fields from the anonymous 0x1B0 item built by
        // libkrkr2.so 0x6C2334 and consumed in-place by 0x6C4E28 / 0x6C7440.
        // These fields intentionally keep the native write lifecycle: +21 and
        // +216..228 are not blanket-cleared every frame.
        struct NativeRenderItemFields {
            bool rawFlag16 = false; // original item +16 = node+201
            bool skipFlag0 =
                false; // original render item +17 (0x6C2334 / 0x6C7440)
            bool skipFlag1 =
                false; // original render item +18 (0x6C2334 / 0x6C7440)
            bool drawFlag = false; // original render item +19
            bool rawFlag20 = false; // original item +20, set by sub_6C4E28
                                    // requireLayerId path
            bool rawFlag21 = false; // original item +21, drawable clip valid
                                    // after sub_6C4E28
            std::uint8_t stencilMaskRef = 0; // original item +22
            std::uint8_t stencilWriteRef = 0; // original item +23
            std::array<float, 4> paintBox{ 0.f, 0.f, 0.f,
                                           0.f }; // item+184..196
            std::array<float, 4> viewport{ 1.f, 1.f, -1.f,
                                           -1.f }; // item+200..212
            std::array<int, 4> clipRect{ 0, 0, 0, 0 }; // item+216..228
            std::array<int, 4> dirtyRect{ 0, 0, 0, 0 };
            int opacity = 255; // item+232
            // item+244 in libkrkr2.so sub_6C2334 @ 0x6C2A90 — stencil/composite
            // flags copied from node.stencilType; consumed by sub_6C7440 alpha
            // mask path `(item+244 & 4)` / `(item+244 & 3)==1`.
            int stencilComposite = 0;
        };

        struct RenderItemNativeFieldLifetime {
            bool rawFlag20 = false;
            bool rawFlag21 = false;
            std::array<int, 4> clipRect{ 0, 0, 0, 0 };
            std::array<int, 4> dirtyRect{ 0, 0, 0, 0 };
            std::array<float, 8> localCorners{};
            std::vector<float> localMeshPoints;
            std::shared_ptr<const std::vector<float>> deferredMesh;
        };

        struct PreparedRenderItem : NativeRenderItemFields {
            // Preparation order precedes each child's and the root's stable
            // sort. Neither a vector address nor a layer id alone is stable.
            size_t preparationOrder = 0;
            struct PreviousCommand {
                bool valid = false;
                size_t position = 0;
                std::uint64_t revision = 0;
                int blend = 0, opacity = 0, stencil = 0;
                int meshType = 0, divX = 0, divY = 0;
                std::array<std::uint32_t, 4> colors{};
                std::array<int, 4> clip{};
                std::array<float, 8> corners{};
                std::vector<float> worldMesh;
            } previous;
            krkr::mesh::Projection gpuProjection;
            bool gpuLocalMesh = false;
            int nodeIndex = 0;
            tTJSVariant srcRef;
            std::string sourceKey;
            bool hasOwnSource = false;
            bool groupOnly = false;
            bool topLevelList = true;
            bool groupList = false;
            bool selfSeedChildList = false;
            PlayerRuntime *nativeLifetimeOwner = nullptr;
            std::weak_ptr<PlayerRuntime> nativeOwner;
            int nativeLifetimeKey = 0;
            double sortKey = 0.0;
            int blendMode = 16;
            tTJSVariant contextVariant; // original item +248 (player+1012 copy)
            std::array<float, 8> corners{};
            std::array<float, 8> localCorners{};
            std::array<std::uint32_t, 4> packedColors{ 0xFF808080u, 0xFF808080u,
                                                       0xFF808080u,
                                                       0xFF808080u };
            bool hasViewport = false;
            int coordinateMode = 0;
            int objTriPriority = 0;
            int visibleAncestorIndex = -1;
            int meshDivX = 0;
            int meshDivY = 0;
            int meshType = 0;
            std::vector<float> meshPoints;
            std::shared_ptr<const std::vector<float>> projectedMesh;
            const std::vector<float> &worldPoints() const {
                return projectedMesh ? *projectedMesh : meshPoints;
            }
            std::vector<float> localMeshPoints;
            // sdl3 精确遮罩：上游 type12 祖先引用的 (runtime, nodeIndex)
            std::vector<std::pair<const void *, int>> surfaceMaskRefs;
            int layerId = 0;
            int layerId2 = 0;
            PreparedRenderItem *parentItem =
                nullptr; // semantic mapping of item +264
            std::vector<PreparedRenderItem *>
                childItems; // semantic mapping of item +24
            tTJSVariant leafLayer; // item+304 variant
            tTJSVariant composedLayer; // item+324 variant
            std::array<int, 4> builtRect{ 0, 0, 0, 0 };
            bool leafBuilt = false;
            bool composedBuilt = false;
            bool executedDirect = false;
        };
        std::vector<PreparedRenderItem> retiredRenderItems;
        std::vector<size_t> retiredByOrder;
        size_t nextRetiredItem = 0;
        std::shared_ptr<CharacterProjectionCache> characterProjections;
        void resetMotionCaches() {
            reloadNodeDefaults.reset();
            reloadVariableRoot.reset();
            lastTreeLogMotion.reset();
            lastTreeLogClip.clear();
            parameterBindings = {};
            controlBindings = {};
            layerDependencies.reset();
            dirtyPrediction.reset();
            characterProjections.reset();
            retiredRenderItems.clear();
            retiredByOrder.clear();
        }
        std::vector<PreparedRenderItem> preparedRenderItems; // player+936/944
        bool preparedHasSurfaceMasks = false;
        // The main list indexes preparedRenderItems. Groups use childItems.
        std::vector<PreparedRenderItem *> preparedRenderItemsTopLevel;
        std::unordered_map<int, RenderItemNativeFieldLifetime>
            renderItemNativeFieldLifetimeByNode;

        // Aligned to libkrkr2.so Player_playImpl (0x6B2284):
        // PSB root "type" field: 0=non-emote (motion), 1=emote
        bool isEmoteMode = false;
        bool emoteDiagLogged = false;
        bool emoteFirstEvalDiagLogged = false;
        std::string emoteDiagMotionPath;
        std::string debugNodesMotionPath;
        std::string cachedParameterMotionPath;
    };

    // e-mote3 PSB type=0 但含 variableList；行为对齐 sdl3 _varList.size()>0
    // 分支。
    inline bool isEmoteLikeMotion(const PlayerRuntime &runtime) {
        return runtime.isEmoteMode ||
            (runtime.activeMotion &&
             !runtime.activeMotion->variableLabels.empty());
    }

    // krkrsdl3 EmotePlayer::progress/prepareFrame: 只有 metadata.variableList
    // 非空时树 tick 才固定为 0、body 时间轴冻结；type=1 但没有 variableList
    // 的 PSB 仍按 clockPassed 播放（之前 isEmoteMode 一并冻结会把动画定在 0
    // 帧）。
    inline bool emoteUsesVariableTimeline(const PlayerRuntime &runtime) {
        return runtime.activeMotion && runtime.activeMotion->hasVariableList;
    }

    // Timeline loop wrap aligned to libkrkr2.so Player_progress_inner
    // (0x6C106C). Returns false when playback should stop. Guards degenerate
    // loopTime >= totalFrames configs that would otherwise spin forever.
    inline bool wrapTimelineCurrentTime(double &currentTime, double totalFrames,
                                        double loopTime) {
        if(totalFrames <= 0.0 || currentTime < totalFrames) {
            return true;
        }
        if(loopTime < 0.0) {
            currentTime = totalFrames;
            return false;
        }
        if(loopTime >= totalFrames) {
            currentTime = totalFrames;
            return false;
        }
        int guard = 0;
        while(currentTime >= totalFrames && ++guard < 1024) {
            currentTime = currentTime + loopTime - totalFrames;
        }
        if(currentTime >= totalFrames) {
            currentTime = totalFrames;
            return false;
        }
        return true;
    }

    inline double wrapTimelineCurrentTimeValue(double time, double totalFrames,
                                               double loopEnd) {
        if(totalFrames <= 0.0 || time < totalFrames) {
            return time;
        }
        if(loopEnd < 0.0 || loopEnd >= totalFrames) {
            return totalFrames;
        }
        int guard = 0;
        while(time >= totalFrames && ++guard < 1024) {
            time = time - totalFrames + loopEnd;
        }
        return time >= totalFrames ? totalFrames : time;
    }

    void ensureRootNode(PlayerRuntime &runtime);
    void resetNodeTreeKeepRoot(PlayerRuntime &runtime);

    // Diagnostic topology fingerprint: node count, indices, parent links,
    // node types, labels and mesh topology. Resource/content changes that
    // leave the tree shape intact keep this value unchanged.
    std::uint64_t playerTreeShape(const PlayerRuntime &runtime);
    std::uint64_t nextPlayerDebugId();
    std::shared_ptr<PlayerRuntime> makePlayerRuntime();

    std::string narrow(const ttstr &value);
    ttstr widen(const std::string &value);

    std::vector<ttstr> buildMotionLookupCandidates(const ttstr &name);
    bool resolveExistingPath(const std::vector<ttstr> &candidates,
                             ttstr &resolved);
    void appendEmbeddedSourceCandidates(const MotionSnapshot &snapshot,
                                        const std::string &source,
                                        std::vector<ttstr> &candidates);

    // Resolve PSB layer/node reference: inline dict or index into root
    // layerList (参考 sdl3 emotenode children / emotemotion layer[]).
    std::shared_ptr<const PSB::PSBDictionary> resolveLayerDictionaryReference(
        const std::shared_ptr<PSB::IPSBValue> &item,
        const std::vector<std::shared_ptr<const PSB::PSBDictionary>>
            &layerList);

    // MultiCache composite: merge attached PSB resources into primary snapshot
    // (参考 sdl3 emotefile::_attach resource lookup).
    void mergeAttachedSnapshotResources(MotionSnapshot &primary,
                                        const MotionSnapshot &attached);

    // Picks the dictionary that carries the control lists: e-mote 3 puts them
    // under "metadata", older exports keep them under "metadata/base".
    std::shared_ptr<const PSB::PSBDictionary> resolveControlMetadataSource(
        const std::shared_ptr<const PSB::PSBDictionary> &metadata,
        const std::shared_ptr<const PSB::PSBDictionary> &base);

    // Fills snapshot.eyeBlinkControls from the "eyeControl" metadata list;
    // exposed so the selection policy can be tested without a full PSB file.
    void collectEyeBlinkMetadata(
        const std::shared_ptr<const PSB::PSBDictionary> &source,
        MotionSnapshot &snapshot);

    // Fills the swing rules from bustControl / hairControl / partsControl.
    void collectPhysicsMetadata(
        const std::shared_ptr<const PSB::PSBDictionary> &source,
        MotionSnapshot &snapshot);

    // Reads a layer's "mesh"/"bp" control net: 16 control points × 2 floats,
    // row-major. Returns false when the layer carries no usable net, which is
    // the common case for plain (non meshTransform) layers.
    bool
    readMeshControlNet(const std::shared_ptr<const PSB::PSBDictionary> &layer,
                       std::array<float, 32> &out);

    std::shared_ptr<MotionSnapshot> loadMotionSnapshot(const ttstr &path,
                                                       tjs_int decryptSeed);
    std::shared_ptr<MotionSnapshot>
    prepareMotionSnapshot(const ttstr &path,
                          const std::shared_ptr<PSB::PSBFile> &file);
    size_t prepareEmbeddedIcon(MotionSnapshot &snapshot, const std::string &key,
                               size_t remainingBytes);
    tTJSVariant loadPSBVariant(const ttstr &path, tjs_int decryptSeed);

    void
    registerModuleSnapshot(const tTJSVariant &module,
                           const std::shared_ptr<MotionSnapshot> &snapshot);
    std::shared_ptr<MotionSnapshot>
    lookupModuleSnapshot(const tTJSVariant &module);
    void unregisterModuleSnapshot(const tTJSVariant &module);

    tTJSVariant makeArray(const std::vector<tTJSVariant> &items);
    tTJSVariant makeDictionary(
        const std::vector<std::pair<std::string, tTJSVariant>> &entries);
    std::vector<tTJSVariant>
    stringsToVariants(const std::vector<std::string> &values);

    void
    primeTimelineStates(std::unordered_map<std::string, TimelineState> &states,
                        const MotionSnapshot &snapshot);
    void restoreTimelineDefaults(
        std::unordered_map<std::string, TimelineState> &states,
        const MotionDependencies &dependencies);
    void predictDirtyNodes(PlayerRuntime &runtime);

    // Collapses per-frame/per-item diagnostics into one line per key, emitted
    // when the motion ends or the player goes away. Per-frame logging under
    // KRKR2_MOTION_DEBUG_RECT produced thousands of interleaved lines that
    // were neither readable nor cheap.
    class MotionDebugAggregate {
    public:
        struct Entry {
            long long count = 0;
            std::string first;
            std::string last;
        };

        // Flushes automatically once a session has swallowed this many
        // notes, so a long-running scene still emits a summary.
        static constexpr long long kVolumeCap = 4096;

        void note(const std::string &key, std::string detail,
                  const std::string &motionPath = {});
        void flush(const char *reason, const std::string &motionPath);
        [[nodiscard]] size_t size() const { return _entries.size(); }
        void clear() { _entries.clear(); }

    private:
        std::map<std::string, Entry> _entries;
        long long _total = 0;
    };

    // Null unless KRKR2_MOTION_DEBUG_RECT is set, so call sites stay one line
    // and build no strings when the switch is off.
    MotionDebugAggregate *motionDebugAggregate();

    // Scan PSB layer tree for action/sync events between prevTime and newTime.
    // Aligned to libkrkr2.so: updateLayers queues events during tree
    // evaluation.
    void scanLayerActions(const MotionSnapshot &snapshot, double prevTime,
                          double newTime, std::vector<MotionEvent> &events);

} // namespace motion::detail
