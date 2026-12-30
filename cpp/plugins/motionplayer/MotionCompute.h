#pragma once
#include <array>
#include <cstdint>
#include <cstddef>

namespace motion::detail {
    struct EmoteTween;
    using TransformChannels = std::array<const EmoteTween *, 5>;
    std::array<double, 5> sampleTransforms(const TransformChannels &channels,
                                           double tick,
                                           bool allowSmallCpu = false);
    struct QueuedSample {
        float start, target, progress, weight;
        float *destination;
    };
    void sampleQueuedBatch(const QueuedSample *samples, size_t count,
                           bool allowSmallCpu = false);
    float sampleQueuedValue(float start, float target, float progress,
                            float weight);
    uint64_t motionGpuDispatches();
    struct MotionGpuTransfers {
        uint64_t stateUploads = 0, stateReads = 0, channelReads = 0;
        uint64_t inputUploads = 0, channelReuses = 0, tweenBatchReuses = 0;
        uint64_t deviceChecks = 0, fenceWaits = 0, tweenReads = 0;
        uint64_t resetSnapshots = 0;
    };
    MotionGpuTransfers motionGpuTransfers();
} // namespace motion::detail
