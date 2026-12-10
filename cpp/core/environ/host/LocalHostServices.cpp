#include "LocalHostServices.h"

#include <utility>

namespace krkr::host {
    LocalServices::LocalServices(const std::filesystem::path &resourceDirectory,
                                 std::string writableDirectory) :
        resources(std::make_shared<assets::LocalAssetReader>(
            std::vector<std::filesystem::path>{ resourceDirectory })),
        storage(std::make_shared<LocalWritableStorage>(
            std::move(writableDirectory))) {}
} // namespace krkr::host
