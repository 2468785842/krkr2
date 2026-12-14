#include "ncbind.hpp"

// 移植自 krkrsdl3 @c774f5e plugins/extrans/extrans.cpp（见
// docs/reference/plugins.md）。 本仓库没有 TVPFont.h / TVPStorage.h，extrans
// 本身也不使用它们，直接去掉。

#include <vector>

#include "wave.h"
#include "mosaic.h"
#include "turn.h"
#include "rotatetrans.h"
#include "ripple.h"

#define NCB_MODULE_NAME TJS_W("extrans.dll")

void InitPlugin_extrans() {
    RegisterWaveTransHandlerProvider();
    RegisterMosaicTransHandlerProvider();
    RegisterTurnTransHandlerProvider();
    RegisterRotateTransHandlerProvider();
    RegisterRippleTransHandlerProvider();
}

void DonePlugin_extrans() {
    UnregisterWaveTransHandlerProvider();
    UnregisterMosaicTransHandlerProvider();
    UnregisterTurnTransHandlerProvider();
    UnregisterRotateTransHandlerProvider();
    UnregisterRippleTransHandlerProvider();
}

NCB_PRE_REGIST_CALLBACK(InitPlugin_extrans);
NCB_POST_UNREGIST_CALLBACK(DonePlugin_extrans);