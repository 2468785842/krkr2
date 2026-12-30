#include "MotionCompute.h"
#include "EmoteTween.h"
#include "FrameDiagnostics.h"
#include "GpuShaders.h"
#include "PhysicsControl.h"
#include "SdlGpu.h"
#include "TVPPlatform.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace motion::detail {
    namespace {
        thread_local MotionGpuTransfers transfers;
        thread_local uint64_t dispatches = 0;

        struct Job {
            float start, target, progress, weight;
            float transform;
        };
        static_assert(sizeof(Job) == 5 * sizeof(float));

        constexpr size_t kPhysicsInputFloats = 14;
        constexpr size_t kPhysicsOutputFloats = 3;

        struct GpuMeta {
            int32_t x, y, z, w;
        };
        static_assert(sizeof(GpuMeta) == 4 * sizeof(int32_t));

        struct SharedGpu {
            SDL_GPUDevice *device = nullptr;
            int generation = 0;
        };

        SharedGpu sharedGpu(bool create) {
            auto *shared = create ? krkr::sdl::gpu::AcquireSharedDevice()
                                  : krkr::sdl::gpu::CurrentSharedDevice();
            if(!shared)
                return {};
            SharedGpu result;
            result.device = static_cast<SDL_GPUDevice *>(shared->Handle());
            result.generation = krkr::sdl::gpu::SharedDeviceCreateCount();
            return result;
        }

        SDL_GPUBuffer *createGpuBuffer(SDL_GPUDevice *device, size_t bytes,
                                       SDL_GPUBufferUsageFlags usage) {
            if(!device || !bytes)
                return nullptr;
            SDL_GPUBufferCreateInfo info{};
            info.usage = usage;
            info.size = static_cast<Uint32>(bytes);
            return SDL_CreateGPUBuffer(device, &info);
        }

        SDL_GPUTransferBuffer *
        createTransferBuffer(SDL_GPUDevice *device, size_t bytes,
                             SDL_GPUTransferBufferUsage usage) {
            if(!device || !bytes)
                return nullptr;
            SDL_GPUTransferBufferCreateInfo info{};
            info.usage = usage;
            info.size = static_cast<Uint32>(bytes);
            return SDL_CreateGPUTransferBuffer(device, &info);
        }

        bool ensureGpuBuffer(SDL_GPUDevice *device, SDL_GPUBuffer *&buffer,
                             size_t &capacity, size_t bytes,
                             SDL_GPUBufferUsageFlags usage) {
            if(buffer && capacity >= bytes)
                return true;
            if(buffer)
                SDL_ReleaseGPUBuffer(device, buffer);
            buffer = nullptr;
            capacity = 0;
            buffer = createGpuBuffer(device, bytes, usage);
            if(!buffer)
                return false;
            capacity = bytes;
            return true;
        }

        bool ensureTransferBuffer(SDL_GPUDevice *device,
                                  SDL_GPUTransferBuffer *&buffer,
                                  size_t &capacity, size_t bytes,
                                  SDL_GPUTransferBufferUsage usage) {
            if(buffer && capacity >= bytes)
                return true;
            if(buffer)
                SDL_ReleaseGPUTransferBuffer(device, buffer);
            buffer = nullptr;
            capacity = 0;
            buffer = createTransferBuffer(device, bytes, usage);
            if(!buffer)
                return false;
            capacity = bytes;
            return true;
        }

        SDL_GPUComputePipeline *
        createMotionPipeline(SDL_GPUDevice *device, const Uint8 *spirv,
                             size_t spirvSize, const char *msl,
                             Uint32 threadcountX, Uint32 readwriteBuffers) {
            SDL_GPUComputePipelineCreateInfo info{};
#if defined(TVP_PLATFORM_MACOS)
            info.code = reinterpret_cast<const Uint8 *>(msl);
            info.code_size = std::strlen(msl);
            info.format = SDL_GPU_SHADERFORMAT_MSL;
            info.entrypoint = "main0";
#else
            info.code = spirv;
            info.code_size = spirvSize;
            info.format = SDL_GPU_SHADERFORMAT_SPIRV;
            info.entrypoint = "main";
#endif
            info.num_readonly_storage_buffers = 1;
            info.num_readwrite_storage_buffers = readwriteBuffers;
            info.num_uniform_buffers = 1;
            info.threadcount_x = threadcountX;
            info.threadcount_y = 1;
            info.threadcount_z = 1;
            return SDL_CreateGPUComputePipeline(device, &info);
        }

        SDL_GPUFence *submitCompute(SDL_GPUCommandBuffer *cmd) {
            return krkr::frame_stats::Measure(
                &krkr::frame_stats::Counters::motionGpuSubmit,
                SDL_SubmitGPUCommandBufferAndAcquireFence, cmd);
        }

        bool waitAndRelease(SDL_GPUDevice *device, SDL_GPUFence *const *fences,
                            Uint32 count) {
            ++transfers.fenceWaits;
            const bool ready = krkr::frame_stats::Measure(
                &krkr::frame_stats::Counters::motionGpuWait,
                SDL_WaitForGPUFences, device, true, fences, count);
            for(Uint32 i = 0; i < count; ++i)
                SDL_ReleaseGPUFence(device, fences[i]);
            return ready;
        }

        struct Compute {
            SDL_GPUDevice *device{};
            int deviceGeneration{};
            SDL_GPUComputePipeline *tweenPipeline{};
            SDL_GPUComputePipeline *physicsPipeline{};
            SDL_GPUBuffer *jobBuffer{};
            SDL_GPUBuffer *valueBuffer{};
            SDL_GPUTransferBuffer *jobUpload{};
            SDL_GPUTransferBuffer *valueDownload{};
            size_t jobCapacity{};
            size_t valueCapacity{};
            size_t uploadCapacity{};
            size_t downloadCapacity{};
            std::vector<Job> jobs;
            std::vector<double> values;
            std::vector<Job> lastTweenJobs;

            Compute() = default;

            ~Compute() { release(); }
            Compute(const Compute &) = delete;
            Compute &operator=(const Compute &) = delete;

            void forget() {
                lastTweenJobs.clear();
                jobBuffer = nullptr;
                valueBuffer = nullptr;
                jobUpload = nullptr;
                valueDownload = nullptr;
                tweenPipeline = nullptr;
                physicsPipeline = nullptr;
                jobCapacity = valueCapacity = uploadCapacity =
                    downloadCapacity = 0;
            }

            bool deviceCurrent() const {
                const SharedGpu current = sharedGpu(false);
                return device && current.device == device &&
                    current.generation == deviceGeneration;
            }

            bool ensureDevice() {
                ++transfers.deviceChecks;
                const SharedGpu current = sharedGpu(true);
                if(device && current.device == device &&
                   current.generation == deviceGeneration)
                    return true;
                // 共享设备已 Reset/重建：旧句柄随旧设备一起失效，不能再调用 SDL
                // 释放，只能丢弃后在新设备上重建。
                forget();
                device = current.device;
                deviceGeneration = current.generation;
                if(!device)
                    return false;
                tweenPipeline =
                    createMotionPipeline(device, kGpuMotionTweenCompSpirv,
                                         kGpuMotionTweenCompSpirvSize,
                                         kGpuMotionTweenCompMsl, 64, 1);
                physicsPipeline =
                    createMotionPipeline(device, kGpuMotionPhysicsCompSpirv,
                                         kGpuMotionPhysicsCompSpirvSize,
                                         kGpuMotionPhysicsCompMsl, 16, 3);
                return tweenPipeline != nullptr || physicsPipeline != nullptr;
            }

            void release() {
                const bool current = deviceCurrent();
                if(current) {
                    if(jobBuffer)
                        SDL_ReleaseGPUBuffer(device, jobBuffer);
                    if(valueBuffer)
                        SDL_ReleaseGPUBuffer(device, valueBuffer);
                    if(jobUpload)
                        SDL_ReleaseGPUTransferBuffer(device, jobUpload);
                    if(valueDownload)
                        SDL_ReleaseGPUTransferBuffer(device, valueDownload);
                    if(tweenPipeline)
                        SDL_ReleaseGPUComputePipeline(device, tweenPipeline);
                    if(physicsPipeline)
                        SDL_ReleaseGPUComputePipeline(device, physicsPipeline);
                }
                forget();
                device = nullptr;
                deviceGeneration = 0;
            }

            bool run(size_t count) {
                if(!count)
                    return true;
                // The two sampling entry points acquire this generation once,
                // then fill the wire jobs and submit without script callbacks.
                if(!device || !tweenPipeline || jobs.size() < count)
                    return false;
                // The tween shader is pure. Reuse only a completed readback
                // from this device generation. Compare the exact wire bytes,
                // excluding the caller's output pointers.
                if(lastTweenJobs.size() == count &&
                   std::memcmp(lastTweenJobs.data(), jobs.data(),
                               count * sizeof(Job)) == 0) {
                    ++transfers.tweenBatchReuses;
                    return true;
                }
                const size_t jobBytes = count * sizeof(Job);
                const size_t valueBytes = count * sizeof(float);
                if(!ensureGpuBuffer(device, jobBuffer, jobCapacity, jobBytes,
                                    SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ) ||
                   !ensureGpuBuffer(
                       device, valueBuffer, valueCapacity, valueBytes,
                       SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ |
                           SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE) ||
                   !ensureTransferBuffer(device, jobUpload, uploadCapacity,
                                         jobBytes,
                                         SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD) ||
                   !ensureTransferBuffer(device, valueDownload,
                                         downloadCapacity, valueBytes,
                                         SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD))
                    return false;
                void *mapped =
                    SDL_MapGPUTransferBuffer(device, jobUpload, false);
                if(!mapped)
                    return false;
                std::memcpy(mapped, jobs.data(), jobBytes);
                SDL_UnmapGPUTransferBuffer(device, jobUpload);
                SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
                if(!cmd)
                    return false;
                SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
                SDL_GPUTransferBufferLocation src{ jobUpload, 0 };
                SDL_GPUBufferRegion dst{ jobBuffer, 0,
                                         static_cast<Uint32>(jobBytes) };
                SDL_UploadToGPUBuffer(copy, &src, &dst, true);
                SDL_EndGPUCopyPass(copy);
                SDL_GPUStorageBufferReadWriteBinding binding{};
                binding.buffer = valueBuffer;
                binding.cycle = false;
                SDL_GPUComputePass *pass =
                    SDL_BeginGPUComputePass(cmd, nullptr, 0, &binding, 1);
                SDL_BindGPUComputePipeline(pass, tweenPipeline);
                SDL_BindGPUComputeStorageBuffers(pass, 0, &jobBuffer, 1);
                GpuMeta meta{ static_cast<int32_t>(count), 0, 0, 0 };
                SDL_PushGPUComputeUniformData(cmd, 0, &meta, sizeof(meta));
                SDL_DispatchGPUCompute(
                    pass, static_cast<Uint32>((count + 63) / 64), 1, 1);
                SDL_EndGPUComputePass(pass);
                copy = SDL_BeginGPUCopyPass(cmd);
                SDL_GPUBufferRegion valueRegion{
                    valueBuffer, 0, static_cast<Uint32>(valueBytes)
                };
                SDL_GPUTransferBufferLocation out{ valueDownload, 0 };
                SDL_DownloadFromGPUBuffer(copy, &valueRegion, &out);
                SDL_EndGPUCopyPass(copy);
                SDL_GPUFence *fence = submitCompute(cmd);
                if(!fence || !waitAndRelease(device, &fence, 1))
                    return false;
                mapped = SDL_MapGPUTransferBuffer(device, valueDownload, false);
                if(!mapped)
                    return false;
                const auto *read = static_cast<const float *>(mapped);
                lastTweenJobs.clear();
                values.resize(count);
                for(size_t i = 0; i < count; ++i)
                    values[i] = static_cast<double>(read[i]);
                SDL_UnmapGPUTransferBuffer(device, valueDownload);
                ++transfers.tweenReads;
                if(auto *stats = krkr::frame_stats::current) {
                    ++stats->motionTweenReads;
                    stats->motionReadbackBytes += valueBytes;
                }
                // Bound the extra storage to a single 64-lane workgroup.
                if(count <= 64)
                    lastTweenJobs.assign(jobs.begin(), jobs.begin() + count);
                ++dispatches;
                return true;
            }
        };

        const std::shared_ptr<Compute> &computeOwner() {
            thread_local auto instance = std::make_shared<Compute>();
            return instance;
        }
        Compute &compute() { return *computeOwner(); }
    } // namespace

    uint64_t motionGpuDispatches() { return dispatches; }

    std::array<double, 5> sampleTransforms(const TransformChannels &channels,
                                           double tick, bool allowSmallCpu) {
        std::array<double, 5> result{};
        std::array<size_t, 5> indices{};
        size_t count = 0;
        for(size_t i = 0; i < channels.size(); ++i) {
            const auto &t = *channels[i];
            if(!t.armed)
                continue;
            if(t.duration > 0 && tick > t.start && !t.done(tick))
                indices[count++] = i;
            else
                result[i] = t.value(tick);
        }
        if(!count)
            return result;
        if(allowSmallCpu && count <= 64) {
            for(size_t i = 0; i < channels.size(); ++i)
                if(channels[i]->armed)
                    result[i] = channels[i]->value(tick);
            return result;
        }
        auto &gpu = compute();
        gpu.ensureDevice();
        if(gpu.tweenPipeline) {
            gpu.jobs.resize(count);
            for(size_t k = 0; k < count; ++k) {
                const auto &t = *channels[indices[k]];
                // Subtract absolute times while they are still doubles. At
                // 2^24 frames a float clock can lose an entire frame.
                gpu.jobs[k] = {
                    static_cast<float>(t.from), static_cast<float>(t.to),
                    static_cast<float>((tick - t.start) / t.duration),
                    static_cast<float>(t.easing), 1.0f
                };
            }
            if(gpu.run(count)) {
                for(size_t k = 0; k < count; ++k)
                    result[indices[k]] = gpu.values[k];
                return result;
            }
        }
        for(size_t i = 0; i < channels.size(); ++i)
            if(channels[i]->armed)
                result[i] = channels[i]->value(tick);
        return result;
    }

    void sampleQueuedBatch(const QueuedSample *samples, size_t count,
                           bool allowSmallCpu) {
        if(!count)
            return;
        if(allowSmallCpu && count <= 64) {
            for(size_t i = 0; i < count; ++i) {
                const auto &s = samples[i];
                const double ratio = std::pow(
                    std::clamp(static_cast<double>(s.progress), 0.0, 1.0),
                    static_cast<double>(s.weight));
                *s.destination =
                    static_cast<float>(s.start + (s.target - s.start) * ratio);
            }
            return;
        }
        auto &gpu = compute();
        gpu.ensureDevice();
        if(gpu.tweenPipeline) {
            gpu.jobs.resize(count);
            for(size_t i = 0; i < count; ++i) {
                const auto &s = samples[i];
                gpu.jobs[i] = { s.start, s.target, s.progress, s.weight, 0.0f };
            }
            if(gpu.run(count)) {
                for(size_t i = 0; i < count; ++i)
                    *samples[i].destination = static_cast<float>(gpu.values[i]);
                return;
            }
        }
        for(size_t i = 0; i < count; ++i) {
            const auto &s = samples[i];
            const double ratio =
                std::pow(std::clamp(static_cast<double>(s.progress), 0.0, 1.0),
                         static_cast<double>(s.weight));
            *s.destination =
                static_cast<float>(s.start + (s.target - s.start) * ratio);
        }
    }
    float sampleQueuedValue(float start, float target, float progress,
                            float weight) {
        float result{};
        const QueuedSample sample{ start, target, progress, weight, &result };
        sampleQueuedBatch(&sample, 1);
        return result;
    }

    MotionGpuTransfers motionGpuTransfers() { return transfers; }
    struct EmotePhysics::Resident : krkr::sdl::gpu::SharedDeviceResetObserver {
        struct Body {
            PhysicsVec3 p, v;
            double first, count, fx, fy, spring, bound, bend, phase, speed,
                volume, offset, vertical, sx, sy;
        };
        struct Wind {
            double remainder, seed, position[128], strength[128], active[128];
        };
        struct Snapshot {
            std::vector<Body> data;
            Wind wind{};
        };
        std::unique_ptr<Snapshot> saved;
        std::unique_ptr<Snapshot> readSnapshot();
        void BeforeDeviceReset() noexcept override {
            // All COW copies share the same immutable state until their next
            // update. Capture it once while the old device is still alive.
            try {
                saved = readSnapshot();
                if(saved)
                    ++transfers.resetSnapshots;
            } catch(...) {
                // Reset itself must complete. A later restore will report the
                // failure instead of silently restarting from stale positions.
            }
            device = nullptr;
        }
        struct Input {
            PhysicsVec3 start, delta, end, force;
            double scale, available;
        };
        static_assert(sizeof(Body) == 20 * sizeof(double));
        static_assert(sizeof(Wind) == 386 * sizeof(double));
        static_assert(sizeof(Input) == 14 * sizeof(double));
        std::shared_ptr<Compute> owner = computeOwner();
        SDL_GPUDevice *device{};
        int deviceGeneration{};
        SDL_GPUBuffer *state{};
        SDL_GPUBuffer *wind{};
        SDL_GPUBuffer *channels{};
        SDL_GPUBuffer *inputWire{};
        SDL_GPUTransferBuffer *upload{};
        SDL_GPUTransferBuffer *download{};
        size_t uploadCapacity{};
        size_t downloadCapacity{};
        // Two outstanding updates plus the fence of a dependent readback.
        std::array<SDL_GPUFence *, 3> pending{};
        Uint32 pendingCount{};
        size_t records{};
        std::vector<Input> inputs;
        bool inputsUploaded = false;
        bool channelsCurrent = false;
        // 每条规则对应一个连续的输出区间，低三位选择已命名的通道。
        std::vector<uint32_t> channelLayout;
        // 0 仍在变化，1 仅速度衰减，2 所有可观察状态均已固定。
        unsigned stationary = 0;

        ~Resident() override { release(); }

        static void encodeBody(const Body &body, float *out) {
            out[0] = static_cast<float>(body.p.x);
            out[1] = static_cast<float>(body.p.y);
            out[2] = static_cast<float>(body.p.z);
            out[3] = static_cast<float>(body.v.x);
            out[4] = static_cast<float>(body.v.y);
            out[5] = static_cast<float>(body.v.z);
            out[6] = static_cast<float>(body.first);
            out[7] = static_cast<float>(body.count);
            out[8] = static_cast<float>(body.fx);
            out[9] = static_cast<float>(body.fy);
            out[10] = static_cast<float>(body.spring);
            out[11] = static_cast<float>(body.bound);
            out[12] = static_cast<float>(body.bend);
            out[13] = static_cast<float>(body.phase);
            out[14] = static_cast<float>(body.speed);
            out[15] = static_cast<float>(body.volume);
            out[16] = static_cast<float>(body.offset);
            out[17] = static_cast<float>(body.vertical);
            out[18] = static_cast<float>(body.sx);
            out[19] = static_cast<float>(body.sy);
        }

        static void decodeBody(const float *in, Body &body) {
            body.p = PhysicsVec3(in[0], in[1], in[2]);
            body.v = PhysicsVec3(in[3], in[4], in[5]);
            body.first = static_cast<double>(in[6]);
            body.count = static_cast<double>(in[7]);
            body.fx = static_cast<double>(in[8]);
            body.fy = static_cast<double>(in[9]);
            body.spring = static_cast<double>(in[10]);
            body.bound = static_cast<double>(in[11]);
            body.bend = static_cast<double>(in[12]);
            body.phase = static_cast<double>(in[13]);
            body.speed = static_cast<double>(in[14]);
            body.volume = static_cast<double>(in[15]);
            body.offset = static_cast<double>(in[16]);
            body.vertical = static_cast<double>(in[17]);
            body.sx = static_cast<double>(in[18]);
            body.sy = static_cast<double>(in[19]);
        }

        static void encodeWind(const Wind &wind, float *out) {
            out[0] = static_cast<float>(wind.remainder);
            const uint32_t seed = static_cast<uint32_t>(wind.seed);
            std::memcpy(out + 1, &seed, sizeof(seed));
            for(size_t i = 0; i < 128; ++i) {
                out[2 + i] = static_cast<float>(wind.position[i]);
                out[130 + i] = static_cast<float>(wind.strength[i]);
                out[258 + i] = static_cast<float>(wind.active[i]);
            }
        }

        static void decodeWind(const float *in, Wind &wind) {
            wind.remainder = static_cast<double>(in[0]);
            uint32_t seed = 0;
            std::memcpy(&seed, in + 1, sizeof(seed));
            wind.seed = static_cast<double>(seed);
            for(size_t i = 0; i < 128; ++i) {
                wind.position[i] = static_cast<double>(in[2 + i]);
                wind.strength[i] = static_cast<double>(in[130 + i]);
                wind.active[i] = static_cast<double>(in[258 + i]);
            }
        }

        static void encodeInput(const Input &input, uint32_t layout,
                                float *out) {
            out[0] = static_cast<float>(input.start.x);
            out[1] = static_cast<float>(input.start.y);
            out[2] = static_cast<float>(input.start.z);
            out[3] = static_cast<float>(input.delta.x);
            out[4] = static_cast<float>(input.delta.y);
            out[5] = static_cast<float>(input.delta.z);
            out[6] = static_cast<float>(input.end.x);
            out[7] = static_cast<float>(input.end.y);
            out[8] = static_cast<float>(input.end.z);
            out[9] = static_cast<float>(input.force.x);
            out[10] = static_cast<float>(input.force.y);
            // 着色器只对 XY 施加外力。保留原来的 14 字布局。
            std::memcpy(out + 11, &layout, sizeof(layout));
            out[12] = static_cast<float>(input.scale);
            out[13] = static_cast<float>(input.available);
        }

        bool throttleUpdates() {
            if(pendingCount < 2)
                return true;
            // Bound transfer-buffer cycling even in a headless loop with no
            // render/present pacing. Completed updates need no blocking call.
            auto *oldest = pending[0];
            pending[0] = pending[1];
            --pendingCount;
            if(!SDL_QueryGPUFence(device, oldest))
                return waitAndRelease(device, &oldest, 1);
            SDL_ReleaseGPUFence(device, oldest);
            return true;
        }

        bool waitReadback(SDL_GPUFence *fence) {
            if(!fence)
                return false;
            // Submissions on the same device are ordered. Queue the consumer
            // before blocking, then join all outstanding work in a single wait.
            pending[pendingCount++] = fence;
            const bool ok =
                waitAndRelease(device, pending.data(), pendingCount);
            pendingCount = 0;
            return ok;
        }

        bool deviceCurrent() const {
            if(!device)
                return false;
            const SharedGpu current = sharedGpu(false);
            return current.device == device &&
                current.generation == deviceGeneration;
        }

        void release() {
            if(deviceCurrent()) {
                // No CPU consumer remains. SDL defers destruction of buffers
                // until submitted work stops referencing them.
                for(Uint32 i = 0; i < pendingCount; ++i)
                    SDL_ReleaseGPUFence(device, pending[i]);
                if(state)
                    SDL_ReleaseGPUBuffer(device, state);
                if(wind)
                    SDL_ReleaseGPUBuffer(device, wind);
                if(channels)
                    SDL_ReleaseGPUBuffer(device, channels);
                if(inputWire)
                    SDL_ReleaseGPUBuffer(device, inputWire);
                if(upload)
                    SDL_ReleaseGPUTransferBuffer(device, upload);
                if(download)
                    SDL_ReleaseGPUTransferBuffer(device, download);
            }
            pendingCount = 0;
            state = wind = channels = inputWire = nullptr;
            upload = download = nullptr;
            uploadCapacity = downloadCapacity = 0;
        }
        bool init(const EmotePhysics &p, Compute &gpu, Snapshot &initial) {
            device = gpu.device;
            deviceGeneration = gpu.deviceGeneration;
            if(!device || !gpu.physicsPipeline)
                return false;
            const size_t count = p.busts_.size() + p.chains_.size();
            if(count > std::numeric_limits<uint32_t>::max() / 24u)
                return false;
            inputs.resize(count + 1);
            channelLayout.resize(count + 1);
            auto &data = initial.data;
            data.resize(count);
            size_t k = 0;
            for(const auto &b : p.busts_) {
                Body j{};
                j.first = static_cast<double>(data.size());
                j.count = 1;
                j.fx = j.fy = b.rule.friction;
                j.spring = b.rule.spring;
                j.vertical = -1;
                j.offset = b.rule.offset;
                j.sx = b.rule.scaleX;
                j.sy = b.rule.scaleY;
                data[k++] = j;
                Body point{};
                point.p = b.anchor.initialized ? b.p : b.rule.p;
                point.v = b.anchor.initialized ? b.velocity : b.rule.pv;
                data.push_back(point);
            }
            for(const auto &c : p.chains_) {
                Body j{};
                j.first = static_cast<double>(data.size());
                j.count = static_cast<double>(c.p.size());
                j.fx = c.rule.frictionX;
                j.fy = c.rule.frictionY;
                j.spring = c.rule.bendRate;
                j.bound = c.rule.velocityBound;
                j.bend = c.bend;
                j.phase = c.phase;
                j.speed = c.rule.bendSpeed;
                j.offset = c.rule.offset;
                j.volume = c.rule.bendVolume;
                j.vertical = std::clamp(c.rule.udEffect, 0.0, j.count - 1);
                data[k++] = j;
                for(size_t i = 0; i < c.p.size(); ++i) {
                    const auto &seg = c.rule.segments[i];
                    Body point{};
                    point.p = c.anchor.initialized ? c.p[i] : seg.p;
                    point.v = c.anchor.initialized ? c.velocity[i] : seg.pv;
                    point.spring = seg.length;
                    point.sx = seg.scaleX;
                    point.sy = seg.scaleY;
                    data.push_back(point);
                }
            }
            auto &w = initial.wind;
            w.seed = p.windRandom_;
            w.remainder = p.windRemainder_;
            for(size_t i = 0; i < p.gusts_.size(); ++i) {
                w.position[i] = p.gusts_[i].position;
                w.strength[i] = p.gusts_[i].strength;
                w.active[i] = p.gusts_[i].active;
            }
            records = data.size();
            const size_t stateBytes = records * 20 * sizeof(float);
            const size_t windBytes = 386 * sizeof(float);
            const size_t inputBytes =
                inputs.size() * kPhysicsInputFloats * sizeof(float);
            const size_t channelBytes =
                count * (kPhysicsOutputFloats + 1) * sizeof(float);
            const uint64_t total =
                static_cast<uint64_t>(stateBytes) + windBytes + inputBytes;
            if(total > std::numeric_limits<Uint32>::max())
                return false;
            const SDL_GPUBufferUsageFlags rwUsage =
                SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ |
                SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
            state = createGpuBuffer(device, stateBytes, rwUsage);
            wind = createGpuBuffer(device, windBytes, rwUsage);
            channels = createGpuBuffer(device, channelBytes, rwUsage);
            inputWire = createGpuBuffer(
                device, inputBytes, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ);
            uploadCapacity = static_cast<size_t>(total);
            downloadCapacity = std::max(stateBytes + windBytes, channelBytes);
            upload = createTransferBuffer(device, uploadCapacity,
                                          SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD);
            download = createTransferBuffer(
                device, downloadCapacity, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD);
            return state && wind && channels && inputWire && upload && download;
        }

        bool dispatch(int steps, uint32_t slots, bool checkStationary,
                      size_t count, std::vector<std::array<double, 3>> &outputs,
                      const Snapshot *initial,
                      PhysicsChannelPreparation *work) {
            // gpuAdvance just refreshed the owner under the shared lock.
            if(!device || !owner || owner->device != device ||
               owner->deviceGeneration != deviceGeneration ||
               !owner->physicsPipeline || !state || !wind || !channels ||
               !inputWire || !upload || !download)
                return false;
            const size_t inputBytes =
                inputs.size() * kPhysicsInputFloats * sizeof(float);
            const bool publish = slots != 0;
            const size_t outputBytes =
                (slots + (checkStationary ? count : 0)) * sizeof(float);
            if(uploadCapacity < inputBytes || downloadCapacity < outputBytes)
                return false;
            if(!publish && !throttleUpdates())
                return false;
            if(!inputsUploaded) {
                void *mapped = SDL_MapGPUTransferBuffer(device, upload, true);
                if(!mapped)
                    return false;
                auto *wire = static_cast<float *>(mapped);
                for(size_t i = 0; i < inputs.size(); ++i)
                    encodeInput(inputs[i], channelLayout[i],
                                wire + i * kPhysicsInputFloats);
                if(initial) {
                    // Only the first dispatch needs the bodies and wind.
                    // Keep them after the inputs in one mapped transfer.
                    wire += inputs.size() * kPhysicsInputFloats;
                    for(size_t i = 0; i < records; ++i)
                        encodeBody(initial->data[i], wire + i * 20);
                    encodeWind(initial->wind, wire + records * 20);
                }
                SDL_UnmapGPUTransferBuffer(device, upload);
            }
            SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
            if(!cmd)
                return false;
            if(!inputsUploaded) {
                SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
                SDL_GPUTransferBufferLocation src{ upload, 0 };
                SDL_GPUBufferRegion dst{ inputWire, 0,
                                         static_cast<Uint32>(inputBytes) };
                SDL_UploadToGPUBuffer(copy, &src, &dst, true);
                if(initial) {
                    src.offset = static_cast<Uint32>(inputBytes);
                    dst = { state, 0,
                            static_cast<Uint32>(records * 20 * sizeof(float)) };
                    SDL_UploadToGPUBuffer(copy, &src, &dst, false);
                    src.offset += dst.size;
                    dst = { wind, 0, 386 * sizeof(float) };
                    SDL_UploadToGPUBuffer(copy, &src, &dst, false);
                }
                SDL_EndGPUCopyPass(copy);
            }
            SDL_GPUStorageBufferReadWriteBinding bindings[3]{};
            bindings[0].buffer = state;
            bindings[1].buffer = wind;
            bindings[2].buffer = channels;
            SDL_GPUComputePass *pass =
                SDL_BeginGPUComputePass(cmd, nullptr, 0, bindings, 3);
            SDL_BindGPUComputePipeline(pass, owner->physicsPipeline);
            SDL_GPUBuffer *readonly = inputWire;
            SDL_BindGPUComputeStorageBuffers(pass, 0, &readonly, 1);
            GpuMeta meta{ static_cast<int32_t>(count),
                          static_cast<int32_t>(steps),
                          static_cast<int32_t>(slots),
                          checkStationary ? 1 : 0 };
            SDL_PushGPUComputeUniformData(cmd, 0, &meta, sizeof(meta));
            SDL_DispatchGPUCompute(pass, 1, 1, 1);
            SDL_EndGPUComputePass(pass);
            if(publish) {
                SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
                SDL_GPUBufferRegion region{ channels, 0,
                                            static_cast<Uint32>(outputBytes) };
                SDL_GPUTransferBufferLocation out{ download, 0 };
                SDL_DownloadFromGPUBuffer(copy, &region, &out);
                SDL_EndGPUCopyPass(copy);
            }
            SDL_GPUFence *fence = submitCompute(cmd);
            if(!fence)
                return false;
            if(initial)
                ++transfers.stateUploads;
            if(!inputsUploaded)
                ++transfers.inputUploads;
            inputsUploaded = true;
            ++dispatches;
            if(!publish) {
                pending[pendingCount++] = fence;
                return true;
            }
            // 图层参数接收方与本帧通道值无关。提交后再遍历一次，在
            // GPU 运行期间准备，绝不提前映射下载缓冲。
            if(work)
                work->prepare();
            if(work && SDL_QueryGPUFence(device, fence)) {
                // 同一队列的最后一笔已完成，之前的未观察更新也已完成。
                SDL_ReleaseGPUFence(device, fence);
                while(pendingCount)
                    SDL_ReleaseGPUFence(device, pending[--pendingCount]);
            } else if(!waitReadback(fence))
                throw std::runtime_error(
                    "MotionPlayer cannot read physics channels");
            void *mapped = SDL_MapGPUTransferBuffer(device, download, false);
            if(!mapped)
                throw std::runtime_error(
                    "MotionPlayer cannot read physics channels");
            const auto *read = static_cast<const float *>(mapped);
            if(outputs.size() < count)
                outputs.resize(count);
            for(size_t i = 0; i < count; ++i) {
                const auto layout = channelLayout[i];
                size_t src = layout >> 3;
                for(unsigned c = 0; c < 3; ++c)
                    if(layout & (1u << c))
                        outputs[i][c] = read[src++];
            }
            if(checkStationary) {
                stationary = 2;
                for(size_t i = 0; i < count && stationary; ++i) {
                    if(!inputs[i].available)
                        continue;
                    const float stateFlag = read[slots + i];
                    stationary = std::min(stationary,
                                          stateFlag == 2.f       ? 2u
                                              : stateFlag == 1.f ? 1u
                                                                 : 0u);
                }
            }
            SDL_UnmapGPUTransferBuffer(device, download);
            ++transfers.channelReads;
            if(auto *stats = krkr::frame_stats::current) {
                ++stats->motionChannelReads;
                stats->motionReadbackBytes += outputBytes;
            }
            return true;
        }
    };

    auto EmotePhysics::Resident::readSnapshot() -> std::unique_ptr<Snapshot> {
        const size_t stateBytes = records * 20 * sizeof(float);
        const size_t windBytes = 386 * sizeof(float);
        if(!device || !owner || !download ||
           downloadCapacity < stateBytes + windBytes)
            return {};
        auto result = std::make_unique<Snapshot>();
        result->data.resize(records);
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        if(!cmd)
            return {};
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        if(!copy) {
            SDL_CancelGPUCommandBuffer(cmd);
            return {};
        }
        SDL_GPUBufferRegion stateRegion{ state, 0,
                                         static_cast<Uint32>(stateBytes) };
        SDL_GPUTransferBufferLocation out{ download, 0 };
        SDL_DownloadFromGPUBuffer(copy, &stateRegion, &out);
        SDL_GPUBufferRegion windRegion{ wind, 0,
                                        static_cast<Uint32>(windBytes) };
        out.offset = static_cast<Uint32>(stateBytes);
        SDL_DownloadFromGPUBuffer(copy, &windRegion, &out);
        SDL_EndGPUCopyPass(copy);
        SDL_GPUFence *fence = submitCompute(cmd);
        if(!waitReadback(fence))
            return {};
        void *mapped = SDL_MapGPUTransferBuffer(device, download, false);
        if(!mapped)
            return {};
        const auto *wire = static_cast<const float *>(mapped);
        for(size_t i = 0; i < records; ++i)
            decodeBody(wire + i * 20, result->data[i]);
        decodeWind(wire + records * 20, result->wind);
        SDL_UnmapGPUTransferBuffer(device, download);
        ++transfers.stateReads;
        if(auto *stats = krkr::frame_stats::current) {
            ++stats->motionStateReads;
            stats->motionReadbackBytes += stateBytes + windBytes;
        }
        return result;
    }

    void EmotePhysics::materialize() {
        if(!resident_)
            return;
        auto &r = *resident_;
        // Live snapshots are transient: the other copy can keep integrating.
        const auto live = r.deviceCurrent() ? r.readSnapshot() : nullptr;
        const auto *snapshot = live ? live.get() : r.saved.get();
        if(!snapshot)
            throw std::runtime_error(
                "MotionPlayer cannot recover resident physics state");
        const auto &data = snapshot->data;
        const auto &w = snapshot->wind;
        size_t k = 0, point = busts_.size() + chains_.size();
        for(auto &b : busts_) {
            if(b.anchor.initialized) {
                b.p = data[point].p;
                b.velocity = data[point].v;
            }
            ++point;
            ++k;
        }
        for(auto &c : chains_) {
            c.bend = data[k].bend;
            c.phase = data[k++].phase;
            for(size_t i = 0; i < c.p.size(); ++i, ++point) {
                if(c.anchor.initialized) {
                    c.p[i] = data[point].p;
                    c.velocity[i] = data[point].v;
                }
            }
        }
        windRandom_ = static_cast<uint32_t>(w.seed);
        if(!restartWind_) {
            windRemainder_ = w.remainder;
            for(size_t i = 0; i < gusts_.size(); ++i)
                gusts_[i] = { w.position[i], w.strength[i], w.active[i] != 0 };
        }
        resident_.reset();
    }

    bool EmotePhysics::gpuAdvance(int steps, bool namedOnly,
                                  PhysicsChannelPreparation *work) {
        if(empty())
            return false;
        auto &gpu = compute();
        gpu.ensureDevice();
        if(resident_ &&
           (!resident_->device || resident_.use_count() > 1 ||
            resident_->owner.get() != &gpu || resident_->device != gpu.device ||
            resident_->deviceGeneration != gpu.deviceGeneration))
            materialize();
        if(!gpu.physicsPipeline)
            return false;
        // Keep the CPU state authoritative until the first upload and
        // dispatch succeed. A failed initial submit must not read GPU garbage.
        std::shared_ptr<Resident> next;
        std::unique_ptr<Resident::Snapshot> initial;
        if(!resident_) {
            next = std::make_shared<Resident>();
            initial = std::make_unique<Resident::Snapshot>();
            if(!next->init(*this, gpu, *initial) ||
               !krkr::sdl::gpu::ObserveSharedDeviceReset(gpu.device, next))
                return false;
        }
        auto &r = resident_ ? *resident_ : *next;
        uint32_t slots = 0;
        bool fixedInputs = namedOnly && !wind_ && !restartWind_ && steps > 0;
        size_t k = 0;
        // For zero steps only the output stage runs. Its inputs are the
        // resident bodies, anchor availability, end positions and scales.
        // Wind reset is a separate side effect even when no step advances.
        bool reuse = steps == 0 && !restartWind_ && r.channelsCurrent;
        auto prepare = [&](const auto &b, PhysicsVec3 force, double scale,
                           uint32_t mask) {
            auto &layout = r.channelLayout[k];
            if(!b.anchor.available)
                mask = 0;
            const uint32_t nextLayout = (slots << 3) | mask;
            if(layout != nextLayout) {
                layout = nextLayout;
                r.inputsUploaded = false;
                reuse = false;
            }
            slots += (mask & 1u) + ((mask >> 1) & 1u) + (mask >> 2);
            auto &in = r.inputs[k++];
            const auto previous = in;
            const auto &a = b.anchor;
            in.available = a.available;
            if(a.available) {
                fixedInputs &= a.previous.x == a.current.x &&
                    a.previous.y == a.current.y && a.previous.z == a.current.z;
                in.start = b.rule.op + a.previous - a.origin;
                in.delta = a.current - a.previous;
                in.end = b.rule.op + a.current - a.origin;
                in.force = force + PhysicsVec3(0, b.rule.gravity);
                in.scale = scale;
            }
            if(std::memcmp(&previous, &in, sizeof(in)) != 0) {
                r.inputsUploaded = false;
                if(reuse)
                    reuse = previous.available == in.available &&
                        std::memcmp(&previous.end, &in.end, sizeof(in.end)) ==
                            0 &&
                        std::memcmp(&previous.scale, &in.scale,
                                    sizeof(in.scale)) == 0;
            }
        };
        auto selected = [&](const std::string &name, unsigned bit) {
            return !namedOnly || !name.empty() ? 1u << bit : 0u;
        };
        for(const auto &b : busts_)
            prepare(b, bustForce, bustScale,
                    selected(b.rule.varLr, 0) | selected(b.rule.varUd, 1));
        for(const auto &c : chains_)
            prepare(c, c.hair ? hairForce : partsForce,
                    c.hair ? hairScale : partsScale,
                    selected(c.rule.varLrm, 0) | selected(c.rule.varLr, 1) |
                        selected(c.rule.varUd, 2));
        auto &cfg = r.inputs.back();
        const auto previousCfg = cfg;
        cfg.start = { windStart_, windGoal_, windSpeed_ };
        cfg.delta = { windMin_, windMax_ };
        cfg.end.x = rotation;
        cfg.available = wind_;
        cfg.scale = restartWind_;
        if(std::memcmp(&previousCfg, &cfg, sizeof(cfg)) != 0)
            r.inputsUploaded = false;
        if(!r.inputsUploaded)
            r.stationary = 0;
        // 只有输入逐位未变、锚点没有位移且风场关闭才允许延续静止证明。
        const bool steady =
            fixedInputs && slots && r.channelsCurrent && r.stationary;
        if(reuse || (steady && r.stationary == 2)) {
            ++transfers.channelReuses;
            return true;
        }
        const bool checkStationary =
            fixedInputs && slots && r.inputsUploaded && !steady;
        if(!steady)
            r.stationary = 0;
        r.channelsCurrent = false;
        if(!steps && !slots && !restartWind_)
            return true;
        if(slots)
            outputs_.resize(k);
        // 速度仍在衰减时按原次序派发，后续运动和调试快照仍得到精确速度。
        if(!r.dispatch(steps, steady ? 0 : slots, checkStationary, k, outputs_,
                       initial.get(), work)) {
            materialize();
            return false;
        }
        if(next)
            resident_ = std::move(next);
        restartWind_ = false;
        if(steady)
            ++transfers.channelReuses;
        r.channelsCurrent = slots != 0;
        return true;
    }
} // namespace motion::detail
