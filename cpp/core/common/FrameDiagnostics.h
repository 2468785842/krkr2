#pragma once
#include "EnvSwitch.h"
#include "ResourceDiagnostics.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// 只统计当前窗口主线程。计时区间可以嵌套，不能把子项加到父项上。
namespace krkr::frame_stats {
    struct Metric {
        unsigned calls = 0;
        std::int64_t ns = 0;
    };

    // Frame-path entries in Player-to-Player evaluation. Query-only entries
    // are listed as well so the literal "no recursion left" claim can be
    // checked without exceptions.
    enum class MotionCallKind : std::uint8_t {
        FrameProgress,
        UpdateLayers,
        EvaluateEmoteLayers,
        AdvanceEmoteFrame,
        AnchorSample,
        CalcBounds,
        PrepareRenderItems,
        AppendPreparedRenderItems,
        BindParameterValue,
        UpdateSwingPhysics,
        HasPhysicsAnchor,
        HitTestLayer,
        GetAllplaying,
        MotionSubNodeStep,
        ParticleChildStep,
        Count,
    };
    inline constexpr unsigned kMotionCallKindCount =
        static_cast<unsigned>(MotionCallKind::Count);
    inline constexpr unsigned kMotionDepthBuckets = 16;

    enum class EvaluationPass : std::uint8_t {
        Final = 0,
        PhysicsAnchor = 1,
        CameraPrepass = 2,
        PhysicsAnchorAndCamera = 3,
    };
    inline constexpr unsigned kEvaluationPassCount = 4;

    struct MotionCounters {
        unsigned calls[kMotionCallKindCount] = {};
        unsigned depth = 0;
        unsigned maxDepth = 0;
        unsigned playerDepth = 0;
        unsigned maxPlayerDepth = 0;
        unsigned depthHistogram[kMotionDepthBuckets] = {};
        unsigned playerDepthHistogram[kMotionDepthBuckets] = {};
        unsigned entries = 0;
        unsigned repeatedEntries = 0;
        unsigned maxPlayerEntries = 0;
        unsigned distinctPlayers = 0;
        std::vector<const void *> playerStack;
        std::unordered_map<const void *, unsigned> playerEntries;

        EvaluationPass currentPass = EvaluationPass::Final;
        unsigned evaluationByPass[kEvaluationPassCount] = {};
    };

    struct GpuCounters {
        unsigned areaAllocs = 0;
        unsigned long long areaAllocBytes = 0;
        unsigned renderPasses = 0, copyPasses = 0, draws = 0;
        unsigned instancedDraws = 0, instances = 0;
        unsigned drawBatchSubmits = 0, uploadBatchSubmits = 0, fenceSubmits = 0;
        unsigned long long uploadBytes = 0, vertexBytes = 0, copyBytes = 0,
                           readbackBytes = 0;
    };

    struct Counters {
        resource_stats::Clock::time_point started =
            resource_stats::Clock::now();
        GpuCounters gpu;
        Metric update, present, submit, wait, commandAcquire, acquire,
            eventWait;
        Metric snapshotBuild, snapshotReplay, blendReplay;
        unsigned presentCommands = 0, blendInstances = 0;
        Metric readbackWait, areaResizeWait, presentWait;
        Metric windowCompose;
        // MotionCompute 直接提交和等待，独立于渲染后端的 submit / wait。
        Metric motionGpuSubmit, motionGpuWait;
        unsigned motionTweenReads = 0, motionChannelReads = 0,
                 motionStateReads = 0;
        unsigned long long motionReadbackBytes = 0;
        unsigned presentDepth = 0, presentReady = 0;
        unsigned long long clearRestoreBytes = 0;
        Metric progress, draw, selection, geometry, tree;
        Metric emoteLogic, emotePrepass, emoteFinal, emoteFinish;
        // 限频时按根播放器统计采样决策，按网格统计实际沿用的结果。
        unsigned visualSamples = 0, visualHolds = 0, visualMeshReuses = 0;
        Metric bind, sla, slaPrepare, slaCommands, slaItem, slaCopy, slaMask,
            slaUpdate;
        // 5a 前置拆解：slaCopy 内部细分（源获取、尺寸调整、网格点构建、
        // 复制调用、落属性）。Timer::calls 即对应次数。
        Metric slaFetch, slaResize, slaMeshBuild, slaCopyCall, slaPost;
        Metric slaMeshCall, meshClear, meshCompute;
        unsigned meshCombinedClears = 0;
        unsigned slaCopiedItems = 0, slaAffineItems = 0, slaMeshItems = 0;
        unsigned slaDirectGrids = 0;
        // 5a 复制缓存命中次数：跳过 setSize 与 AffineCopy/MeshCopy，但仍
        // 由逐项循环写位置/类型/可见性/透明度。
        unsigned slaReusedItems = 0;
        // 5a 遮罩结果缓存命中次数：遮罩层内容代次与相对偏移未变时跳过
        // 重建遮罩层与 MaskAlpha。
        unsigned slaReusedMaskItems = 0;
        std::int64_t slaSubmitNs = 0, slaWaitNs = 0;
        unsigned engineSteps = 0, playerApi = 0;
        unsigned events = 0, continuous = 0, windowUpdates = 0;
        unsigned players = 0, children = 0, builtNodes = 0;
        unsigned frameProgress = 0, childProgress = 0, zeroChildProgress = 0;
        unsigned nodes = 0, grids = 0, vertices = 0, meshHits = 0;
        unsigned reusedSamples = 0, cleanSamples = 0, reusedAnchors = 0;
        unsigned preparedMotions = 0, preparedIcons = 0;
        unsigned bindIndexBuilds = 0, boundEntries = 0, changedBindings = 0;
        unsigned fingerprintSaves = 0;
        unsigned treeResets = 0, findMotionCalls = 0, findMotionReloads = 0;
        Metric forceReload, reloadLookup, reloadReset, reloadTimelines,
            reloadKeys, reloadSetup, reloadParams, reloadTree, reloadVars,
            reloadSync, reloadFinish;
        unsigned reloadNodeHits = 0, reloadNodeMisses = 0;
        unsigned projectionHits = 0, projectionMisses = 0;
        unsigned parallelCharacters = 0, parallelProjectionVertices = 0;
        unsigned parallelEvalRoots = 0, parallelEvalNodes = 0,
                 parallelEvalHits = 0;
        unsigned parallelProjectionRoots = 0, parallelSurfaceBatches = 0,
                 parallelSurfaceNodes = 0;
        unsigned motionDeferred = 0, motionMaterialized = 0,
                 motionBatchLayers = 0, motionBatches = 0;
        unsigned retainedItems = 0, retainedCommands = 0, changedVertices = 0;
        unsigned mergedMeshCells = 0, batchedMeshItems = 0;
        unsigned groupHits = 0, groupStores = 0, groupEvictions = 0;
        unsigned long long groupBytes = 0;
        unsigned planBuilds = 0, planHits = 0, planTopologyRebuilds = 0;
        unsigned planResourceRebinds = 0, planRuleUpdates = 0;
        unsigned resultInvalid = 0, resultAnchorOnly = 0, resultFinal = 0;
        unsigned skipCandidates = 0, skipLayerHits = 0;
        unsigned skipMissNoFinal = 0, skipMissVersions = 0;
        unsigned skipMissFingerprint = 0, skipMissDynamics = 0;
        unsigned skipMissStructure = 0, skipMissSideEffects = 0;
        unsigned skipMissFlags = 0;
        double maxDelta = 0;
        std::unordered_set<const void *> progressed;
        MotionCounters motion;
    };

