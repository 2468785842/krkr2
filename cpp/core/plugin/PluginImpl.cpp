//---------------------------------------------------------------------------
/*
        TVP2 ( T Visual Presenter 2 )  A script authoring tool
        Copyright (C) 2000 W.Dee <dee@kikyou.info> and contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// "Plugins" class implementation / Service for plug-ins
//---------------------------------------------------------------------------
#include <set>
#include <algorithm>
#include <functional>
#include <wctype.h>

#include "TVPLog.h"

#include "tjsCommHead.h"

#include "ScriptMgnIntf.h"
#include "PluginImpl.h"

#include "StorageImpl.h"

#include "EventIntf.h"
#include "TransIntf.h"
#include "tjsArray.h"
#include "DebugIntf.h"

#include "tjs.h"
#include "tjsConfig.h"
#include "ncbind.hpp"

#include "FilePathUtil.h"
#include "Application.h"
#include "SysInitImpl.h"

#ifdef _MSC_VER
#define strcasecmp _stricmp
#endif

//---------------------------------------------------------------------------
bool TVPLoadInternalPlugin(const ttstr &_name);

// Script-visible plug-in ids are always "xxx.dll" (games hard-code
// Plugins.link("psbfile.dll")), while the physical artifact differs per
// platform: Windows "xxx.dll", other platforms "xxx.dll.so". Reduce any of
// those spellings to the single script-visible id so the same link call
// behaves identically everywhere.
//
// Only a known set of suffixes is stripped: "foo.bar" keeps its dotted stem.
ttstr TVPGetPluginModuleId(const ttstr &_name) {
    ttstr name(TVPExtractStorageName(_name));
    name.ToLowerCase();

    static const tjs_char *const kSuffixes[] = {
        TJS_W(".tpm"),
        TJS_W(".dll"),
    };
    for(const tjs_char *suffix : kSuffixes) {
        const size_t suffixlen = TJS_strlen(suffix);
        const size_t len = name.length();
        if(len <= suffixlen)
            continue;
        if(name.c_str()[len - suffixlen] != suffix[0])
            continue;
        if(TJS_strncmp(name.c_str() + len - suffixlen, suffix, suffixlen) == 0) {
            name = ttstr(name.c_str(), len - suffixlen);
            break;
        }
    }

    if(name.IsEmpty())
        return name;

    // Android/iOS ship modules with the usual "lib" prefix.
    const tjs_char *p = name.c_str();
    if(name.length() > 3 && p[0] == TJS_W('l') && p[1] == TJS_W('i') &&
       p[2] == TJS_W('b'))
        name = ttstr(p + 3);

    if(name.IsEmpty())
        return name;
    return name + TJS_W(".dll");
}

//---------------------------------------------------------------------------
// Windows plugins this runtime doesn't provide and that games test for
// (try { Plugins.link(...) } catch, then their own fallback): linking them
// fails, as a missing plugin does on Windows. Other unknown plugins are only
// logged, so games that link optional ones unchecked still start.
static bool TVPIsUnavailablePlugin(const ttstr &name) {
    // Windows plugins games test for and work without: linking one fails, so
    // the game's own fallback runs (krkrsteam.dll: Steam releases set
    // Steam = void and go on without achievements).
    static const tjs_char *const kUnavailable[] = {TJS_W("gfxeffect.dll"),
                                                   TJS_W("krkrsteam.dll")};
    ttstr base = name;
    const tjs_char *s = base.c_str();
    for(const tjs_char *p = s; *p; ++p)
        if(*p == TJS_W('/') || *p == TJS_W('\\'))
            s = p + 1;
    ttstr file(s);
    file.ToLowerCase();
    for(const tjs_char *entry : kUnavailable)
        if(file == entry)
            return true;
    return false;
}

void TVPLoadPlugin(const ttstr &name) {
    auto pluginName = name;
    if(TVPLoadInternalPlugin(pluginName)) {
        G_PluginLog.debug("Loading Plugin: {} Success", name.AsU8String());
    } else if(TVPIsUnavailablePlugin(name)) {
        G_PluginLog.error("Loading Plugin: {} not available", name.AsU8String());
        TVPThrowExceptionMessage(
            (ttstr(TJS_W("Plugin not available: ")) + name).c_str());
    } else {
        G_PluginLog.error("Loading Plugin: {} Failed", name.AsU8String());
    }
}

//---------------------------------------------------------------------------
bool TVPUnloadPlugin(const ttstr &name) {
    // unload plugin
    return true;
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// plug-in autoload support
//---------------------------------------------------------------------------
struct tTVPFoundPlugin {
    std::string Path;
    std::string Name;

    bool operator<(const tTVPFoundPlugin &rhs) const { return Name < rhs.Name; }
};

static tjs_int TVPAutoLoadPluginCount = 0;

static void TVPSearchPluginsAt(std::vector<tTVPFoundPlugin> &list,
                               std::string folder) {
    TVPListDir(folder, [&](const std::string &filename, int mask) {
        if(mask & S_IFREG) {
            if(!strcasecmp(filename.c_str() + filename.length() - 4, ".tpm")) {
                tTVPFoundPlugin fp;
                fp.Path = folder;
                fp.Name = filename;
                list.emplace_back(fp);
            }
        }
    });
}

// Built-in plug-ins are registered statically and have no file on disk, but
// KAG decides whether to load a plug-in with CanLoadPlugin(), which only asks
// Storages.isExistentStorage(). Publish every internal module as a virtual
// entry under "<project>plugin/<id>" so those checks succeed without shipping
// a plugin/ directory.
static void TVPPublishInternalPluginsToStorage() {
    const ttstr pluginDir = TVPGetAppPath() + TJS_W("plugin/");
    ncbAutoRegister::EnumModules([&](const ttstr &module) {
        TVPRegisterVirtualStorageFile(pluginDir + module);
    });
    TVPClearStorageCaches();
}

void TVPLoadInternalPlugins() {
    ncbAutoRegister::AllRegist();
    ncbAutoRegister::LoadModule(TJS_W("xp3filter.dll"));
    TVPPublishInternalPluginsToStorage();
}


//---------------------------------------------------------------------------
bool TVPLoadInternalPlugin(const ttstr &_name) {
    return ncbAutoRegister::LoadModule(TVPGetPluginModuleId(_name));
}

void tvpLoadPlugins() {
    TVPLoadInternalPlugins();
    // This function searches plugins which have an extension of
    // ".tpm" in the default path:
    //    1. a folder which holds kirikiri executable
    //    2. "plugin" folder of it
    // Plugin load order is to be decided using its name;
    // aaa.tpm is to be loaded before aab.tpm (sorted by ASCII order)

    // search plugins from path: (exepath), (exepath)\system,
    // (exepath)\plugin
    std::vector<tTVPFoundPlugin> list;

    std::string exepath = ExtractFileDir(TVPNativeProjectDir.AsU8String());

    TVPSearchPluginsAt(list, exepath);
    TVPSearchPluginsAt(list, exepath + "/system");
    TVPSearchPluginsAt(list, exepath + "/plugin");

    // sort by filename
    std::sort(list.begin(), list.end());

    // load each plugin
    TVPAutoLoadPluginCount = (tjs_int)list.size();
    for(auto &i : list) {
        TVPAddImportantLog(ttstr(TJS_W("(info) Loading ")) +
                           ttstr(i.Name.c_str()));
        TVPLoadPlugin((i.Path + "/" + i.Name).c_str());
    }
}

//---------------------------------------------------------------------------
tjs_int TVPGetAutoLoadPluginCount() { return TVPAutoLoadPluginCount; }

//---------------------------------------------------------------------------
// some service functions for plugin
//---------------------------------------------------------------------------
#include <zlib.h>

int ZLIB_uncompress(unsigned char *dest, unsigned long *destlen,
                    const unsigned char *source, unsigned long sourcelen) {
    return uncompress(dest, destlen, source, sourcelen);
}

//---------------------------------------------------------------------------
int ZLIB_compress(unsigned char *dest, unsigned long *destlen,
                  const unsigned char *source, unsigned long sourcelen) {
    return compress(dest, destlen, source, sourcelen);
}

//---------------------------------------------------------------------------
int ZLIB_compress2(unsigned char *dest, unsigned long *destlen,
                   const unsigned char *source, unsigned long sourcelen,
                   int level) {
    return compress2(dest, destlen, source, sourcelen, level);
}
//---------------------------------------------------------------------------
#include "md5.h"

static char TVP_assert_md5_state_t_size[(sizeof(TVP_md5_state_t) >=
                                         sizeof(md5_state_t))];

// if this errors, sizeof(TVP_md5_state_t) is not equal to
// sizeof(md5_state_t). sizeof(TVP_md5_state_t) must be equal to
// sizeof(md5_state_t).
//---------------------------------------------------------------------------
void TVP_md5_init(TVP_md5_state_t *pms) { md5_init((md5_state_t *)pms); }

//---------------------------------------------------------------------------
void TVP_md5_append(TVP_md5_state_t *pms, const tjs_uint8 *data, int nbytes) {
    md5_append((md5_state_t *)pms, (const md5_byte_t *)data, nbytes);
}

//---------------------------------------------------------------------------
void TVP_md5_finish(TVP_md5_state_t *pms, tjs_uint8 *digest) {
    md5_finish((md5_state_t *)pms, digest);
}

//---------------------------------------------------------------------------
bool TVPRegisterGlobalObject(const tjs_char *name, iTJSDispatch2 *dsp) {
    // register given object to global object
    tTJSVariant val(dsp);
    iTJSDispatch2 *global = TVPGetScriptDispatch();
    tjs_error er;
    try {
        er = global->PropSet(TJS_MEMBERENSURE, name, nullptr, &val, global);
    } catch(...) {
        global->Release();
        return false;
    }
    global->Release();
    return TJS_SUCCEEDED(er);
}

//---------------------------------------------------------------------------
bool TVPRemoveGlobalObject(const tjs_char *name) {
    // remove registration of global object
    iTJSDispatch2 *global = TVPGetScriptDispatch();
    if(!global)
        return false;
    tjs_error er;
    try {
        er = global->DeleteMember(0, name, nullptr, global);
    } catch(...) {
        global->Release();
        return false;
    }
    global->Release();
    return TJS_SUCCEEDED(er);
}

//---------------------------------------------------------------------------
void TVPDoTryBlock(tTVPTryBlockFunction tryblock,
                   tTVPCatchBlockFunction catchblock,
                   tTVPFinallyBlockFunction finallyblock, void *data) {
    try {
        tryblock(data);
    } catch(const eTJS &e) {
        if(finallyblock)
            finallyblock(data);
        tTVPExceptionDesc desc;
        desc.type = TJS_W("eTJS");
        desc.message = e.getMessage();
        if(catchblock(data, desc))
            throw;
        return;
    } catch(...) {
        if(finallyblock)
            finallyblock(data);
        tTVPExceptionDesc desc;
        desc.type = TJS_W("unknown");
        if(catchblock(data, desc))
            throw;
        return;
    }
    if(finallyblock)
        finallyblock(data);
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// TVPCreateNativeClass_Plugins
//---------------------------------------------------------------------------
tTJSNativeClass *TVPCreateNativeClass_Plugins() {
    auto *cls = new tTJSNC_Plugins();

    // setup some platform-specific members
    //---------------------------------------------------------------------------

    //-- methods

    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ link) {

        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;

        ttstr name = *param[0];

        TVPLoadPlugin(name);

        return TJS_S_OK;
    }
    TJS_END_NATIVE_STATIC_METHOD_DECL_OUTER(
        /*object to register*/ cls,
        /*func. name*/ link)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(/*func. name*/ unlink) {
        if(numparams < 1)
            return TJS_E_BADPARAMCOUNT;

        ttstr name = *param[0];

        bool res = TVPUnloadPlugin(name);

        if(result)
            *result = (tjs_int)res;

        return TJS_S_OK;
    }
    TJS_END_NATIVE_STATIC_METHOD_DECL_OUTER(
        /*object to register*/ cls,
        /*func. name*/ unlink)
    //----------------------------------------------------------------------
    TJS_BEGIN_NATIVE_METHOD_DECL(getList) {
        iTJSDispatch2 *array = TJSCreateArrayObject();
        try {
            tjs_int idx = 0;
            for(const ttstr &name : TVPRegisteredPlugins) {
                tTJSVariant val(name);
                array->PropSetByNum(TJS_MEMBERENSURE, idx++, &val, array);
            }
            if(result)
                *result = tTJSVariant(array, array);
        } catch(...) {
            array->Release();
            throw;
        }
        array->Release();
        return TJS_S_OK;
    }
    TJS_END_NATIVE_STATIC_METHOD_DECL_OUTER(cls, getList)
    //---------------------------------------------------------------------------

    //---------------------------------------------------------------------------
    return cls;
}
//---------------------------------------------------------------------------
