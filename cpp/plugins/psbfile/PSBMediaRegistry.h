#pragma once

#include <memory>
#include <utility>
#include <vector>

#include "tjs.h"
#include "PSBFile.h"

namespace PSB {
    void initPSBMedia();
    void deInitPSBMedia();

    using ResourceEntries =
        std::vector<std::pair<ttstr, std::shared_ptr<PSBResource>>>;
    ResourceEntries
    prepareRootResources(const std::shared_ptr<const PSBDictionary> &root);
    void registerPreparedResources(const std::vector<ttstr> &containers,
                                   const ResourceEntries &entries);

    void
    registerRootResources(const ttstr &container,
                          const std::shared_ptr<const PSBDictionary> &root);
    void
    registerRootResources(const std::vector<ttstr> &containers,
                          const std::shared_ptr<const PSBDictionary> &root);

    void registerRootResources(const ttstr &container, const PSBFile &file);
    void registerRootResources(const std::vector<ttstr> &containers,
                               const PSBFile &file);
} // namespace PSB