    inline thread_local Counters *current = nullptr;
    // 1-based engine frame, advanced once per TVPUpdateEngineFrame call. Both
    // the SDL window host and the headless host share this counter.
    inline thread_local std::uint64_t engineFrame = 0;

    class Timer {
        using Clock = std::chrono::steady_clock;
        Metric *metric;
        Clock::time_point start;

    public:
        explicit Timer(Metric Counters::*field) :
            metric(current ? &(current->*field) : nullptr) {
            if(metric) {
                ++metric->calls;
                start = Clock::now();
            }
        }

        ~Timer() {
            if(metric)
                metric->ns +=
                    std::chrono::duration_cast<std::chrono::nanoseconds>(
                        Clock::now() - start)
                        .count();
        }
    };

    template <typename F, typename... Args>
    auto Measure(Metric Counters::*field, F function, Args &&...args) {
        Timer timer(field);
        return function(std::forward<Args>(args)...);
    }

    // Tracks call counts, nesting depth and per-Player re-entry for one
    // argument-order-preserving wrapper. Null `stats` means diagnostics are
    // disabled and the guard costs one branch.
    class MotionCallGuard {
        Counters *stats = nullptr;
        MotionCallKind kind;
        bool pushedPlayer = false;

    public:
        MotionCallGuard(MotionCallKind value, const void *player) :
            kind(value) {
            if(!current)
                return;
            stats = current;
            auto &motion = stats->motion;
            ++motion.calls[static_cast<unsigned>(kind)];
            ++motion.entries;
            ++motion.depth;
            if(motion.depth > motion.maxDepth)
                motion.maxDepth = motion.depth;
            const unsigned depthBucket = motion.depth < kMotionDepthBuckets
                ? motion.depth
                : kMotionDepthBuckets - 1;
            ++motion.depthHistogram[depthBucket];
            if(player) {
                auto [it, inserted] = motion.playerEntries.emplace(player, 0u);
                if(inserted) {
                    ++motion.distinctPlayers;
                } else {
                    // Same Player re-entered during this frame (siblings or a
                    // second pass); this is distinct from recursive nesting.
                    ++motion.repeatedEntries;
                }
                ++it->second;
                if(it->second > motion.maxPlayerEntries)
                    motion.maxPlayerEntries = it->second;
                if(!motion.playerStack.empty() &&
                   motion.playerStack.back() == player) {
                    // Same Player continuing its own evaluation: the player
                    // nesting depth does not change.
                } else {
                    motion.playerStack.push_back(player);
                    pushedPlayer = true;
                }
                motion.playerDepth =
                    static_cast<unsigned>(motion.playerStack.size());
                if(motion.playerDepth > motion.maxPlayerDepth)
                    motion.maxPlayerDepth = motion.playerDepth;
                const unsigned playerBucket =
                    motion.playerDepth < kMotionDepthBuckets
                    ? motion.playerDepth
                    : kMotionDepthBuckets - 1;
                ++motion.playerDepthHistogram[playerBucket];
            }
        }

        ~MotionCallGuard() {
            if(!stats)
                return;
            auto &motion = stats->motion;
            if(pushedPlayer && !motion.playerStack.empty())
                motion.playerStack.pop_back();
            motion.playerDepth =
                static_cast<unsigned>(motion.playerStack.size());
            if(motion.depth > 0)
                --motion.depth;
        }

        MotionCallGuard(const MotionCallGuard &) = delete;
        MotionCallGuard &operator=(const MotionCallGuard &) = delete;
    };

    class EvaluationPassGuard {
        Counters *stats = nullptr;
        EvaluationPass previous = EvaluationPass::Final;

    public:
        explicit EvaluationPassGuard(EvaluationPass pass) {
            if(!current)
                return;
            stats = current;
            previous = stats->motion.currentPass;
            stats->motion.currentPass = pass;
        }

        ~EvaluationPassGuard() {
            if(stats)
                stats->motion.currentPass = previous;
        }

        EvaluationPassGuard(const EvaluationPassGuard &) = delete;
        EvaluationPassGuard &operator=(const EvaluationPassGuard &) = delete;
    };

    inline void NoteEvaluationPass(EvaluationPass pass) {
        if(current)
            ++current->motion.evaluationByPass[static_cast<unsigned>(pass)];
    }

    inline void AppendHistogram(std::string &out, const unsigned *buckets) {
        for(unsigned i = 1; i < kMotionDepthBuckets; ++i) {
            if(buckets[i] == 0)
                continue;
            if(!out.empty())
                out += ",";
            out += std::to_string(i);
            out += ":";
            out += std::to_string(buckets[i]);
        }
        if(out.empty())
            out = "0";
    }

