//---------------------------------------------------------------------------
/*
        TVP2 ( T Visual Presenter 2 )  A script authoring tool
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// Simple Pseudo Random Generator
//---------------------------------------------------------------------------
#pragma once
//---------------------------------------------------------------------------

TJS_EXP_FUNC_DEF(void, TVPPushEnvironNoise, (const void *buf, tjs_int bufsize));

TJS_EXP_FUNC_DEF(void, TVPGetRandomBits128, (void *dest));

// Deterministic runs replace the environment-noise pool with bytes derived
// from the configured seed. Noise pushes that reached the pool before
// determinism was enabled (host/CLI startup, static initialization) must not
// leak wall-clock or address entropy into later Math.RandomGenerator seeds.
TJS_EXP_FUNC_DEF(void, TVPResetRandomSeedPool, (tjs_uint32 seed));

//---------------------------------------------------------------------------
