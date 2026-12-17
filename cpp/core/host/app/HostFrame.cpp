#include "HostFrame.h"

#include "Krkr2Profile.h"
#include "tjsCommHead.h"
#include "Application.h"
#include "FrameStep.h"
#include "RenderManager.h"
#include "TVPTimer.h"
#include "SdlGpu.h"

void TVPUpdateEngineFrame() {
    KRKR2_ZONE("engine.frame");
    krkr::event::UpdateFrame(
        [] {
            {
                krkr::sdl::gpu::DrawBatchScope batch;
                Application->Run();
            }
            krkr::sdl::gpu::AdvanceSharedScratchEpoch();
        },
        iTVPTexture2D::RecycleProcess);
    KRKR2_FRAME_END();
}

void TVPProcessEngineMessages() {
    krkr::event::MainThreadMessages().Dispatch();
    TVPTimer::ProgressAllTimer();
}
