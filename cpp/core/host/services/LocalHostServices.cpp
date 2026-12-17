#include "LocalHostServices.h"

#include <utility>

namespace krkr::host {
    LocalServices::LocalServices(std::string writableDirectory) :
        storage(std::make_shared<LocalWritableStorage>(
            std::move(writableDirectory))) {}
} // namespace krkr::host
