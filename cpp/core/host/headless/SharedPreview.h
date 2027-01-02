#pragma once

#include "EditorPreview.h"

#if KRKR2_HAS_VULKAN_PREVIEW
#include <charconv>
#include <memory>
#include <stdexcept>
#include <string>

#include <windows.h>
#include <nlohmann/json.hpp>
#include "SdlGpu.h"

namespace krkr::headless {
    // One exchange texture per headless session. Only the authenticated
    // owner of the stdio pipes issues requests; no renderer supplies handles.
    class SharedPreview final : public sdl::gpu::SharedDeviceResetObserver {
        using Json = nlohmann::json;
        SDL_GPUDevice *device = nullptr;
        void *slot = nullptr;
        Uint32 width = 0, height = 0;
        Uint64 sequence = 0;

        static Uint64 Hex(const Json &value) {
            if(value.is_string()) {
                const auto &text = value.get_ref<const std::string &>();
                Uint64 n = 0;
                const auto *end = text.data() + text.size();
                const auto parsed = std::from_chars(text.data(), end, n, 16);
                if(text.size() == 16 && parsed.ptr == end &&
                   parsed.ec == std::errc{} && n != 0)
                    return n;
            }
            throw std::runtime_error("Invalid preview identifier");
        }

        static Uint32 Dimension(const Json &value) {
            if(!value.is_number_unsigned() || value < 1 || value > 4096)
                throw std::runtime_error("Invalid preview dimensions");
            return value.get<Uint32>();
        }

    public:
        static SDL_GPUDevice *Available() {
            auto *owner = sdl::gpu::CurrentSharedDevice();
            auto *dev =
                owner ? static_cast<SDL_GPUDevice *>(owner->Handle()) : nullptr;
            return dev &&
                    SDL_GetBooleanProperty(SDL_GetGPUDeviceProperties(dev),
                                           sdl::gpu::PreviewProperty, false)
                ? dev
                : nullptr;
        }

        ~SharedPreview() override { BeforeDeviceReset(); }
        void BeforeDeviceReset() noexcept override {
            if(slot)
                KRKR_DestroyVulkanPreview(slot);
            slot = nullptr;
            device = nullptr;
        }

        static std::shared_ptr<SharedPreview> Attach(const Json &params) {
            if(!params.is_object() || params.size() != 4 ||
               !params.contains("handle") || !params.contains("luid") ||
               !params.contains("width") || !params.contains("height"))
                throw std::runtime_error("Invalid preview parameters");
            auto preview = std::make_shared<SharedPreview>();
            preview->device = Available();
            if(!preview->device ||
               !sdl::gpu::ObserveSharedDeviceReset(preview->device, preview))
                throw std::runtime_error("Vulkan preview unavailable");
            preview->width = Dimension(params.at("width"));
            preview->height = Dimension(params.at("height"));
            const auto luid = Hex(params.at("luid"));
            const auto handle =
                reinterpret_cast<HANDLE>(Hex(params.at("handle")));
            preview->slot = KRKR_CreateVulkanPreview(
                preview->device, handle, luid, preview->width, preview->height);
            if(!preview->slot)
                throw std::runtime_error(
                    std::string("Preview import failed: ") + SDL_GetError());
            // Only close a successfully validated imported texture. Never
            // close arbitrary client values after a rejected import.
            CloseHandle(handle);
            return preview;
        }

        void CheckNext(const Json &params) const {
            if(!slot || !params.is_object() || params.size() != 1 ||
               !params.contains("sequence") ||
               !params.at("sequence").is_number_unsigned() ||
               params.at("sequence") != sequence + 1)
                throw std::runtime_error("Invalid preview sequence");
        }

        Uint64 Copy(sdl::gpu::Texture *snapshot) {
            if(!slot || !snapshot || snapshot->DeviceHandle() != device ||
               !snapshot->GpuHandle() || snapshot->GetWidth() != width ||
               snapshot->GetHeight() != height)
                throw std::runtime_error("No matching GPU snapshot");
            if(!sdl::gpu::FlushForEditorPreview() ||
               !KRKR_CopyVulkanPreview(
                   slot,
                   static_cast<SDL_GPUTexture *>(snapshot->GpuHandle()))) {
                const std::string error = SDL_GetError();
                BeforeDeviceReset();
                throw std::runtime_error("Preview copy failed: " + error);
            }
            return ++sequence;
        }
    };
} // namespace krkr::headless
#endif
