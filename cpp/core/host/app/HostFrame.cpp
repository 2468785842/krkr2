#include "HostFrame.h"

#include "Krkr2Profile.h"
#include "tjsCommHead.h"
#include "Application.h"
#include "FrameStep.h"
#include "RenderManager.h"
#include "TVPTimer.h"

void TVPUpdateEngineFrame() {
    KRKR2_ZONE("engine.frame");
    krkr::event::UpdateFrame([] { Application->Run(); },
                             iTVPTexture2D::RecycleProcess);
    KRKR2_FRAME_END();
}

void TVPProcessEngineMessages() {
    krkr::event::MainThreadMessages().Dispatch();
    TVPTimer::ProgressAllTimer();
}
