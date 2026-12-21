#pragma once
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
        unsigned presentDepth = 0, presentReady = 0;
        unsigned long long clearRestoreBytes = 0;
        Metric progress, draw, selection, geometry, tree;
        unsigned engineSteps = 0, playerApi = 0;
        unsigned events = 0, continuous = 0, windowUpdates = 0;
        unsigned players = 0, children = 0, builtNodes = 0;
        unsigned frameProgress = 0, childProgress = 0, zeroChildProgress = 0;
        unsigned nodes = 0, grids = 0, vertices = 0, meshHits = 0;
        unsigned treeResets = 0, findMotionCalls = 0, findMotionReloads = 0;
        unsigned planBuilds = 0, planHits = 0, planTopologyRebuilds = 0;
        unsigned planResourceRebinds = 0, planRuleUpdates = 0;
        unsigned resultInvalid = 0, resultAnchorOnly = 0, resultFinal = 0;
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
            "blend_replay_us=%.3f\n",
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
            s.blendReplay.ns / 1e3);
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
            "find_motion_reloads=%u plan_builds=%u plan_hits=%u "
            "plan_topology_rebuilds=%u plan_resource_rebinds=%u "
            "plan_rule_updates=%u result_invalid=%u result_anchor_only=%u "
            "result_final=%u\n",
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
            s.treeResets, s.findMotionCalls, s.findMotionReloads,
            s.planBuilds, s.planHits, s.planTopologyRebuilds,
            s.planResourceRebinds, s.planRuleUpdates, s.resultInvalid,
            s.resultAnchorOnly, s.resultFinal);
        std::fflush(out);
    }
} // namespace krkr::frame_stats
