#include "ArchiveFilename.h"

#include "HostDecls.h"
#include "MsgIntf.h"
#include "tjsEncoding.h"
#include <cstring>
#include <limits>

//---------------------------------------------------------------------------
void storeFilename(ttstr &name, const char *narrowName, const ttstr &filename) {
    // UTF-16 码元数不会超过 UTF-8 字节数，按字节数开缓冲足够。
    const size_t capacity = std::strlen(narrowName);
    if(capacity > std::numeric_limits<tjs_int>::max())
        TVPThrowExceptionMessage(TVPReadError);
    ttstr converted;
    tjs_char *p = converted.AllocBuffer(static_cast<tjs_uint>(capacity));
    const size_t len = TJS::encoding::WriteUtf16(p, capacity, narrowName);
    if(len == static_cast<size_t>(-1)) {
        ttstr msg("Filename is not encoded in UTF8 in archive:\n");
        TVPShowSimpleMessageBox(msg + filename, TJS_W("Error"));
        TVPThrowExceptionMessage(TJS_W("Invalid archive entry name"));
    }
    p[len] = 0;
    converted.FixLen();
    name = converted;
}
