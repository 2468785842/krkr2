#include "tjsCommHead.h"
#include "host/WritableStorage.h"

ttstr TVPGetDataPath() {
    return krkr::host::RequireWritableStorage()->WritableDirectory();
}
