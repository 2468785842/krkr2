// systemEx.dll: System environment/OS compatibility helpers bundled with
// PackinOne.  Only methods Windows games commonly probe are provided; desktop
// window APIs stay in windowEx.dll.

#include "ncbind.hpp"
#include "HostDecls.h"
#include "MsgIntf.h"
#include "PluginStub.h"
#include "tjsDictionary.h"
#include "tjsVariant.h"

#include <cstdio>
#include <string>

#define NCB_MODULE_NAME TJS_W("systemEx.dll")

namespace {
    struct SystemEx {
        static tjs_error noOp(tTJSVariant *result, tjs_int, tTJSVariant **,
                              iTJSDispatch2 *) {
            if(result)
                result->Clear();
            return TJS_S_OK;
        }

        static tjs_error zero(tTJSVariant *result, tjs_int, tTJSVariant **,
                              iTJSDispatch2 *) {
            if(result)
                *result = static_cast<tjs_int>(0);
            return TJS_S_OK;
        }

        static tjs_error emptyString(tTJSVariant *result, tjs_int,
                                     tTJSVariant **, iTJSDispatch2 *) {
            if(result)
                result->Clear();
            return TJS_S_OK;
        }

        static tjs_error confirm(tTJSVariant *result, tjs_int numparams,
                                 tTJSVariant **param, iTJSDispatch2 *) {
            if(numparams < 1 || !param[0])
                return TJS_E_BADPARAMCOUNT;
            const ttstr text = *param[0];
            ttstr caption(TJS_W("Confirm"));
            if(numparams >= 2 && param[1] && param[1]->Type() != tvtVoid)
                caption = *param[1];
            const int answer = TVPShowSimpleMessageBoxYesNo(text, caption);
            if(result)
                *result = (answer == 0);
            return TJS_S_OK;
        }

        static tjs_error getOSVersion(tTJSVariant *result, tjs_int,
                                      tTJSVariant **, iTJSDispatch2 *) {
            iTJSDispatch2 *info = TJSCreateDictionaryObject();
            if(!info)
                return TJS_E_FAIL;
            const auto set = [info](const tjs_char *name,
                                    const tTJSVariant &value) {
                info->PropSet(TJS_MEMBERENSURE, name, nullptr, &value, info);
            };
            set(TJS_W("major"), tTJSVariant(static_cast<tjs_int64>(10)));
            set(TJS_W("minor"), tTJSVariant(static_cast<tjs_int64>(0)));
            set(TJS_W("build"), tTJSVariant(static_cast<tjs_int64>(19045)));
            set(TJS_W("platform"), tTJSVariant(static_cast<tjs_int64>(2)));
            set(TJS_W("spmajor"), tTJSVariant(static_cast<tjs_int64>(0)));
            set(TJS_W("spminor"), tTJSVariant(static_cast<tjs_int64>(0)));
            set(TJS_W("servicepack"), tTJSVariant(ttstr()));
            set(TJS_W("suite"), tTJSVariant(static_cast<tjs_int64>(0)));
            if(result)
                *result = tTJSVariant(info, info);
            info->Release();
            return TJS_S_OK;
        }

        static tjs_error urlencode(tTJSVariant *result, tjs_int numparams,
                                   tTJSVariant **param, iTJSDispatch2 *) {
            if(numparams < 1 || !param[0])
                return TJS_E_BADPARAMCOUNT;
            const std::string text = ttstr(*param[0]).AsU8String();
            std::string out;
            out.reserve(text.size() * 3);
            static constexpr char kHex[] = "0123456789ABCDEF";
            for(unsigned char byte : text) {
                const bool safe = (byte >= 'A' && byte <= 'Z') ||
                    (byte >= 'a' && byte <= 'z') ||
                    (byte >= '0' && byte <= '9') || byte == '-' ||
                    byte == '_' || byte == '.' || byte == '~';
                if(safe) {
                    out.push_back(static_cast<char>(byte));
                } else {
                    out.push_back('%');
                    out.push_back(kHex[byte >> 4]);
                    out.push_back(kHex[byte & 0xf]);
                }
            }
            if(result)
                *result = ttstr(out);
            return TJS_S_OK;
        }