    // Shared report: existing [frame-stats] fields keep their names/order so
    // earlier CSV comparisons remain valid; the new per-frame recursion and
    // pass counters go to a separate [motion-stats] line.
    inline void ReportCounters(std::FILE *out, long long frame,
                               const Counters &s) {
        using namespace resource_stats;
        const double totalUs =
            std::chrono::duration<double, std::micro>(Clock::now() - s.started)
                .count();
        const auto &m = s.motion;
        const auto &g = s.gpu;
        const auto waitCalls = s.wait.calls + s.presentWait.calls +
            s.readbackWait.calls + s.areaResizeWait.calls;
        const auto waitNs = s.wait.ns + s.presentWait.ns + s.readbackWait.ns +
            s.areaResizeWait.ns;
        std::fprintf(
            out,
            "[frame-stats] frame=%lld update_us=%.0f present_us=%.0f "
            "event_wait_us=%.0f "
            "engine_steps=%u player_api=%u events=%u continuous=%u "
            "window_updates=%u "
            "progress=%u distinct=%zu max_dt=%.3f progress_us=%.0f "
            "draw=%u draw_us=%.0f "
            "players=%u children=%u frame_progress=%u child_steps=%u "
            "zero_child_steps=%u "
            "trees=%u built_nodes=%u tree_us=%.0f selection_passes=%u "
            "nodes=%u selection_us=%.0f "
            "geometry_us=%.0f grids=%u vertices=%u mesh_hits=%u "
            "submits=%u submit_us=%.0f waits=%u wait_us=%.0f "
            "command_acquires=%u command_acquire_us=%.0f "
            "acquire_us=%.0f render_passes=%u copy_passes=%u gpu_draws=%u "
            "instanced_draws=%u instances=%u "
            "draw_batch_submits=%u upload_batch_submits=%u fence_submits=%u "
            "upload_bytes=%llu vertex_bytes=%llu copy_bytes=%llu "
            "readback_bytes=%llu readback_waits=%u readback_wait_us=%.0f "
            "area_resize_waits=%u area_resize_wait_us=%.0f "
            "area_allocs=%u area_alloc_bytes=%llu frame_total_us=%.0f "
            "storage_read_us=%.0f xp3_decompress_us=%.0f image_decode_us=%.0f "
            "image_cache_hits=%llu image_cache_misses=%llu "
            "async_queue_size=%llu "
            "async_pending_bytes=%llu preload_duplicates=%llu "
            "preload_skipped=%llu "
            "image_cache_limit=%llu image_cache_bytes=%llu "
            "async_merged=%llu async_completed=%llu async_upload_bytes=%llu "
            "async_pool_png=%llu kag_queued=%llu kag_ready=%llu kag_used=%llu "
            "kag_discarded=%llu present_depth=%u present_ready=%u "
            "present_waits=%u present_wait_us=%.0f clear_restore_bytes=%llu "
            "present_commands=%u snapshot_build_us=%.3f "
            "snapshot_replay_us=%.3f blend_instances=%u blend_commands=%u "
            "blend_replay_us=%.3f window_compositions=%u "
            "window_compose_us=%.3f\n",
            frame, s.update.ns / 1e3, s.present.ns / 1e3, s.eventWait.ns / 1e3,
            s.engineSteps, s.playerApi, s.events, s.continuous, s.windowUpdates,
            s.progress.calls, s.progressed.size(), s.maxDelta,
            s.progress.ns / 1e3, s.draw.calls, s.draw.ns / 1e3, s.players,
            s.children, s.frameProgress, s.childProgress, s.zeroChildProgress,
            s.tree.calls, s.builtNodes, s.tree.ns / 1e3, s.selection.calls,
            s.nodes, s.selection.ns / 1e3, s.geometry.ns / 1e3, s.grids,
            s.vertices, s.meshHits, s.submit.calls, s.submit.ns / 1e3,
            waitCalls, waitNs / 1e3, s.commandAcquire.calls,
            s.commandAcquire.ns / 1e3, s.acquire.ns / 1e3, g.renderPasses,
            g.copyPasses, g.draws, g.instancedDraws, g.instances,
            g.drawBatchSubmits, g.uploadBatchSubmits, g.fenceSubmits,
            g.uploadBytes, g.vertexBytes, g.copyBytes, g.readbackBytes,
            s.readbackWait.calls, s.readbackWait.ns / 1e3,
            s.areaResizeWait.calls, s.areaResizeWait.ns / 1e3, g.areaAllocs,
            g.areaAllocBytes, totalUs, readNs.exchange(0) / 1e3,
            xp3Ns.exchange(0) / 1e3, decodeNs.exchange(0) / 1e3,
            (unsigned long long)hits.exchange(0),
            (unsigned long long)misses.exchange(0),
            (unsigned long long)queued.load(),
            (unsigned long long)pendingBytes.load(),
            (unsigned long long)duplicates.exchange(0),
            (unsigned long long)skipped.exchange(0),
            (unsigned long long)cacheLimit.load(),
            (unsigned long long)cacheBytes.load(),
            (unsigned long long)merged.exchange(0),
            (unsigned long long)completed.exchange(0),
            (unsigned long long)uploadBytes.exchange(0),
            (unsigned long long)poolPng.exchange(0),
            (unsigned long long)kagQueued.exchange(0),
            (unsigned long long)kagReady.exchange(0),
            (unsigned long long)kagUsed.exchange(0),
            (unsigned long long)kagDiscarded.exchange(0), s.presentDepth,
            s.presentReady, s.presentWait.calls, s.presentWait.ns / 1e3,
            s.clearRestoreBytes, s.presentCommands, s.snapshotBuild.ns / 1e3,
            s.snapshotReplay.ns / 1e3, s.blendInstances, s.blendReplay.calls,
            s.blendReplay.ns / 1e3, s.windowCompose.calls,
            s.windowCompose.ns / 1e3);
        std::string depthHistogram;
        AppendHistogram(depthHistogram, m.depthHistogram);
        std::string playerDepthHistogram;
        AppendHistogram(playerDepthHistogram, m.playerDepthHistogram);
        std::fprintf(
            out,
            "[motion-stats] frame=%lld entries=%u calls_fp=%u calls_ul=%u "
            "calls_eel=%u calls_aef=%u calls_anchor=%u calls_bounds=%u "
            "calls_prep=%u calls_append=%u calls_bind=%u calls_physics=%u "
            "calls_has_anchor=%u calls_hit=%u calls_allplaying=%u "
            "calls_motion_child=%u "
            "calls_particle_child=%u max_depth=%u player_max_depth=%u "
            "repeats=%u distinct_players=%u max_player_entries=%u "
            "depth_hist=%s player_depth_hist=%s "
            "eval_final=%u eval_physics_anchor=%u eval_camera_prepass=%u "
            "eval_physics_anchor_and_camera=%u tree_resets=%u find_motion=%u "
            "bind_index_builds=%u bound_entries=%u changed_bindings=%u "
            "fingerprint_saves=%u find_motion_reloads=%u plan_builds=%u "
            "plan_hits=%u "
            "plan_topology_rebuilds=%u plan_resource_rebinds=%u "
            "plan_rule_updates=%u result_invalid=%u result_anchor_only=%u "
            "result_final=%u skip_candidates=%u skip_layer_hits=%u "
            "skip_miss_no_final=%u skip_miss_versions=%u "
            "skip_miss_fingerprint=%u skip_miss_dynamics=%u "
            "skip_miss_structure=%u skip_miss_side_effects=%u "
            "skip_miss_flags=%u bind_us=%.0f sla_us=%.0f sla_prepare_us=%.0f "
            "sla_commands_us=%.0f sla_items=%u sla_item_us=%.0f sla_copies=%u "
            "sla_copy_us=%.0f sla_mask_us=%.0f sla_update_us=%.0f "
            "sla_submit_us=%.0f sla_wait_us=%.0f "
            "sla_fetch_us=%.0f sla_resize_us=%.0f sla_mesh_build_us=%.0f "
            "sla_copy_call_us=%.0f sla_post_us=%.0f sla_copied_items=%u "
            "sla_mesh_call_us=%.0f mesh_clear_us=%.0f mesh_compute_us=%.0f "
            "mesh_combined_clears=%u "
            "sla_affine_items=%u sla_mesh_items=%u sla_reused_items=%u "
            "sla_reused_mask_items=%u force_reloads=%u force_reload_us=%.0f "
            "reload_lookup_us=%.0f reload_reset_us=%.0f "
            "reload_timelines_us=%.0f "
            "reload_keys_us=%.0f reload_setup_us=%.0f reload_params_us=%.0f "
            "reload_tree_us=%.0f reload_vars_us=%.0f reload_sync_us=%.0f "
            "reload_finish_us=%.0f reload_node_hits=%u reload_node_misses=%u "
            "projection_hits=%u projection_misses=%u parallel_characters=%u "
            "parallel_projection_vertices=%u retained_items=%u "
            "retained_commands=%u changed_vertices=%u group_hits=%u "
            "group_stores=%u group_evictions=%u group_bytes=%llu "
            "merged_mesh_cells=%u batched_mesh_items=%u "
            "reused_samples=%u clean_samples=%u reused_anchors=%u "
            "prepared_motions=%u "
            "prepared_icons=%u motion_gpu_submits=%u motion_gpu_submit_us=%.3f "
            "motion_gpu_waits=%u motion_gpu_wait_us=%.3f "
            "motion_tween_reads=%u motion_channel_reads=%u "
            "motion_state_reads=%u motion_readback_bytes=%llu "
            "sla_direct_grids=%u parallel_projection_roots=%u "
            "parallel_surface_batches=%u parallel_surface_nodes=%u "
            "motion_deferred=%u motion_materialized=%u "
            "motion_batch_layers=%u motion_batches=%u "
            "parallel_eval_roots=%u parallel_eval_nodes=%u "
            "parallel_eval_hits=%u "
            "emote_logic_us=%.3f emote_prepass_us=%.3f "
            "emote_final_us=%.3f emote_finish_us=%.3f "
            "visual_samples=%u visual_holds=%u visual_mesh_reuses=%u\n",
            frame, m.entries,
            m.calls[static_cast<unsigned>(MotionCallKind::FrameProgress)],
            m.calls[static_cast<unsigned>(MotionCallKind::UpdateLayers)],
            m.calls[static_cast<unsigned>(MotionCallKind::EvaluateEmoteLayers)],
            m.calls[static_cast<unsigned>(MotionCallKind::AdvanceEmoteFrame)],
            m.calls[static_cast<unsigned>(MotionCallKind::AnchorSample)],
            m.calls[static_cast<unsigned>(MotionCallKind::CalcBounds)],
            m.calls[static_cast<unsigned>(MotionCallKind::PrepareRenderItems)],
            m.calls[static_cast<unsigned>(
                MotionCallKind::AppendPreparedRenderItems)],
            m.calls[static_cast<unsigned>(MotionCallKind::BindParameterValue)],
            m.calls[static_cast<unsigned>(MotionCallKind::UpdateSwingPhysics)],
            m.calls[static_cast<unsigned>(MotionCallKind::HasPhysicsAnchor)],
            m.calls[static_cast<unsigned>(MotionCallKind::HitTestLayer)],
            m.calls[static_cast<unsigned>(MotionCallKind::GetAllplaying)],
            m.calls[static_cast<unsigned>(MotionCallKind::MotionSubNodeStep)],
            m.calls[static_cast<unsigned>(MotionCallKind::ParticleChildStep)],
            m.maxDepth, m.maxPlayerDepth, m.repeatedEntries, m.distinctPlayers,
            m.maxPlayerEntries, depthHistogram.c_str(),
            playerDepthHistogram.c_str(),
            m.evaluationByPass[static_cast<unsigned>(EvaluationPass::Final)],
            m.evaluationByPass[static_cast<unsigned>(
                EvaluationPass::PhysicsAnchor)],
            m.evaluationByPass[static_cast<unsigned>(
                EvaluationPass::CameraPrepass)],
            m.evaluationByPass[static_cast<unsigned>(
                EvaluationPass::PhysicsAnchorAndCamera)],
            s.treeResets, s.findMotionCalls, s.bindIndexBuilds, s.boundEntries,
            s.changedBindings, s.fingerprintSaves, s.findMotionReloads,
            s.planBuilds, s.planHits, s.planTopologyRebuilds,
            s.planResourceRebinds, s.planRuleUpdates, s.resultInvalid,
            s.resultAnchorOnly, s.resultFinal, s.skipCandidates,
            s.skipLayerHits, s.skipMissNoFinal, s.skipMissVersions,
            s.skipMissFingerprint, s.skipMissDynamics, s.skipMissStructure,
            s.skipMissSideEffects, s.skipMissFlags, s.bind.ns / 1e3,
            s.sla.ns / 1e3, s.slaPrepare.ns / 1e3, s.slaCommands.ns / 1e3,
            s.slaItem.calls, s.slaItem.ns / 1e3, s.slaCopy.calls,
            s.slaCopy.ns / 1e3, s.slaMask.ns / 1e3, s.slaUpdate.ns / 1e3,
            s.slaSubmitNs / 1e3, s.slaWaitNs / 1e3, s.slaFetch.ns / 1e3,
            s.slaResize.ns / 1e3, s.slaMeshBuild.ns / 1e3,
            s.slaCopyCall.ns / 1e3, s.slaPost.ns / 1e3, s.slaCopiedItems,
            s.slaMeshCall.ns / 1e3, s.meshClear.ns / 1e3,
            s.meshCompute.ns / 1e3, s.meshCombinedClears, s.slaAffineItems,
            s.slaMeshItems, s.slaReusedItems, s.slaReusedMaskItems,
            s.forceReload.calls, s.forceReload.ns / 1e3,
            s.reloadLookup.ns / 1e3, s.reloadReset.ns / 1e3,
            s.reloadTimelines.ns / 1e3, s.reloadKeys.ns / 1e3,
            s.reloadSetup.ns / 1e3, s.reloadParams.ns / 1e3,
            s.reloadTree.ns / 1e3, s.reloadVars.ns / 1e3, s.reloadSync.ns / 1e3,
            s.reloadFinish.ns / 1e3, s.reloadNodeHits, s.reloadNodeMisses,
            s.projectionHits, s.projectionMisses, s.parallelCharacters,
            s.parallelProjectionVertices, s.retainedItems, s.retainedCommands,
            s.changedVertices, s.groupHits, s.groupStores, s.groupEvictions,
            s.groupBytes, s.mergedMeshCells, s.batchedMeshItems,
            s.reusedSamples, s.cleanSamples, s.reusedAnchors, s.preparedMotions,
            s.preparedIcons, s.motionGpuSubmit.calls,
            s.motionGpuSubmit.ns / 1e3, s.motionGpuWait.calls,
            s.motionGpuWait.ns / 1e3, s.motionTweenReads, s.motionChannelReads,
            s.motionStateReads, s.motionReadbackBytes, s.slaDirectGrids,
            s.parallelProjectionRoots, s.parallelSurfaceBatches,
            s.parallelSurfaceNodes, s.motionDeferred, s.motionMaterialized,
            s.motionBatchLayers, s.motionBatches, s.parallelEvalRoots,
            s.parallelEvalNodes, s.parallelEvalHits, s.emoteLogic.ns / 1e3,
            s.emotePrepass.ns / 1e3, s.emoteFinal.ns / 1e3,
            s.emoteFinish.ns / 1e3, s.visualSamples, s.visualHolds,
            s.visualMeshReuses);
        std::fflush(out);
    }
} // namespace krkr::frame_stats

