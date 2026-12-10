//---------------------------------------------------------------------------
/*
        TVP2 ( T Visual Presenter 2 )  A script authoring tool
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// Definition of Messages and Message Related Utilities
//---------------------------------------------------------------------------
#pragma once

#include "TVPError.h"
#include "TVPMessages.h"
#include "TVPVersion.h"
#include "MsgI18n.h"

#define TVPThrowInternalError                                                  \
    TVPThrowExceptionMessage(TVPInternalError, __FILE__, __LINE__)