        static tjs_error urldecode(tTJSVariant *result, tjs_int numparams,
                                   tTJSVariant **param, iTJSDispatch2 *) {
            if(numparams < 1 || !param[0])
                return TJS_E_BADPARAMCOUNT;
            const std::string text = ttstr(*param[0]).AsU8String();
            std::string out;
            out.reserve(text.size());
            const auto hexValue = [](char c) -> int {
                if(c >= '0' && c <= '9')
                    return c - '0';
                if(c >= 'a' && c <= 'f')
                    return c - 'a' + 10;
                if(c >= 'A' && c <= 'F')
                    return c - 'A' + 10;
                return -1;
            };
            for(std::size_t i = 0; i < text.size(); ++i) {
                if(text[i] == '%' && i + 2 < text.size()) {
                    const int high = hexValue(text[i + 1]);
                    const int low = hexValue(text[i + 2]);
                    if(high >= 0 && low >= 0) {
                        out.push_back(static_cast<char>((high << 4) | low));
                        i += 2;
                        continue;
                    }
                }
                out.push_back(text[i]);
            }
            if(result)
                *result = ttstr(out);
            return TJS_S_OK;
        }

        static tjs_error writeRegValue(tTJSVariant *result, tjs_int,
                                       tTJSVariant **, iTJSDispatch2 *) {
            if(result)
                result->Clear();
            return TJS_S_OK;
        }
    };

    void PostRegistCallback() {
        iTJSDispatch2 *global = TVPGetScriptDispatch();
        if(!global)
            return;
        tTJSVariant systemVar;
        if(TJS_FAILED(global->PropGet(0, TJS_W("System"), nullptr, &systemVar,
                                      global))) {
            global->Release();
            return;
        }
        iTJSDispatch2 *system = systemVar.AsObjectNoAddRef();
        if(system) {
            const auto set = [system](const tjs_char *name, tjs_int64 value) {
                tTJSVariant variant(value);
                system->PropSet(TJS_MEMBERENSURE, name, nullptr, &variant,
                                system);
            };
            set(TJS_W("dacUnaware"), 0);
            set(TJS_W("dacSystemAware"), 1);
            set(TJS_W("dacPerMonitorAware"), 2);
            set(TJS_W("dacPerMonitorAwareV2"), 3);
            set(TJS_W("dacUnawareGdiScaled"), 4);
            set(TJS_W("llsApplicationDir"), 0x800);
            set(TJS_W("llsDefaultDirs"), 0xA00);
            set(TJS_W("llsSystem32"), 0x200);
            set(TJS_W("llsUserDirs"), 0x400);
        }
        global->Release();
    }
} // namespace

NCB_ATTACH_FUNCTION(writeRegValue, System, SystemEx::writeRegValue);
NCB_ATTACH_FUNCTION(writeEnvValue, System, SystemEx::noOp);
NCB_ATTACH_FUNCTION(urlencode, System, SystemEx::urlencode);
NCB_ATTACH_FUNCTION(urldecode, System, SystemEx::urldecode);
NCB_ATTACH_FUNCTION(confirm, System, SystemEx::confirm);
NCB_ATTACH_FUNCTION(waitForAppLock, System, SystemEx::noOp);
NCB_ATTACH_FUNCTION(setDpiAwareness, System, SystemEx::noOp);
NCB_ATTACH_FUNCTION(getOSVersion, System, SystemEx::getOSVersion);
NCB_ATTACH_FUNCTION(getKnownFolderPath, System, SystemEx::emptyString);
NCB_ATTACH_FUNCTION(processApplicationMessages, System, SystemEx::noOp);
NCB_ATTACH_FUNCTION(handleApplicationMessage, System, SystemEx::noOp);
NCB_ATTACH_FUNCTION(setDefaultDllDirectories, System, SystemEx::noOp);
NCB_ATTACH_FUNCTION(addDllDirectory, System, SystemEx::noOp);
NCB_ATTACH_FUNCTION(removeDllDirectory, System, SystemEx::noOp);
NCB_POST_REGIST_CALLBACK(PostRegistCallback);