// Independent per-frame render counters. Disabled at the host before the
// first instrumented call; every instrumented hot path checks `current` once.
namespace krkr::render_metrics {
    using Clock = std::chrono::steady_clock;

    enum class FlushReason : std::uint8_t {
        BatchFull,
        DeviceChange,
        PendingUpload,
        Submit,
        Reset,
        ScopeExit,
        TrimCache,
        Abort,
        Count,
    };
    inline constexpr unsigned kFlushReasonCount =
        static_cast<unsigned>(FlushReason::Count);

    enum class SubmitReason : std::uint8_t {
        Draw,
        Upload,
        Present,
        Capture,
        Readback,
        SelfTest,
        Other,
        Count,
    };
    inline constexpr unsigned kSubmitReasonCount =
        static_cast<unsigned>(SubmitReason::Count);

    enum class FenceReason : std::uint8_t {
        SelfTest,
        Readback,
        Present,
        Capture,
        Retire,
        Other,
        Count,
    };
    inline constexpr unsigned kFenceReasonCount =
        static_cast<unsigned>(FenceReason::Count);

    enum class TransferKind : std::uint8_t {
        Texture,
        Vertex,
        OtherBuffer,
    };

    enum class OpFamily : std::uint8_t {
        Fill = 0,
        Copy,
        AlphaBlend,
        SD,
        Filter,
        ColorMap,
        Ps,
        Warp,
        Unknown,
        Count,
    };
    inline constexpr unsigned kOpFamilyCount =
        static_cast<unsigned>(OpFamily::Count);

    inline const char *OpFamilyKey(unsigned index) {
        static constexpr const char *keys[] = {
            "fill",     "copy", "alphablend", "sd",      "filter",
            "colormap", "ps",   "warp",       "unknown",
        };
        return index < kOpFamilyCount ? keys[index] : "unknown";
    }

