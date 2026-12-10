//---------------------------------------------------------------------------
/*
        TJS2 Script Engine
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// message management
//---------------------------------------------------------------------------
#pragma once

#include "tjsVariant.h"
#include "tjsString.h"

namespace TJS {
    //---------------------------------------------------------------------------
    // this class maps message and its object
    //---------------------------------------------------------------------------
    extern void TJSAddRefMessageMapper();

    extern void TJSReleaseMessageMapper();

    class tTJSMessageHolder;

    extern void TJSRegisterMessageMap(const tjs_char *name,
                                      tTJSMessageHolder *holder);

    extern void TJSUnregisterMessageMap(const tjs_char *name);

    extern bool TJSAssignMessage(const tjs_char *name, const tjs_char *newmsg);

    extern ttstr TJSCreateMessageMapString();

    TJS_EXP_FUNC_DEF(ttstr, TJSGetMessageMapMessage, (const tjs_char *name));
    //---------------------------------------------------------------------------

    //---------------------------------------------------------------------------
    // a simple class to hold message
    // this holder should be created as a static object
    //---------------------------------------------------------------------------
    class tTJSMessageHolder {
        const tjs_char *Name;
        const tjs_char *DefaultMessage;
        tjs_char *AssignedMessage;
        bool Registered;

    public:
        tTJSMessageHolder(const tjs_char *name, const tjs_char *defmsg,
                          bool regist = true) {
            /* "name" and "defmsg" must point static area */
            AssignedMessage = nullptr;
            Name = name;
            DefaultMessage = defmsg;
            Registered = regist;
            TJSAddRefMessageMapper();
            if(Registered && Name)
                TJSRegisterMessageMap(Name, this);
        }

        ~tTJSMessageHolder() {
            if(Registered && Name)
                TJSUnregisterMessageMap(Name);
            if(AssignedMessage)
                delete[] AssignedMessage, AssignedMessage = nullptr;
            TJSReleaseMessageMapper();
        }

        void AssignMessage(const tjs_char *msg) {
            if(AssignedMessage)
                delete[] AssignedMessage, AssignedMessage = nullptr;
            if(!msg)
                return;
            AssignedMessage = new tjs_char[TJS_strlen(msg) + 1];
            TJS_strcpy(AssignedMessage, msg);
        }

        [[nodiscard]] const tjs_char *GetName() const { return Name; }
        [[nodiscard]] const tjs_char *GetDefaultMessage() const {
            return DefaultMessage;
        }
        [[nodiscard]] const tjs_char *GetAssignedMessage() const {
            return AssignedMessage;
        }
        [[nodiscard]] bool HasAssignedMessage() const {
            return AssignedMessage != nullptr;
        }

        operator const tjs_char *() const {
            return AssignedMessage ? AssignedMessage : DefaultMessage;
        }
        /* this function may called after destruction */
    };
    //---------------------------------------------------------------------------
} // namespace TJS

extern ttstr TVPGetMessageByLocale(const std::string &key);
