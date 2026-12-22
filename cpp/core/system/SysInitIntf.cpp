//---------------------------------------------------------------------------
/*
        TVP2 ( T Visual Presenter 2 )  A script authoring tool
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// System Initialization and Uninitialization
//---------------------------------------------------------------------------
#include "tjsCommHead.h"

#include <vector>
#include <algorithm>
#include <functional>

#include "tjsUtils.h"
#include "TVPPlatform.h"
#include "SysInitIntf.h"
#include "SysInitImpl.h"
#include "ScriptMgnIntf.h"
#include "tvpgl.h"

//---------------------------------------------------------------------------
// global data
//---------------------------------------------------------------------------
ttstr TVPProjectDir; // project directory (in unified storage name)
ttstr TVPDataPath; // data directory (in unified storage name)
//---------------------------------------------------------------------------

extern void TVPGL_C_Init();

//---------------------------------------------------------------------------
// TVPSystemInit : Entire System Initialization
//---------------------------------------------------------------------------
void TVPSystemInit() {
#if !defined(TVP_PLATFORM_WINDOWS)
#ifndef TVP_PLATFORM_IOS
    if(!TVPProtectInit())
        return;
#endif
#ifdef USING_PROTECT
    while(!TVPProtectInit()) {
        TVPUpdateLicense();
    }
#endif
#endif

    TVPBeforeSystemInit();

    TVPInitScriptEngine();

    TVPInitTVPGL();
    //	TVPGL_C_Init();

    TVPAfterSystemInit();
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// TVPSystemUninit : System shutdown, cleanup, etc...
//---------------------------------------------------------------------------
static void TVPCauseAtExit();
static void TVPCausePrepareAtExit();

bool TVPSystemUninitCalled = false;
bool TVPUninitKeepsProcess = false;

void TVPSystemUninit() {
    if(TVPSystemUninitCalled)
        return;
    TVPSystemUninitCalled = true;

    TVPBeforeSystemUninit();

    TVPUninitTVPGL();

    try {
        TVPUninitScriptEngine();
    } catch(...) {
        // ignore errors
    }

    TVPAfterSystemUninit();

    if(TVPUninitKeepsProcess)
        TVPCausePrepareAtExit();
    else
        TVPCauseAtExit();
}

extern void TVPResetScriptEngineForRestart();
extern bool TVPTerminated;

void TVPPrepareSystemRestart() {
    TVPSystemUninitCalled = false;
    TVPTerminated = false;
    TVPResetScriptEngineForRestart();
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// TVPAddAtExitHandler related
//---------------------------------------------------------------------------
struct tTVPAtExitInfo {
    tTVPAtExitInfo(tjs_int pri, void (*handler)()) {
        Priority = pri, Handler = handler;
    }

    tjs_int Priority;

    void (*Handler)();

    bool operator<(const tTVPAtExitInfo &r) const {
        return this->Priority < r.Priority;
    }

    bool operator>(const tTVPAtExitInfo &r) const {
        return this->Priority > r.Priority;
    }

    bool operator==(const tTVPAtExitInfo &r) const {
        return this->Priority == r.Priority;
    }
};

static std::vector<tTVPAtExitInfo> *TVPAtExitInfos = nullptr;
static bool TVPAtExitShutdown = false;

//---------------------------------------------------------------------------
void TVPAddAtExitHandler(tjs_int pri, void (*handler)()) {
    if(TVPAtExitShutdown)
        return;

    if(!TVPAtExitInfos)
        TVPAtExitInfos = new std::vector<tTVPAtExitInfo>();
    TVPAtExitInfos->emplace_back(pri, handler);
}

//---------------------------------------------------------------------------
// The process goes on (an embedded host opens another game): only the
// handlers that end the game's own state (events, video, layer extensions)
// run; they stay registered for the next game.
static void TVPCausePrepareAtExit() {
    if(TVPAtExitShutdown || !TVPAtExitInfos)
        return;
    std::sort(TVPAtExitInfos->begin(), TVPAtExitInfos->end());
    for(auto &info : *TVPAtExitInfos) {
        if(info.Priority <= TVP_ATEXIT_PRI_PREPARE)
            info.Handler();
    }
}

static void TVPCauseAtExit() {
    if(TVPAtExitShutdown)
        return;
    TVPAtExitShutdown = true;

    std::sort(TVPAtExitInfos->begin(),
              TVPAtExitInfos->end()); // descending sort

    for(auto i = TVPAtExitInfos->begin(); i != TVPAtExitInfos->end(); ++i) {
        i->Handler();
    }

    delete TVPAtExitInfos;
}
//---------------------------------------------------------------------------
