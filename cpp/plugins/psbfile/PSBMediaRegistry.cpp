#include "PSBMediaRegistry.h"

#include <algorithm>

#include "PSBMedia.h"
#include "PSBValue.h"
#include "StorageIntf.h"

#include "log/TVPLog.h"

namespace PSB {
    namespace {
        PSBMedia *psbMedia = nullptr;

        void collectResources(const std::shared_ptr<IPSBValue> &value,
                              std::vector<std::string> &path,
                              ResourceEntries &entries) {
            if(!value)
                return;
            switch(value->kind()) {
                case ValueKind::Resource: {
                    ttstr key;
                    for(size_t i = 0; i < path.size(); ++i) {
                        if(i)
                            key += TJS_W("/");
                        key += ttstr{ path[i] };
                    }
                    if(!key.IsEmpty()) {
                        entries.emplace_back(
                            key, std::static_pointer_cast<PSBResource>(value));
                    }
                    break;
                }
                case ValueKind::Dictionary:
                    for(const auto &[key, child] :
                        *static_cast<const PSBDictionary *>(value.get())) {
                        path.push_back(key);
                        collectResources(child, path, entries);
                        path.pop_back();
                    }
                    break;
                case ValueKind::List: {
                    size_t index = 0;
                    for(const auto &child :
                        *static_cast<const PSBList *>(value.get())) {
                        path.push_back(std::to_string(index++));
                        collectResources(child, path, entries);
                        path.pop_back();
                    }
                    break;
                }
                default:
                    break;
            }
        }
    } // namespace

    void initPSBMedia() {
        if(psbMedia != nullptr) {
            return;
        }

        psbMedia = new PSBMedia();
        TVPRegisterStorageMedia(psbMedia);
        psbMedia->Release();
        G_PluginLog.info("initPsbFile");
    }

    void deInitPSBMedia() {
        if(psbMedia != nullptr) {
            TVPUnregisterStorageMedia(psbMedia);
            psbMedia = nullptr;
        }
        G_PluginLog.info("deInitPsbFile");
    }

    void
    registerRootResources(const ttstr &container,
                          const std::shared_ptr<const PSBDictionary> &root) {
        registerRootResources(std::vector<ttstr>{ container }, root);
    }

    void
    registerRootResources(const std::vector<ttstr> &containers,
                          const std::shared_ptr<const PSBDictionary> &root) {
        if(!root ||
           std::none_of(containers.begin(), containers.end(),
                        [](const auto &s) { return !s.IsEmpty(); })) {
            initPSBMedia();
            return;
        }
        registerPreparedResources(containers, prepareRootResources(root));
    }

    ResourceEntries
    prepareRootResources(const std::shared_ptr<const PSBDictionary> &root) {
        ResourceEntries entries;
        std::vector<std::string> path;
        collectResources(std::const_pointer_cast<PSBDictionary>(root), path,
                         entries);
        return entries;
    }

    void registerPreparedResources(const std::vector<ttstr> &containers,
                                   const ResourceEntries &entries) {
        initPSBMedia();
        ttstr previous;
        // Preserve container-major order when aliases or resource paths
        // collide.
        for(auto container : containers) {
            if(container.IsEmpty())
                continue;
            psbMedia->NormalizeDomainName(container);
            if(previous == container)
                continue;
            previous = container;
            const auto prefix = container + TJS_W("/");
            for(const auto &[key, resource] : entries) {
                auto normalized = key;
                psbMedia->NormalizePathName(normalized);
                psbMedia->add((prefix + normalized).AsU8String(), resource);
            }
        }
    }

    void registerRootResources(const ttstr &container, const PSBFile &file) {
        registerRootResources(container, file.getObjects());
    }

    void registerRootResources(const std::vector<ttstr> &containers,
                               const PSBFile &file) {
        registerRootResources(containers, file.getObjects());
    }
} // namespace PSB
