#include "tjsCommHead.h"
#include "services/WritableStorage.h"

ttstr TVPGetDataPath() {
    return krkr::host::RequireWritableStorage()->WritableDirectory();
}
