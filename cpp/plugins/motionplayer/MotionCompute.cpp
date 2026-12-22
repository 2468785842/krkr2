#include "MotionCompute.h"
#include "EmoteTween.h"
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
            double kind;
            PhysicsVec3 anchor, force;
            double fx, fy;
        };
        static_assert(sizeof(Job) == 9 * sizeof(double));

        constexpr size_t kTweenJobFloats = 9;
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

        void storeJob(const Job &job, float *out) {
            out[0] = static_cast<float>(job.kind);
            out[1] = static_cast<float>(job.anchor.x);
            out[2] = static_cast<float>(job.anchor.y);
            out[3] = static_cast<float>(job.anchor.z);
            out[4] = static_cast<float>(job.force.x);
            out[5] = static_cast<float>(job.force.y);
            out[6] = static_cast<float>(job.force.z);
            out[7] = static_cast<float>(job.fx);
            out[8] = static_cast<float>(job.fy);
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

            Compute() { ensureDevice(); }

            ~Compute() { release(); }
            Compute(const Compute &) = delete;
            Compute &operator=(const Compute &) = delete;

            void forget() {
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
                if(!ensureDevice() || !tweenPipeline || jobs.size() < count)
                    return false;
                const size_t jobBytes = count * kTweenJobFloats * sizeof(float);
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
                auto *wire = static_cast<float *>(mapped);
                for(size_t i = 0; i < count; ++i)
                    storeJob(jobs[i], wire + i * kTweenJobFloats);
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
                SDL_GPUFence *fence =
                    SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
                if(!fence)
                    return false;
                const bool ready =
                    SDL_WaitForGPUFences(device, true, &fence, 1);
                SDL_ReleaseGPUFence(device, fence);
                if(!ready)
                    return false;
                mapped = SDL_MapGPUTransferBuffer(device, valueDownload, false);
                if(!mapped)
                    return false;
                const auto *read = static_cast<const float *>(mapped);
                values.resize(count);
                for(size_t i = 0; i < count; ++i)
                    values[i] = static_cast<double>(read[i]);
                SDL_UnmapGPUTransferBuffer(device, valueDownload);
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
                                           double tick) {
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
        auto &gpu = compute();
        gpu.ensureDevice();
        if(gpu.tweenPipeline) {
            gpu.jobs.assign(count, Job{});
            for(size_t k = 0; k < count; ++k) {
                auto &j = gpu.jobs[k];
                const auto &t = *channels[indices[k]];
                j.anchor = { t.from, t.to, t.start };
                j.force.x = tick;
                j.fx = t.duration;
                j.fy = t.easing;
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

    void sampleQueuedBatch(const QueuedSample *samples, size_t count) {
        if(!count)
            return;
        auto &gpu = compute();
        gpu.ensureDevice();
        if(gpu.tweenPipeline) {
            gpu.jobs.assign(count, Job{});
            for(size_t i = 0; i < count; ++i) {
                const auto &s = samples[i];
                auto &j = gpu.jobs[i];
                j.kind = 3;
                j.anchor = { s.start, s.target - s.start };
                j.fx = s.progress;
                j.fy = s.weight;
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
    struct EmotePhysics::Resident {
        struct Body {
            PhysicsVec3 p, v;
            double first, count, fx, fy, spring, bound, bend, phase, speed,
                volume, offset, vertical, sx, sy;
        };
        struct Wind {
            double remainder, seed, position[128], strength[128], active[128];
        };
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
        std::vector<SDL_GPUFence *> pending;
        size_t records{};
        std::vector<Input> inputs;

        ~Resident() { release(); }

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

        static void encodeInput(const Input &input, float *out) {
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
            out[11] = static_cast<float>(input.force.z);
            out[12] = static_cast<float>(input.scale);
            out[13] = static_cast<float>(input.available);
        }

        bool waitPending(bool all) {
            if(!device) {
                pending.clear();
                return false;
            }
            bool ok = true;
            auto waitOne = [&](SDL_GPUFence *fence) {
                if(!fence)
                    return;
                if(!SDL_WaitForGPUFences(device, true, &fence, 1))
                    ok = false;
                SDL_ReleaseGPUFence(device, fence);
            };
            if(all) {
                for(auto *fence : pending)
                    waitOne(fence);
                pending.clear();
                return ok;
            }
            while(pending.size() > 1) {
                SDL_GPUFence *fence = pending.front();
                pending.erase(pending.begin());
                waitOne(fence);
            }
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
            const bool current = deviceCurrent();
            if(current)
                waitPending(true);
            else
                pending.clear();
            if(current) {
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
            state = wind = channels = inputWire = nullptr;
            upload = download = nullptr;
            uploadCapacity = downloadCapacity = 0;
        }
        bool init(const EmotePhysics &p, Compute &gpu) {
            device = gpu.device;
            deviceGeneration = gpu.deviceGeneration;
            if(!device || !gpu.physicsPipeline)
                return false;
            const size_t count = p.busts_.size() + p.chains_.size();
            inputs.resize(count + 1);
            std::vector<Body> data(count);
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
            Wind w{};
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
                count * kPhysicsOutputFloats * sizeof(float);
            const SDL_GPUBufferUsageFlags rwUsage =
                SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ |
                SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
            state = createGpuBuffer(device, stateBytes, rwUsage);
            wind = createGpuBuffer(device, windBytes, rwUsage);
            channels = createGpuBuffer(device, channelBytes, rwUsage);
            inputWire = createGpuBuffer(
                device, inputBytes, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ);
            uploadCapacity = std::max(stateBytes + windBytes, inputBytes);
            downloadCapacity = std::max(stateBytes + windBytes, channelBytes);
            upload = createTransferBuffer(device, uploadCapacity,
                                          SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD);
            download = createTransferBuffer(
                device, downloadCapacity, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD);
            if(!state || !wind || !channels || !inputWire || !upload ||
               !download)
                return false;
            void *mapped = SDL_MapGPUTransferBuffer(device, upload, false);
            if(!mapped)
                return false;
            auto *wire = static_cast<float *>(mapped);
            for(size_t i = 0; i < data.size(); ++i)
                encodeBody(data[i], wire + i * 20);
            encodeWind(w, wire + records * 20);
            SDL_UnmapGPUTransferBuffer(device, upload);
            SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
            if(!cmd)
                return false;
            SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
            SDL_GPUTransferBufferLocation src{ upload, 0 };
            SDL_GPUBufferRegion dst{ state, 0,
                                     static_cast<Uint32>(stateBytes) };
            SDL_UploadToGPUBuffer(copy, &src, &dst, false);
            src.offset = static_cast<Uint32>(stateBytes);
            dst.buffer = wind;
            dst.offset = 0;
            dst.size = static_cast<Uint32>(windBytes);
            SDL_UploadToGPUBuffer(copy, &src, &dst, false);
            SDL_EndGPUCopyPass(copy);
            SDL_GPUFence *fence =
                SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
            if(!fence)
                return false;
            const bool ready = SDL_WaitForGPUFences(device, true, &fence, 1);
            SDL_ReleaseGPUFence(device, fence);
            if(!ready)
                return false;
            ++transfers.stateUploads;
            return true;
        }

        bool dispatch(int steps, bool publish, size_t count,
                      std::vector<std::array<double, 3>> &outputs) {
            if(!deviceCurrent() || !owner || !owner->physicsPipeline ||
               !state || !wind || !channels || !inputWire || !upload ||
               !download)
                return false;
            const size_t inputBytes =
                inputs.size() * kPhysicsInputFloats * sizeof(float);
            const size_t outputBytes =
                count * kPhysicsOutputFloats * sizeof(float);
            if(uploadCapacity < inputBytes || downloadCapacity < outputBytes)
                return false;
            if(!waitPending(publish)) {
                if(publish)
                    throw std::runtime_error(
                        "MotionPlayer cannot read physics channels");
                return false;
            }
            void *mapped = SDL_MapGPUTransferBuffer(device, upload, true);
            if(!mapped)
                return false;
            auto *wire = static_cast<float *>(mapped);
            for(size_t i = 0; i < inputs.size(); ++i)
                encodeInput(inputs[i], wire + i * kPhysicsInputFloats);
            SDL_UnmapGPUTransferBuffer(device, upload);
            SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
            if(!cmd)
                return false;
            SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
            SDL_GPUTransferBufferLocation src{ upload, 0 };
            SDL_GPUBufferRegion dst{ inputWire, 0,
                                     static_cast<Uint32>(inputBytes) };
            SDL_UploadToGPUBuffer(copy, &src, &dst, true);
            SDL_EndGPUCopyPass(copy);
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
                          static_cast<int32_t>(steps), 0, 0 };
            SDL_PushGPUComputeUniformData(cmd, 0, &meta, sizeof(meta));
            SDL_DispatchGPUCompute(pass, 1, 1, 1);
            SDL_EndGPUComputePass(pass);
            if(publish) {
                copy = SDL_BeginGPUCopyPass(cmd);
                SDL_GPUBufferRegion region{ channels, 0,
                                            static_cast<Uint32>(outputBytes) };
                SDL_GPUTransferBufferLocation out{ download, 0 };
                SDL_DownloadFromGPUBuffer(copy, &region, &out);
                SDL_EndGPUCopyPass(copy);
            }
            SDL_GPUFence *fence =
                SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
            if(!fence)
                return false;
            ++dispatches;
            if(!publish) {
                pending.push_back(fence);
                return true;
            }
            const bool ready = SDL_WaitForGPUFences(device, true, &fence, 1);
            SDL_ReleaseGPUFence(device, fence);
            if(!ready)
                throw std::runtime_error(
                    "MotionPlayer cannot read physics channels");
            mapped = SDL_MapGPUTransferBuffer(device, download, false);
            if(!mapped)
                throw std::runtime_error(
                    "MotionPlayer cannot read physics channels");
            const auto *read = static_cast<const float *>(mapped);
            if(outputs.size() < count)
                outputs.resize(count);
            for(size_t i = 0; i < count; ++i) {
                const float *srcOutput = read + i * kPhysicsOutputFloats;
                outputs[i] = { static_cast<double>(srcOutput[0]),
                               static_cast<double>(srcOutput[1]),
                               static_cast<double>(srcOutput[2]) };
            }
            SDL_UnmapGPUTransferBuffer(device, download);
            ++transfers.channelReads;
            return true;
        }
    };

    void EmotePhysics::materialize() {
        if(!resident_)
            return;
        auto &r = *resident_;
        if(!r.deviceCurrent()) {
            resident_.reset();
            return;
        }
        const size_t stateBytes = r.records * 20 * sizeof(float);
        const size_t windBytes = 386 * sizeof(float);
        if(!r.device || !r.owner || !r.download ||
           r.downloadCapacity < stateBytes + windBytes)
            throw std::runtime_error(
                "MotionPlayer cannot recover resident physics state");
        if(!r.waitPending(true))
            throw std::runtime_error(
                "MotionPlayer cannot recover resident physics state");
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(r.device);
        if(!cmd)
            throw std::runtime_error(
                "MotionPlayer cannot recover resident physics state");
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUBufferRegion stateRegion{ r.state, 0,
                                         static_cast<Uint32>(stateBytes) };
        SDL_GPUTransferBufferLocation out{ r.download, 0 };
        SDL_DownloadFromGPUBuffer(copy, &stateRegion, &out);
        SDL_GPUBufferRegion windRegion{ r.wind, 0,
                                        static_cast<Uint32>(windBytes) };
        out.offset = static_cast<Uint32>(stateBytes);
        SDL_DownloadFromGPUBuffer(copy, &windRegion, &out);
        SDL_EndGPUCopyPass(copy);
        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
        if(!fence)
            throw std::runtime_error(
                "MotionPlayer cannot recover resident physics state");
        const bool ready = SDL_WaitForGPUFences(r.device, true, &fence, 1);
        SDL_ReleaseGPUFence(r.device, fence);
        if(!ready)
            throw std::runtime_error(
                "MotionPlayer cannot recover resident physics state");
        void *mapped = SDL_MapGPUTransferBuffer(r.device, r.download, false);
        if(!mapped)
            throw std::runtime_error(
                "MotionPlayer cannot recover resident physics state");
        const auto *wire = static_cast<const float *>(mapped);
        std::vector<Resident::Body> data(r.records);
        for(size_t i = 0; i < r.records; ++i)
            Resident::decodeBody(wire + i * 20, data[i]);
        Resident::Wind w{};
        Resident::decodeWind(wire + r.records * 20, w);
        SDL_UnmapGPUTransferBuffer(r.device, r.download);
        ++transfers.stateReads;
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

    bool EmotePhysics::gpuAdvance(int steps, bool namedOnly) {
        if(empty())
            return false;
        auto &gpu = compute();
        gpu.ensureDevice();
        if(resident_ && !resident_->deviceCurrent())
            resident_.reset();
        if(resident_ &&
           (resident_.use_count() > 1 || resident_->owner.get() != &gpu ||
            resident_->device != gpu.device ||
            resident_->deviceGeneration != gpu.deviceGeneration))
            materialize();
        if(!gpu.physicsPipeline)
            return false;
        if(!resident_) {
            auto next = std::make_shared<Resident>();
            if(!next->init(*this, gpu))
                return false;
            resident_ = std::move(next);
        }
        auto &r = *resident_;
        bool publish = false;
        size_t k = 0;
        auto prepare = [&](const auto &b, PhysicsVec3 force, double scale,
                           bool named) {
            auto &in = r.inputs[k++];
            const auto &a = b.anchor;
            in.available = a.available;
            if(!a.available)
                return;
            publish |= !namedOnly || named;
            in.start = b.rule.op + a.previous - a.origin;
            in.delta = a.current - a.previous;
            in.end = b.rule.op + a.current - a.origin;
            in.force = force + PhysicsVec3(0, b.rule.gravity);
            in.scale = scale;
        };
        for(const auto &b : busts_)
            prepare(b, bustForce, bustScale,
                    !b.rule.varLr.empty() || !b.rule.varUd.empty());
        for(const auto &c : chains_)
            prepare(c, c.hair ? hairForce : partsForce,
                    c.hair ? hairScale : partsScale,
                    !c.rule.varLr.empty() || !c.rule.varLrm.empty() ||
                        !c.rule.varUd.empty());
        auto &cfg = r.inputs.back();
        cfg.start = { windStart_, windGoal_, windSpeed_ };
        cfg.delta = { windMin_, windMax_ };
        cfg.end.x = rotation;
        cfg.available = wind_;
        cfg.scale = restartWind_;
        if(publish)
            outputs_.resize(k);
        if(!r.dispatch(steps, publish, k, outputs_)) {
            materialize();
            return false;
        }
        restartWind_ = false;
        return true;
    }
} // namespace motion::detail
