// PackinOne.dll: the retail "packed-in-one" plugin bundle.
//
// Games link it expecting the plugins it carries ("Plugins.link(\"PackinOne.dll\")"
// in KAG's system/Initialize.tjs) and then use their classes; Sabbat of the
// Witch dies on UILoader.tjs:6 because the bundle is what registers CSVParser.
// This build compiles those plugins in, so the bundle module only has to load
// them by name. Names and membership come from the string table of the shipped
// PackinOne.dll.
#include "PluginStub.h"
#include "ncbind.hpp"

#define NCB_MODULE_NAME TJS_W("PackinOne.dll")

namespace {
    const tjs_char *const BundledPlugins[] = {
        TJS_W("addFont.dll"),       TJS_W("csvParser.dll"),
        TJS_W("fstat.dll"),         TJS_W("layerExBTOA.dll"),
        TJS_W("layerExImage.dll"),  TJS_W("layerExRaster.dll"),
        TJS_W("savestruct.dll"),    TJS_W("scriptsEx.dll"),
        TJS_W("shrinkCopy.dll"),    TJS_W("systemEx.dll"),
    };

    void InitPlugin_PackinOne() {
        for(const tjs_char *name : BundledPlugins) {
            // Names this build does not implement simply stay unregistered:
            // callers see the plugin as absent, as they did before the bundle.
            ncbAutoRegister::LoadModule(name);
        }
    }
} // namespace

NCB_PRE_REGIST_CALLBACK(InitPlugin_PackinOne);