    inline const char *FlushReasonKey(FlushReason reason) {
        static constexpr const char *keys[] = {
            "batch_full", "device_change", "pending_upload", "submit",
            "reset",      "scope_exit",    "trim_cache",     "abort",
        };
        return keys[static_cast<unsigned>(reason)];
    }

    inline const char *SubmitReasonKey(SubmitReason reason) {
        static constexpr const char *keys[] = {
            "draw",     "upload",    "present", "capture",
            "readback", "self_test", "other",
        };
        return keys[static_cast<unsigned>(reason)];
    }

    inline const char *FenceReasonKey(FenceReason reason) {
        static constexpr const char *keys[] = {
            "self_test", "readback", "present", "capture", "retire", "other",
        };
        return keys[static_cast<unsigned>(reason)];
    }

    struct GpuCounters {
        unsigned draws = 0;
        std::uint64_t primitives = 0;
        unsigned indexedDraws = 0;
        unsigned copies = 0;
        std::uint64_t copyBytes = 0;
        std::uint64_t textureCopyBytes = 0;
        std::uint64_t bufferCopyBytes = 0;
        unsigned renderPasses = 0;
        unsigned renderPassReuses = 0;
        unsigned snapshots = 0;
        std::uint64_t snapshotBytes = 0;
        unsigned meshHits = 0;
        unsigned meshMisses = 0;
    };

    struct BatchCounters {
        unsigned draws = 0;
        unsigned flushes = 0;
        unsigned flushReasons[kFlushReasonCount] = {};
        unsigned passStarts = 0;
        unsigned passReuses = 0;
    };

    struct SubmitCounters {
        unsigned calls = 0;
        std::int64_t cpuNs = 0;
        unsigned reasons[kSubmitReasonCount] = {};
    };

    struct FenceCounters {
        unsigned waits = 0;
        std::int64_t waitCpuNs = 0;
        unsigned reasons[kFenceReasonCount] = {};
        unsigned idleWaits = 0;
        std::int64_t idleWaitCpuNs = 0;
    };

    struct TransferCounters {
        unsigned textureCalls = 0;
        std::uint64_t textureBytes = 0;
        unsigned vertexCalls = 0;
        std::uint64_t vertexBytes = 0;
        unsigned otherBufferCalls = 0;
        std::uint64_t otherBufferBytes = 0;
    };

    struct LayerCounters {
        unsigned updates = 0;
        std::uint64_t regions = 0;
        std::uint64_t requestedArea = 0;
        std::uint64_t clippedRegions = 0;
        std::uint64_t clippedArea = 0;
        unsigned invalidUpdates = 0;
        std::uint64_t invalidRegions = 0;
        std::uint64_t invalidArea = 0;
        std::uint64_t redundantRegions = 0;
        std::uint64_t redundantArea = 0;
        unsigned tempUpdates = 0;
        std::uint64_t completedRegions = 0;
        std::uint64_t completedArea = 0;
        std::uint64_t excludedRegions = 0;
        std::uint64_t excludedArea = 0;
        unsigned draws = 0;
        std::uint64_t drawArea = 0;
    };

    struct OpFamilyCounters {
        unsigned calls[kOpFamilyCount] = {};
        std::int64_t cpuNs[kOpFamilyCount] = {};
    };

    struct TimingCounters {
        std::int64_t snapshotCpuNs = 0;
        unsigned pipelineBuilds = 0;
        std::int64_t pipelineBuildCpuNs = 0;
        std::int64_t uploadCpuNs = 0;
        std::int64_t readbackCpuNs = 0;
    };

    struct PresentCounters {
        unsigned attempts = 0;
        unsigned presented = 0;
        std::int64_t acquireNs = 0;
        std::int64_t intervalNs = 0;
        std::int64_t maxIntervalNs = 0;
        unsigned intervals = 0;
        unsigned srPasses = 0;
        std::int64_t srCpuNs = 0;
        unsigned long long srTextureBytes = 0;
        unsigned fiFrames = 0;
        unsigned fiPasses = 0;
        std::int64_t fiCpuNs = 0;
        unsigned long long fiTextureBytes = 0;
    };

    struct Counters {
        GpuCounters gpu;
        BatchCounters batches;
        SubmitCounters submits;
        FenceCounters fences;
        TransferCounters uploads;
        TransferCounters downloads;
        LayerCounters layers;
        OpFamilyCounters ops;
        TimingCounters timing;
        PresentCounters present;
    };

    inline thread_local Counters *current = nullptr;

    // 进程级内存计数：纹理/镜像/字形图集/网格缓存的当前与历史峰值字节。
    // 只在资源增减处做一次加减，打印仍由 KRKR2_GPU_STATS / KRKR2_RENDER_METRICS
    // 控制。
    struct MemoryCounters {
        long long textureBytes = 0;
        long long texturePeakBytes = 0;
        // textureBytes 的子集：直接持有 SDL_GPUTexture 句柄的常驻暂存/权重
        // 纹理（区域/模糊/高斯/模板/重采样/Area 权重），不经 Texture 类。
        long long rawTextureBytes = 0;
        long long rawTexturePeakBytes = 0;
        long long cpuMirrorBytes = 0;
        long long cpuMirrorPeakBytes = 0;
        long long glyphAtlasBytes = 0;
        long long glyphAtlasPeakBytes = 0;
        long long meshCacheBytes = 0;
        long long meshCachePeakBytes = 0;
        // 进程驻留内存快照：宿主每帧在开启观测时采样，用于补足显存之外的
        // 进程内存上限；不参与任何渲染逻辑。
        unsigned long long rssBytes = 0;
        unsigned long long rssPeakBytes = 0;
    };

    inline MemoryCounters processMemory;

    inline void AdjustTextureBytes(long long delta) {
        auto &m = processMemory;
        m.textureBytes += delta;
        if(m.textureBytes < 0)
            m.textureBytes = 0;
        if(m.textureBytes > m.texturePeakBytes)
            m.texturePeakBytes = m.textureBytes;
    }

    inline void AdjustCpuMirrorBytes(long long delta) {
        auto &m = processMemory;
        m.cpuMirrorBytes += delta;
        if(m.cpuMirrorBytes < 0)
            m.cpuMirrorBytes = 0;
        if(m.cpuMirrorBytes > m.cpuMirrorPeakBytes)
            m.cpuMirrorPeakBytes = m.cpuMirrorBytes;
    }

    inline void AdjustGlyphAtlasBytes(long long delta) {
        auto &m = processMemory;
        m.glyphAtlasBytes += delta;
        if(m.glyphAtlasBytes < 0)
            m.glyphAtlasBytes = 0;
        if(m.glyphAtlasBytes > m.glyphAtlasPeakBytes)
            m.glyphAtlasPeakBytes = m.glyphAtlasBytes;
    }

    inline void SetMeshCacheBytes(long long bytes) {
        auto &m = processMemory;
        m.meshCacheBytes = bytes < 0 ? 0 : bytes;
        if(m.meshCacheBytes > m.meshCachePeakBytes)
            m.meshCachePeakBytes = m.meshCacheBytes;
    }

    inline void AdjustRawTextureBytes(long long delta) {
        auto &m = processMemory;
        m.rawTextureBytes += delta;
        if(m.rawTextureBytes < 0)
            m.rawTextureBytes = 0;
        if(m.rawTextureBytes > m.rawTexturePeakBytes)
            m.rawTexturePeakBytes = m.rawTextureBytes;
        AdjustTextureBytes(delta);
    }

