#pragma once

#include "EnvSwitch.h"
#include "RuntimeSupport.h"

namespace motion::detail {
    using RenderSlot = PlayerRuntime::PreparedRenderItem;

    // TJS Layer callbacks may draw a different player, but must not retire
    // this player's command vector under an executing iterator.
    class DrawingScope {
        bool &active;

    public:
        explicit DrawingScope(bool &flag) : active(flag) { active = true; }
        DrawingScope(const DrawingScope &) = delete;
        DrawingScope &operator=(const DrawingScope &) = delete;
        ~DrawingScope() { active = false; }
    };

    inline bool retainRenderItems() {
        static const bool enabled =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_RETAIN_ITEMS", true);
        return enabled;
    }

    // The root owns items moved out of the children. Map the stable-sorted
    // slots back to the traversal order before walking the tree again.
    inline void retireRenderItems(PlayerRuntime &pool) {
        pool.nextRetiredItem = 0;
        std::vector<RenderSlot> old;
        old.swap(pool.preparedRenderItems);
        pool.preparedRenderItems.swap(pool.retiredRenderItems);
        pool.preparedRenderItems.clear();
        pool.preparedRenderItemsTopLevel.clear();
        pool.retiredByOrder.clear();
        if(!retainRenderItems())
            return;
        // Releasing the last reference may run TJS finalize and reset the
        // player's caches. Keep the objects on the stack until that finishes.
        pool.retiredByOrder.assign(old.size(), old.size());
        for(auto &item : old) {
            item.composedLayer.Clear();
            item.leafLayer.Clear();
            item.contextVariant.Clear();
            item.srcRef.Clear();
            item.parentItem = nullptr;
            item.childItems.clear();
            item.projectedMesh.reset();
            item.gpuProjection = {};
        }
        if(pool.retiredByOrder.size() != old.size())
            return;
        for(size_t i = 0; i < old.size(); ++i) {
            if(old[i].preparationOrder < old.size())
                pool.retiredByOrder[old[i].preparationOrder] = i;
        }
        pool.retiredRenderItems.swap(old);
    }

    inline RenderSlot acquireRenderItem(PlayerRuntime &pool,
                                        PlayerRuntime &owner, int node,
                                        int layerId, int layerId2,
                                        const std::string &source) {
        const size_t order = pool.nextRetiredItem++;
        RenderSlot item;
        item.preparationOrder = order;
        item.nodeIndex = node;
        if(order >= pool.retiredByOrder.size())
            return item;
        const auto index = pool.retiredByOrder[order];
        if(index >= pool.retiredRenderItems.size())
            return item;
        auto &slot = pool.retiredRenderItems[index];
        if(slot.nativeLifetimeOwner != &owner || slot.nodeIndex != node ||
           slot.layerId != layerId || slot.layerId2 != layerId2 ||
           slot.sourceKey != source)
            return item;
        // Preserve payloads and the previous command, never stale flags,
        // pointers, stencil assignments or layer bindings.
        item.sourceKey = std::move(slot.sourceKey);
        item.previous = std::move(slot.previous);
        item.meshPoints.swap(slot.meshPoints);
        item.meshPoints.clear();
        item.localMeshPoints.swap(slot.localMeshPoints);
        item.localCorners = slot.localCorners;
        item.childItems.swap(slot.childItems);
        item.surfaceMaskRefs.swap(slot.surfaceMaskRefs);
        item.surfaceMaskRefs.clear();
        if(auto *stats = krkr::frame_stats::current)
            ++stats->retainedItems;
        return item;
    }

    inline void updateLocalGeometry(RenderSlot &item, size_t position,
                                    std::uint64_t revision, bool retain) {
        auto &last = item.previous;
        const bool compatible = retain && last.valid &&
            last.position == position && last.revision == revision &&
            last.clip == item.clipRect && last.meshType == item.meshType &&
            last.divX == item.meshDivX && last.divY == item.meshDivY &&
            last.worldMesh.size() == item.worldPoints().size() &&
            item.localMeshPoints.size() == item.worldPoints().size();
        const auto x = static_cast<float>(item.clipRect[0]);
        const auto y = static_cast<float>(item.clipRect[1]);
        const bool sameCorners = compatible && item.corners == last.corners;
        if(!sameCorners) {
            for(size_t i = 0; i < item.corners.size(); i += 2) {
                item.localCorners[i] = item.corners[i] - 0.5f - x;
                item.localCorners[i + 1] = item.corners[i + 1] - 0.5f - y;
            }
        }
        unsigned changed = 0;
        const auto size = item.worldPoints().size() & ~size_t{ 1 };
        item.localMeshPoints.resize(size);
        if(retain)
            last.worldMesh.resize(size);
        for(size_t i = 0; i < size; i += 2) {
            const auto px = item.worldPoints()[i],
                       py = item.worldPoints()[i + 1];
            if(compatible && px == last.worldMesh[i] &&
               py == last.worldMesh[i + 1])
                continue;
            ++changed;
            item.localMeshPoints[i] = px - 0.5f - x;
            item.localMeshPoints[i + 1] = py - 0.5f - y;
            if(retain) {
                last.worldMesh[i] = px;
                last.worldMesh[i + 1] = py;
            }
        }
        if(auto *stats = krkr::frame_stats::current) {
            stats->changedVertices += changed;
            if(sameCorners && !changed && last.colors == item.packedColors &&
               last.blend == item.blendMode && last.opacity == item.opacity &&
               last.stencil == item.stencilComposite)
                ++stats->retainedCommands;
        }
        last.valid = retain;
        if(retain) {
            last.position = position;
            last.revision = revision;
            last.clip = item.clipRect;
            last.meshType = item.meshType;
            last.divX = item.meshDivX;
            last.divY = item.meshDivY;
            last.colors = item.packedColors;
            last.blend = item.blendMode;
            last.opacity = item.opacity;
            last.stencil = item.stencilComposite;
            last.corners = item.corners;
        }
    }
} // namespace motion::detail