    inline void SampleProcessRss(unsigned long long bytes) {
        if(bytes == 0)
            return;
        auto &m = processMemory;
        m.rssBytes = bytes;
        if(bytes > m.rssPeakBytes)
            m.rssPeakBytes = bytes;
    }

    // 计时机仅在 KRKR2_GPU_STATS 或 KRKR2_RENDER_METRICS 打开时读取时钟；
    // 关闭时每笔调用只多一次分支/计数。
    inline bool MetricsTimingEnabled() {
        static const bool enabled =
            krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_STATS", false) ||
            krkr::sdl::EnvSwitchEnabled("KRKR2_RENDER_METRICS", false);
        return enabled;
    }

    inline void AddDraw(Counters &s, std::uint32_t vertices,
                        std::uint32_t instances) {
        ++s.gpu.draws;
        s.gpu.primitives +=
            static_cast<std::uint64_t>(vertices / 3) * instances;
    }

    inline void RecordDraw(std::uint32_t vertices, std::uint32_t instances) {
        if(current)
            AddDraw(*current, vertices, instances);
    }

    inline void RecordIndexedDraw(std::uint32_t indices,
                                  std::uint32_t instances) {
        if(!current)
            return;
        ++current->gpu.draws;
        ++current->gpu.indexedDraws;
        current->gpu.primitives +=
            static_cast<std::uint64_t>(indices / 3) * instances;
    }

    inline void RecordTextureCopy(std::uint64_t bytes) {
        if(!current)
            return;
        ++current->gpu.copies;
        current->gpu.copyBytes += bytes;
        current->gpu.textureCopyBytes += bytes;
    }

    inline void RecordBufferCopy(std::uint64_t bytes) {
        if(!current)
            return;
        ++current->gpu.copies;
        current->gpu.copyBytes += bytes;
        current->gpu.bufferCopyBytes += bytes;
    }

    inline void AddTransfer(TransferCounters &t, TransferKind kind,
                            std::uint64_t bytes) {
        switch(kind) {
            case TransferKind::Texture:
                ++t.textureCalls;
                t.textureBytes += bytes;
                break;
            case TransferKind::Vertex:
                ++t.vertexCalls;
                t.vertexBytes += bytes;
                break;
            case TransferKind::OtherBuffer:
                ++t.otherBufferCalls;
                t.otherBufferBytes += bytes;
                break;
        }
    }

    inline void AddUpload(Counters &s, TransferKind kind, std::uint64_t bytes) {
        AddTransfer(s.uploads, kind, bytes);
    }

    inline void RecordUpload(TransferKind kind, std::uint64_t bytes) {
        if(current)
            AddUpload(*current, kind, bytes);
    }

    inline void AddDownload(Counters &s, TransferKind kind,
                            std::uint64_t bytes) {
        AddTransfer(s.downloads, kind, bytes);
    }

    inline void RecordDownload(TransferKind kind, std::uint64_t bytes) {
        if(current)
            AddDownload(*current, kind, bytes);
    }

    inline void RecordSnapshot(std::uint64_t bytes) {
        if(!current)
            return;
        ++current->gpu.snapshots;
        current->gpu.snapshotBytes += bytes;
    }

    inline void RecordMeshHit() {
        if(current)
            ++current->gpu.meshHits;
    }

    inline void RecordMeshMiss() {
        if(current)
            ++current->gpu.meshMisses;
    }

    inline void RecordBatchDraw() {
        if(current)
            ++current->batches.draws;
    }

    inline void RecordRenderPassReuse() {
        if(!current)
            return;
        ++current->gpu.renderPassReuses;
        ++current->batches.passReuses;
    }

    inline std::int64_t ElapsedNs(Clock::time_point start) {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
                   Clock::now() - start)
            .count();
    }

    inline void RecordOpFamily(unsigned family, std::int64_t ns) {
        if(!current || family >= kOpFamilyCount)
            return;
        ++current->ops.calls[family];
        current->ops.cpuNs[family] += ns;
    }

    template <typename Fn>
    inline auto MeasureSnapshot(Fn &&fn) -> decltype(fn()) {
        Counters *metrics = current;
        if(!metrics)
            return fn();
        const Clock::time_point start = Clock::now();
        auto result = fn();
        metrics->timing.snapshotCpuNs += ElapsedNs(start);
        return result;
    }

    template <typename Fn>
    inline auto MeasureUpload(Fn &&fn) -> decltype(fn()) {
        Counters *metrics = current;
        if(!metrics)
            return fn();
        const Clock::time_point start = Clock::now();
        auto result = fn();
        metrics->timing.uploadCpuNs += ElapsedNs(start);
        return result;
    }

    template <typename Fn>
    inline auto MeasureReadback(Fn &&fn) -> decltype(fn()) {
        Counters *metrics = current;
        if(!metrics)
            return fn();
        const Clock::time_point start = Clock::now();
        auto result = fn();
        metrics->timing.readbackCpuNs += ElapsedNs(start);
        return result;
    }

    template <typename Fn>
    inline auto MeasurePipelineBuild(Fn &&fn) -> decltype(fn()) {
        Counters *metrics = current;
        if(metrics)
            ++metrics->timing.pipelineBuilds;
        if(!metrics || !MetricsTimingEnabled())
            return fn();
        const Clock::time_point start = Clock::now();
        auto result = fn();
        metrics->timing.pipelineBuildCpuNs += ElapsedNs(start);
        return result;
    }

    inline void RecordPresentAttempt() {
        if(current)
            ++current->present.attempts;
    }

    inline void RecordPresentAcquire(std::int64_t ns) {
        if(current)
            current->present.acquireNs += ns;
    }

    inline void RecordPresentSuccess() {
        if(!current)
            return;
        ++current->present.presented;
        const std::uint64_t now = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                Clock::now().time_since_epoch())
                .count());
        static std::uint64_t lastPresentNs = 0;
        if(lastPresentNs != 0 && now >= lastPresentNs) {
            const auto interval =
                static_cast<std::int64_t>(now - lastPresentNs);
            current->present.intervalNs += interval;
            if(interval > current->present.maxIntervalNs)
                current->present.maxIntervalNs = interval;
            ++current->present.intervals;
        }
        lastPresentNs = now;
    }

    inline void RecordSuperResolution(unsigned passes, std::int64_t cpuNs,
                                      unsigned long long textureBytes) {
        if(!current)
            return;
        current->present.srPasses += passes;
        current->present.srCpuNs += cpuNs;
        current->present.srTextureBytes = textureBytes;
    }

    inline void RecordFrameInterpolation(bool ran, unsigned passes,
                                         std::int64_t cpuNs,
                                         unsigned long long textureBytes) {
        if(!current)
            return;
        if(ran)
            ++current->present.fiFrames;
        current->present.fiPasses += passes;
        current->present.fiCpuNs += cpuNs;
        current->present.fiTextureBytes = textureBytes;
    }

    template <typename Fn, typename OnEnabled>
    inline auto MeasureSubmit(SubmitReason reason, Fn &&fn,
                              OnEnabled &&onEnabled) -> decltype(fn()) {
        Counters *metrics = current;
        if(!metrics)
            return fn();
        onEnabled(*metrics);
        const Clock::time_point start = Clock::now();
        auto result = fn();
        ++metrics->submits.calls;
        metrics->submits.cpuNs += ElapsedNs(start);
        ++metrics->submits.reasons[static_cast<unsigned>(reason)];
        return result;
    }

    template <typename Fn>
    inline auto MeasureSubmit(SubmitReason reason, Fn &&fn) -> decltype(fn()) {
        return MeasureSubmit(reason, std::forward<Fn>(fn), [](Counters &) {});
    }

    template <typename Fn>
    inline auto MeasureFenceWait(FenceReason reason, Fn &&fn)
        -> decltype(fn()) {
        Counters *metrics = current;
        if(!metrics)
            return fn();
        const Clock::time_point start = Clock::now();
        auto result = fn();
        ++metrics->fences.waits;
        metrics->fences.waitCpuNs += ElapsedNs(start);
        ++metrics->fences.reasons[static_cast<unsigned>(reason)];
        return result;
    }

    template <typename Fn>
    inline auto MeasureIdleWait(Fn &&fn) -> decltype(fn()) {
        Counters *metrics = current;
        if(!metrics)
            return fn();
        const Clock::time_point start = Clock::now();
        auto result = fn();
        ++metrics->fences.idleWaits;
        metrics->fences.idleWaitCpuNs += ElapsedNs(start);
        return result;
    }

    template <typename Fn>
    inline auto MeasureRenderPass(Fn &&fn) -> decltype(fn()) {
        Counters *metrics = current;
        if(!metrics)
            return fn();
        auto result = fn();
        if(result)
            ++metrics->gpu.renderPasses;
        return result;
    }

    template <typename Fn>
    inline auto MeasureBatchRenderPassStart(Fn &&fn) -> decltype(fn()) {
        Counters *metrics = current;
        if(!metrics)
            return fn();
        ++metrics->batches.passStarts;
        auto result = fn();
        if(result)
            ++metrics->gpu.renderPasses;
        return result;
    }

    inline void
    RecordLayerUpdate(bool tempUpdate, std::uint64_t requestedRegions,
                      std::uint64_t requestedArea, std::uint64_t clippedRegions,
                      std::uint64_t clippedArea, bool invalid,
                      std::uint64_t invalidRegions, std::uint64_t invalidArea) {
        if(!current)
            return;
        auto &l = current->layers;
        ++l.updates;
        if(tempUpdate)
            ++l.tempUpdates;
        l.regions += requestedRegions;
        l.requestedArea += requestedArea;
        l.clippedRegions += clippedRegions;
        l.clippedArea += clippedArea;
        if(invalid) {
            ++l.invalidUpdates;
            l.invalidRegions += invalidRegions;
            l.invalidArea += invalidArea;
        }
    }

    inline void RecordLayerRedundant(std::uint64_t regions,
                                     std::uint64_t area) {
        if(!current)
            return;
        current->layers.redundantRegions += regions;
        current->layers.redundantArea += area;
    }

    inline void RecordLayerCompleted(std::uint64_t regions,
                                     std::uint64_t area) {
        if(!current)
            return;
        current->layers.completedRegions += regions;
        current->layers.completedArea += area;
    }

    inline void RecordLayerExcluded(std::uint64_t regions, std::uint64_t area) {
        if(!current)
            return;
        current->layers.excludedRegions += regions;
        current->layers.excludedArea += area;
    }

    inline void RecordLayerDraw(std::uint64_t area) {
        if(!current)
            return;
        ++current->layers.draws;
        current->layers.drawArea += area;
    }

    class FrameScope {
        Counters counters;
        Counters *previous = nullptr;
        bool active = false;

    public:
        explicit FrameScope(bool enabled) {
            if(enabled) {
                previous = current;
                current = &counters;
                active = true;
            }
        }

        ~FrameScope() {
            if(active)
                current = previous;
        }

        FrameScope(const FrameScope &) = delete;
        FrameScope &operator=(const FrameScope &) = delete;

        bool Active() const { return active; }
        const Counters &Data() const { return counters; }
    };

    inline void AppendFlushReasons(std::string &out, const unsigned *counts) {
        out += "{";
        for(unsigned i = 0; i < kFlushReasonCount; ++i) {
            if(i)
                out += ",";
            out += "\"";
            out += FlushReasonKey(static_cast<FlushReason>(i));
            out += "\":";
            out += std::to_string(counts[i]);
        }
        out += "}";
    }

    inline void AppendSubmitReasons(std::string &out, const unsigned *counts) {
        out += "{";
        for(unsigned i = 0; i < kSubmitReasonCount; ++i) {
            if(i)
                out += ",";
            out += "\"";
            out += SubmitReasonKey(static_cast<SubmitReason>(i));
            out += "\":";
            out += std::to_string(counts[i]);
        }
        out += "}";
    }

    inline void AppendFenceReasons(std::string &out, const unsigned *counts) {
        out += "{";
        for(unsigned i = 0; i < kFenceReasonCount; ++i) {
            if(i)
                out += ",";
            out += "\"";
            out += FenceReasonKey(static_cast<FenceReason>(i));
            out += "\":";
            out += std::to_string(counts[i]);
        }
        out += "}";
    }

    inline void AppendTransfer(std::string &out, const char *name,
                               const TransferCounters &t) {
        out += "\"";
        out += name;
        out += "\":{\"texture_calls\":";
        out += std::to_string(t.textureCalls);
        out += ",\"texture_bytes\":";
        out += std::to_string(t.textureBytes);
        out += ",\"vertex_calls\":";
        out += std::to_string(t.vertexCalls);
        out += ",\"vertex_bytes\":";
        out += std::to_string(t.vertexBytes);
        out += ",\"other_buffer_calls\":";
        out += std::to_string(t.otherBufferCalls);
        out += ",\"other_buffer_bytes\":";
        out += std::to_string(t.otherBufferBytes);
        out += "}";
    }

    inline void AppendMicros(std::string &out, std::int64_t ns) {
        const double us = static_cast<double>(ns) / 1000.0;
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%.3f", us);
        out += buffer;
    }

    inline void ReportCounters(std::FILE *out, long long frame,
                               const Counters &s) {
        std::string json;
        json.reserve(2600);
        json += "{\"schema\":\"render-metrics/1\",\"frame\":";
        json += std::to_string(frame);
        json += ",\"gpu\":{\"draws\":";
        json += std::to_string(s.gpu.draws);
        json += ",\"primitives\":";
        json += std::to_string(s.gpu.primitives);
        json += ",\"indexed_draws\":";
        json += std::to_string(s.gpu.indexedDraws);
        json += ",\"copies\":";
        json += std::to_string(s.gpu.copies);
        json += ",\"copy_bytes\":";
        json += std::to_string(s.gpu.copyBytes);
        json += ",\"texture_copy_bytes\":";
        json += std::to_string(s.gpu.textureCopyBytes);
        json += ",\"buffer_copy_bytes\":";
        json += std::to_string(s.gpu.bufferCopyBytes);
        json += ",\"render_passes\":";
        json += std::to_string(s.gpu.renderPasses);
        json += ",\"render_pass_reuses\":";
        json += std::to_string(s.gpu.renderPassReuses);
        json += ",\"snapshots\":";
        json += std::to_string(s.gpu.snapshots);
        json += ",\"snapshot_bytes\":";
        json += std::to_string(s.gpu.snapshotBytes);
        json += ",\"mesh_hits\":";
        json += std::to_string(s.gpu.meshHits);
        json += ",\"mesh_misses\":";
        json += std::to_string(s.gpu.meshMisses);
        json += "},\"batches\":{\"draws\":";
        json += std::to_string(s.batches.draws);
        json += ",\"flushes\":";
        json += std::to_string(s.batches.flushes);
        json += ",\"flush_reasons\":";
        AppendFlushReasons(json, s.batches.flushReasons);
        json += ",\"pass_starts\":";
        json += std::to_string(s.batches.passStarts);
        json += ",\"pass_reuses\":";
        json += std::to_string(s.batches.passReuses);
        json += "},\"submits\":{\"calls\":";
        json += std::to_string(s.submits.calls);
        json += ",\"cpu_us\":";
        AppendMicros(json, s.submits.cpuNs);
        json += ",\"reasons\":";
        AppendSubmitReasons(json, s.submits.reasons);
        json += "},\"fences\":{\"waits\":";
        json += std::to_string(s.fences.waits);
        json += ",\"wait_cpu_us\":";
        AppendMicros(json, s.fences.waitCpuNs);
        json += ",\"reasons\":";
        AppendFenceReasons(json, s.fences.reasons);
        json += ",\"idle_waits\":";
        json += std::to_string(s.fences.idleWaits);
        json += ",\"idle_wait_cpu_us\":";
        AppendMicros(json, s.fences.idleWaitCpuNs);
        json += "},";
        AppendTransfer(json, "uploads", s.uploads);
        json += ",";
        AppendTransfer(json, "downloads", s.downloads);
        json += ",\"layers\":{\"updates\":";
        json += std::to_string(s.layers.updates);
        json += ",\"regions\":";
        json += std::to_string(s.layers.regions);
        json += ",\"requested_area\":";
        json += std::to_string(s.layers.requestedArea);
        json += ",\"clipped_regions\":";
        json += std::to_string(s.layers.clippedRegions);
        json += ",\"clipped_area\":";
        json += std::to_string(s.layers.clippedArea);
        json += ",\"invalid_updates\":";
        json += std::to_string(s.layers.invalidUpdates);
        json += ",\"invalid_regions\":";
        json += std::to_string(s.layers.invalidRegions);
        json += ",\"invalid_area\":";
        json += std::to_string(s.layers.invalidArea);
        json += ",\"redundant_regions\":";
        json += std::to_string(s.layers.redundantRegions);
        json += ",\"redundant_area\":";
        json += std::to_string(s.layers.redundantArea);
        json += ",\"temp_updates\":";
        json += std::to_string(s.layers.tempUpdates);
        json += ",\"completed_regions\":";
        json += std::to_string(s.layers.completedRegions);
        json += ",\"completed_area\":";
        json += std::to_string(s.layers.completedArea);
        json += ",\"excluded_regions\":";
        json += std::to_string(s.layers.excludedRegions);
        json += ",\"excluded_area\":";
        json += std::to_string(s.layers.excludedArea);
        json += ",\"draws\":";
        json += std::to_string(s.layers.draws);
        json += ",\"draw_area\":";
        json += std::to_string(s.layers.drawArea);
        json += "},\"ops\":{";
        for(unsigned i = 0; i < kOpFamilyCount; ++i) {
            if(i)
                json += ",";
            json += "\"";
            json += OpFamilyKey(i);
            json += "\":{\"calls\":";
            json += std::to_string(s.ops.calls[i]);
            json += ",\"cpu_us\":";
            AppendMicros(json, s.ops.cpuNs[i]);
            json += "}";
        }
        json += "},\"timing\":{\"snapshot_us\":";
        AppendMicros(json, s.timing.snapshotCpuNs);
        json += ",\"pipeline_builds\":";
        json += std::to_string(s.timing.pipelineBuilds);
        json += ",\"pipeline_build_us\":";
        AppendMicros(json, s.timing.pipelineBuildCpuNs);
        json += ",\"upload_us\":";
        AppendMicros(json, s.timing.uploadCpuNs);
        json += ",\"readback_us\":";
        AppendMicros(json, s.timing.readbackCpuNs);
        json += "},\"present\":{\"attempts\":";
        json += std::to_string(s.present.attempts);
        json += ",\"presented\":";
        json += std::to_string(s.present.presented);
        json += ",\"dropped\":";
        json += std::to_string(s.present.attempts > s.present.presented
                                   ? s.present.attempts - s.present.presented
                                   : 0u);
        json += ",\"acquire_us\":";
        AppendMicros(json, s.present.acquireNs);
        json += ",\"intervals\":";
        json += std::to_string(s.present.intervals);
        json += ",\"interval_avg_us\":";
        AppendMicros(json,
                     s.present.intervals ? s.present.intervalNs /
                             static_cast<std::int64_t>(s.present.intervals)
                                         : 0);
        json += ",\"interval_max_us\":";
        AppendMicros(json, s.present.maxIntervalNs);
        json += ",\"sr_passes\":";
        json += std::to_string(s.present.srPasses);
        json += ",\"sr_cpu_us\":";
        AppendMicros(json, s.present.srCpuNs);
        json += ",\"sr_texture_bytes\":";
        json += std::to_string(s.present.srTextureBytes);
        json += ",\"fi_frames\":";
        json += std::to_string(s.present.fiFrames);
        json += ",\"fi_passes\":";
        json += std::to_string(s.present.fiPasses);
        json += ",\"fi_cpu_us\":";
        AppendMicros(json, s.present.fiCpuNs);
        json += ",\"fi_texture_bytes\":";
        json += std::to_string(s.present.fiTextureBytes);
        json += "},\"memory\":{\"texture_bytes\":";
        json += std::to_string(processMemory.textureBytes);
        json += ",\"texture_peak_bytes\":";
        json += std::to_string(processMemory.texturePeakBytes);
        json += ",\"raw_texture_bytes\":";
        json += std::to_string(processMemory.rawTextureBytes);
        json += ",\"raw_texture_peak_bytes\":";
        json += std::to_string(processMemory.rawTexturePeakBytes);
        json += ",\"cpu_mirror_bytes\":";
        json += std::to_string(processMemory.cpuMirrorBytes);
        json += ",\"cpu_mirror_peak_bytes\":";
        json += std::to_string(processMemory.cpuMirrorPeakBytes);
        json += ",\"glyph_atlas_bytes\":";
        json += std::to_string(processMemory.glyphAtlasBytes);
        json += ",\"glyph_atlas_peak_bytes\":";
        json += std::to_string(processMemory.glyphAtlasPeakBytes);
        json += ",\"mesh_cache_bytes\":";
        json += std::to_string(processMemory.meshCacheBytes);
        json += ",\"mesh_cache_peak_bytes\":";
        json += std::to_string(processMemory.meshCachePeakBytes);
        json += ",\"rss_bytes\":";
        json += std::to_string(processMemory.rssBytes);
        json += ",\"rss_peak_bytes\":";
        json += std::to_string(processMemory.rssPeakBytes);
        json += "}}";
        std::fprintf(out, "[render-metrics] %s\n", json.c_str());
        std::fflush(out);
    }

    // 每次启用 KRKR2_RENDER_METRICS 的运行写一行头：schema、宿主类型与构建信息
    // （BuildInfo::Json() 已是合法 JSON
    // 对象；commit/dirty/version/平台/编译器）。
    inline void ReportRunHeader(std::FILE *out, const char *host,
                                const char *buildInfoJson) {
        std::fprintf(out,
                     "[render-metrics-run] {\"schema\":\"render-metrics/1\","
                     "\"type\":\"run\",\"host\":\"%s\",\"build\":%s}\n",
                     host ? host : "unknown",
                     buildInfoJson ? buildInfoJson : "{}");
        std::fflush(out);
    }
} // namespace krkr::render_metrics
