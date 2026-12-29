#include "MotionGpuGeometry.h"
#include "MotionGpuRenderer.h"
#include "MotionGridLod.h"
#include "MotionMesh.h"
#include "GpuDiagnostics.h"
#include "GpuShaders.h"
#include "LayerIntf.h"
#include "LayerBitmapIntf.h"
#include "TVPPlatform.h"
#include "EnvSwitch.h"
#include "imageops/ImageOps.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>

namespace motion::gpu {
    namespace {
        namespace stats = krkr::frame_stats;
        namespace metrics = krkr::render_metrics;

        struct QuadParams {
            float size[4], clip[4], uvw[4][4];
        };
        static_assert(sizeof(QuadParams) == 96);

        // gpu_warp.frag 的定点逆矩阵按列拆为 5 段。只有临近 1/32 像素
        // 的舍入分界线才会读取，不能用网格绘制的全零矩阵代替。
        struct Transform {
            int32_t columns[5][3][4]{};
        };
        static_assert(sizeof(Transform) == 240);

        using Matrix = krkr::imageops::Matrix3;
        bool inverse(const Matrix &m, Matrix &result) {
            const double a = m[4] * m[8] - m[5] * m[7];
            const double b = m[5] * m[6] - m[3] * m[8];
            const double c = m[3] * m[7] - m[4] * m[6];
            const double det = m[0] * a + m[1] * b + m[2] * c;
            if(!std::isfinite(det) || std::abs(det) < 1e-12)
                return false;
            const double s = 1. / det;
            result = { a * s,
                       (m[2] * m[7] - m[1] * m[8]) * s,
                       (m[1] * m[5] - m[2] * m[4]) * s,
                       b * s,
                       (m[0] * m[8] - m[2] * m[6]) * s,
                       (m[2] * m[3] - m[0] * m[5]) * s,
                       c * s,
                       (m[1] * m[6] - m[0] * m[7]) * s,
                       (m[0] * m[4] - m[1] * m[3]) * s };
            return true;
        }

        bool prepareQuad(const Quad &points, const tTVPRect &src,
                         const tTVPRect &original, const tTVPRect &clip,
                         QuadParams &quad, Transform &fixed) {
            // 与 OperateTriangles 相同的 LT RT RB LB 次序。右、下角多一
            // 个采样单位，矩阵在减掉裁剪原点后按 float 精度求解。
            using namespace krkr::imageops;
            const float w = static_cast<float>(src.get_width() + 1.);
            const float h = static_cast<float>(src.get_height() + 1.);
            const auto local = [&](int i) {
                return Point(static_cast<float>(points[i].x - original.left),
                             static_cast<float>(points[i].y - original.top));
            };
            const auto forward = PerspectiveTransform(
                { Point(0, 0), Point(w, 0), Point(w, h), Point(0, h) },
                { local(0), local(1), local(3), local(2) });
            Matrix map;
            if(!inverse(forward, map))
                return false;
            double bound = 0;
            for(int r = 0; r < 3; ++r) {
                auto *m = map.data() + r * 3;
                m[2] += m[0] * (clip.left - original.left) +
                    m[1] * (clip.top - original.top);
                const double limit = std::abs(m[0]) * clip.get_width() +
                    std::abs(m[1]) * clip.get_height() + std::abs(m[2]);
                if(!std::isfinite(limit))
                    return false;
                bound = std::max(bound, limit);
            }
            if(bound <= 0)
                return false;
            const double factor = std::ldexp(1., 48 - std::ilogb(bound));
            if(!std::isfinite(factor))
                return false;
            for(int row = 0; row < 3; ++row)
                for(int col = 0; col < 3; ++col) {
                    auto n = std::llround(map[3 * row + col] * factor);
                    for(auto &digit : fixed.columns) {
                        digit[col][row] = static_cast<int32_t>(n % 1024);
                        n /= 1024;
                    }
                }
            for(int i = 0; i < 4; ++i) {
                const double x = (i == 1 || i == 2 ? clip.get_width() : 0) - .5;
                const double y = (i >= 2 ? clip.get_height() : 0) - .5;
                const double d = map[6] * x + map[7] * y + map[8];
                auto *v = quad.uvw[i];
                v[0] = static_cast<float>(map[0] * x + map[1] * y + map[2] +
                                          src.left * d);
                v[1] = static_cast<float>(map[3] * x + map[4] * y + map[5] +
                                          src.top * d);
                v[2] = static_cast<float>(d);
                if(!std::isfinite(v[0]) || !std::isfinite(v[1]) ||
                   !std::isfinite(v[2]) || std::abs(v[2]) < 1e-6f ||
                   (v[2] > 0) != (quad.uvw[0][2] > 0))
                    return false;
            }
            return true;
        }

        template <typename Info>
        void setCode(Info &info, const Uint8 *spirv, size_t length,
                     const char *msl) {
#if defined(TVP_PLATFORM_MACOS)
            info.code = reinterpret_cast<const Uint8 *>(msl);
            info.code_size = std::strlen(msl);
            info.entrypoint = "main0";
            info.format = SDL_GPU_SHADERFORMAT_MSL;
#else
            info.code = spirv;
            info.code_size = length;
            info.entrypoint = "main";
            info.format = SDL_GPU_SHADERFORMAT_SPIRV;
#endif
        }

        SDL_GPUTexture *handle(Texture &texture) {
            return static_cast<SDL_GPUTexture *>(texture.GpuHandle());
        }

        struct MeshInput {
            int cols, rows, depth, count;
            float x, y, width, height;
        };

        // 非轴对齐四边形经齐次坐标采样，按需要再做一次整数合成。
        // 超出 uniform 容量或带曲面程序的网格则直接从 GPU 生成顶点。
        class Geometry final : public krkr::sdl::gpu::DeviceClient {
            SDL_GPUDevice *dev;
            SDL_GPUGraphicsPipeline *quadPipeline = nullptr,
                                    *meshPipeline = nullptr;
            SDL_GPUComputePipeline *compute = nullptr;
            SDL_GPUSampler *sampler = nullptr;
            SDL_GPUBuffer *input = nullptr, *vertices = nullptr;
            SDL_GPUTransferBuffer *upload = nullptr;
            Uint32 capacity = 0, vertexBytes = 0;
            std::unique_ptr<Texture> scratch;

            bool prepare(bool mesh) {
                auto &pipe = mesh ? meshPipeline : quadPipeline;
                if(pipe)
                    return true;
                if(!sampler) {
                    const SDL_GPUSamplerCreateInfo info{};
                    sampler = SDL_CreateGPUSampler(dev, &info);
                    if(!sampler)
                        return false;
                }
                SDL_GPUShaderCreateInfo code{};
                code.stage = SDL_GPU_SHADERSTAGE_VERTEX;
                code.num_uniform_buffers = 1;
                if(mesh)
                    setCode(code, kGpuWarpVertSpirv, kGpuWarpVertSpirvSize,
                            kGpuWarpVertMsl);
                else
                    setCode(code, kGpuMotionQuadVertSpirv,
                            kGpuMotionQuadVertSpirvSize, kGpuMotionQuadVertMsl);
                auto *vs = SDL_CreateGPUShader(dev, &code);
                if(!vs)
                    return false;
                code.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
                code.num_uniform_buffers = code.num_samplers = mesh ? 1 : 3;
                if(mesh)
                    setCode(code, kGpuMotionGridFragSpirv,
                            kGpuMotionGridFragSpirvSize, kGpuMotionGridFragMsl);
                else
                    setCode(code, kGpuWarpFragSpirv, kGpuWarpFragSpirvSize,
                            kGpuWarpFragMsl);
                auto *fs = SDL_CreateGPUShader(dev, &code);
                if(fs) {
                    SDL_GPUGraphicsPipelineCreateInfo info{};
                    info.vertex_shader = vs;
                    info.fragment_shader = fs;
                    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
                    info.rasterizer_state.enable_depth_clip = true;
                    SDL_GPUColorTargetDescription target{};
                    target.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
                    info.target_info.color_target_descriptions = &target;
                    info.target_info.num_color_targets = 1;
                    SDL_GPUVertexBufferDescription vb{};
                    SDL_GPUVertexAttribute attrs[2]{};
                    if(mesh) {
                        vb.pitch = 5 * sizeof(float);
                        attrs[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
                        attrs[1].location = 1;
                        attrs[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
                        attrs[1].offset = 2 * sizeof(float);
                        info.vertex_input_state.vertex_buffer_descriptions =
                            &vb;
                        info.vertex_input_state.num_vertex_buffers = 1;
                        info.vertex_input_state.vertex_attributes = attrs;
                        info.vertex_input_state.num_vertex_attributes = 2;
                    }
                    pipe = SDL_CreateGPUGraphicsPipeline(dev, &info);
                    SDL_ReleaseGPUShader(dev, fs);
                }
                SDL_ReleaseGPUShader(dev, vs);
                return pipe != nullptr;
            }

            bool prepareBuffers(Uint32 bytes, Uint32 outBytes) {
                if(!compute) {
                    SDL_GPUComputePipelineCreateInfo info{};
                    setCode(info, kGpuMotionMeshCompSpirv,
                            kGpuMotionMeshCompSpirvSize, kGpuMotionMeshCompMsl);
                    info.num_readonly_storage_buffers = 1;
                    info.num_readwrite_storage_buffers = 1;
                    info.num_uniform_buffers = 1;
                    info.threadcount_x = 64;
                    info.threadcount_y = info.threadcount_z = 1;
                    compute = SDL_CreateGPUComputePipeline(dev, &info);
                    if(!compute)
                        return false;
                }
                if(vertexBytes < outBytes) {
                    SDL_GPUBufferCreateInfo info{};
                    info.size = outBytes;
                    info.usage = SDL_GPU_BUFFERUSAGE_VERTEX |
                        SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
                    auto *buffer = SDL_CreateGPUBuffer(dev, &info);
                    if(!buffer)
                        return false;
                    if(vertices)
                        SDL_ReleaseGPUBuffer(dev, vertices);
                    vertices = buffer;
                    vertexBytes = outBytes;
                }
                if(capacity >= bytes)
                    return true;
                SDL_GPUBufferCreateInfo info{};
                info.size = bytes;
                info.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ;
                auto *data = SDL_CreateGPUBuffer(dev, &info);
                if(!data)
                    return false;
                SDL_GPUTransferBufferCreateInfo transfer{};
                transfer.size = bytes;
                transfer.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
                auto *buffer = SDL_CreateGPUTransferBuffer(dev, &transfer);
                if(!buffer) {
                    SDL_ReleaseGPUBuffer(dev, data);
                    return false;
                }
                if(input)
                    SDL_ReleaseGPUBuffer(dev, input);
                if(upload)
                    SDL_ReleaseGPUTransferBuffer(dev, upload);
                input = data;
                upload = buffer;
                capacity = bytes;
                return true;
            }

            bool dispatchMesh(SDL_GPUCommandBuffer *cmd, const MeshInput &mesh,
                              Uint32 bytes) {
                stats::Timer timer(&stats::Counters::meshCompute);
                auto *copy = stats::BeginGPUCopyPass(cmd);
                if(!copy)
                    return false;
                const SDL_GPUTransferBufferLocation from{ upload, 0 };
                const SDL_GPUBufferRegion to{ input, 0, bytes };
                SDL_UploadToGPUBuffer(copy, &from, &to, true);
                SDL_EndGPUCopyPass(copy);
                if(stats::current)
                    stats::current->gpu.vertexBytes += bytes;
                metrics::RecordUpload(metrics::TransferKind::Vertex, bytes);
                SDL_GPUStorageBufferReadWriteBinding out{};
                out.buffer = vertices;
                out.cycle = true;
                auto *pass = SDL_BeginGPUComputePass(cmd, nullptr, 0, &out, 1);
                if(!pass)
                    return false;
                SDL_PushGPUComputeUniformData(cmd, 0, &mesh, sizeof(mesh));
                SDL_BindGPUComputePipeline(pass, compute);
                SDL_BindGPUComputeStorageBuffers(pass, 0, &input, 1);
                SDL_DispatchGPUCompute(pass, (mesh.count + 63u) / 64u, 1, 1);
                SDL_EndGPUComputePass(pass);
                return true;
            }

            bool draw(SDL_GPUCommandBuffer *cmd, Texture &dst, Texture &src,
                      const tTVPRect &clip, Uint32 count, bool mesh,
                      bool overwrite, std::optional<uint32_t> clear = {}) {
                SDL_GPUColorTargetInfo target{};
                target.texture = handle(dst);
                target.load_op =
                    overwrite ? SDL_GPU_LOADOP_DONT_CARE : SDL_GPU_LOADOP_LOAD;
                if(clear) {
                    const auto c = *clear;
                    target.load_op = SDL_GPU_LOADOP_CLEAR;
                    target.clear_color = { (c & 255u) / 255.f,
                                           ((c >> 8) & 255u) / 255.f,
                                           ((c >> 16) & 255u) / 255.f,
                                           (c >> 24) / 255.f };
                }
                target.store_op = SDL_GPU_STOREOP_STORE;
                auto *pass =
                    stats::BeginGPURenderPass(cmd, &target, 1, nullptr);
                if(!pass) {
                    AbortCommands(cmd);
                    return false;
                }
                const SDL_Rect scissor{ clip.left, clip.top, clip.get_width(),
                                        clip.get_height() };
                SDL_SetGPUScissor(pass, &scissor);
                SDL_BindGPUGraphicsPipeline(pass,
                                            mesh ? meshPipeline : quadPipeline);
                if(mesh) {
                    const SDL_GPUBufferBinding binding{ vertices, 0 };
                    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
                }
                SDL_GPUTextureSamplerBinding bindings[3]{};
                for(auto &b : bindings)
                    b = { handle(src), sampler };
                SDL_BindGPUFragmentSamplers(pass, 0, bindings, mesh ? 1 : 3);
                stats::DrawGPUPrimitives(pass, count, 1, 0, 0);
                SDL_EndGPURenderPass(pass);
                if(!FinishCommands(cmd))
                    return false;
                dst.MarkGpuModified();
                return true;
            }

        public:
            explicit Geometry(SDL_GPUDevice *d) : dev(d) {}
            void EndPass() noexcept override {
                // 本类的复制、计算及颜色通道均在本笔绘制内关闭。
            }
            ~Geometry() override {
                if(vertices)
                    SDL_ReleaseGPUBuffer(dev, vertices);
                if(input)
                    SDL_ReleaseGPUBuffer(dev, input);
                if(upload)
                    SDL_ReleaseGPUTransferBuffer(dev, upload);
                if(sampler)
                    SDL_ReleaseGPUSampler(dev, sampler);
                if(compute)
                    SDL_ReleaseGPUComputePipeline(dev, compute);
                if(quadPipeline)
                    SDL_ReleaseGPUGraphicsPipeline(dev, quadPipeline);
                if(meshPipeline)
                    SDL_ReleaseGPUGraphicsPipeline(dev, meshPipeline);
            }

            bool warp(Device &device, HybridTexture &dst, Texture &src,
                      const tTVPRect &clip, const tTVPRect &bounds,
                      QuadParams &quad, const Transform &fixed, SurfaceOp op,
                      int opacity, bool linear, bool holdAlpha) {
                if(!prepare(false))
                    return false;
                const bool direct = op == SurfaceOp::Copy;
                const int w = clip.get_width(), h = clip.get_height();
                if(!direct &&
                   (!scratch || scratch->GetWidth() != w ||
                    scratch->GetHeight() != h))
                    scratch = std::make_unique<Texture>(device, w, h, nullptr,
                                                        0, false);
                Texture &output = direct ? *dst.Gpu() : *scratch;
                if(!output.EnsureAllocated())
                    return false;
                const tTVPRect rect = direct ? clip : tTVPRect(0, 0, w, h);
                quad.size[0] = static_cast<float>(output.GetWidth());
                quad.size[1] = static_cast<float>(output.GetHeight());
                quad.clip[0] = static_cast<float>(rect.left);
                quad.clip[1] = static_cast<float>(rect.top);
                quad.clip[2] = static_cast<float>(rect.right);
                quad.clip[3] = static_cast<float>(rect.bottom);
                const int32_t sample[8] = { bounds.left,  bounds.top,
                                            bounds.right, bounds.bottom,
                                            rect.left,    rect.top };
                const float params[4] = { linear ? 1.f : 0.f, 0, 255, 0 };
                auto *cmd = BeginCommands(dev, handle(output), false);
                if(!cmd)
                    return false;
                SDL_PushGPUVertexUniformData(cmd, 0, &quad, sizeof(quad));
                SDL_PushGPUFragmentUniformData(cmd, 0, sample, sizeof(sample));
                SDL_PushGPUFragmentUniformData(cmd, 1, &fixed, sizeof(fixed));
                SDL_PushGPUFragmentUniformData(cmd, 2, params, sizeof(params));
                if(!draw(cmd, output, src, rect, 6, false, !direct))
                    return false;
                if(!direct)
                    return Composite(&dst, &output, clip, rect, op, opacity,
                                     false, holdAlpha);
                if(clip == tTVPRect(0, 0, dst.GetWidth(), dst.GetHeight()))
                    dst.MarkGpuModified();
                else
                    dst.MarkGpuModifiedRect(clip);
                return true;
            }

            bool mesh(Texture &dst, Texture &src, const tTVPRect &clip,
                      const tTVPRect &rect, const tTVPPointD *points, int cols,
                      int rows, bool linear, const krkr::mesh::DrawScope *scope,
                      std::optional<uint32_t> clear) {
                if(!prepare(true))
                    return false;
                const auto *surface =
                    scope ? scope->projection.surface.get() : nullptr;
                if(surface &&
                   (surface->depth < 1 ||
                    surface->depth > krkr::mesh::Surface::maxDepth ||
                    surface->stages.empty()))
                    return false;
                MeshInput spec{ cols,
                                rows,
                                surface ? surface->depth : 0,
                                cols * rows,
                                static_cast<float>(rect.left),
                                static_cast<float>(rect.top),
                                static_cast<float>(rect.get_width()),
                                static_cast<float>(rect.get_height()) };
                const size_t values =
                    surface ? surface->stages.size() + 10 : 2u * spec.count;
                if(values > UINT32_MAX / sizeof(float))
                    return false;
                const auto bytes = static_cast<Uint32>(values * sizeof(float));
                const Uint32 count = 6u * (cols - 1) * (rows - 1);
                if(!prepareBuffers(bytes, count * 5 * sizeof(float)))
                    return false;
                auto *out = static_cast<float *>(
                    SDL_MapGPUTransferBuffer(dev, upload, true));
                if(!out)
                    return false;
                if(surface) {
                    const auto &p = scope->projection;
                    for(auto n : surface->stages)
                        *out++ = static_cast<float>(n);
                    for(auto n : p.affine)
                        *out++ = static_cast<float>(n);
                    *out++ = static_cast<float>(p.cameraX);
                    *out++ = static_cast<float>(p.cameraY);
                    *out++ = static_cast<float>(scope->left);
                    *out++ = static_cast<float>(scope->top);
                } else {
                    for(int i = 0; i < spec.count; ++i) {
                        *out++ = static_cast<float>(points[i].x);
                        *out++ = static_cast<float>(points[i].y);
                    }
                }
                SDL_UnmapGPUTransferBuffer(dev, upload);
                auto *cmd = BeginCommands(dev, handle(dst), false);
                if(!cmd)
                    return false;
                if(!dispatchMesh(cmd, spec, bytes)) {
                    AbortCommands(cmd);
                    return false;
                }
                const float size[4] = { static_cast<float>(dst.GetWidth()),
                                        static_cast<float>(dst.GetHeight()) };
                const int32_t params[4] = {
                    static_cast<int32_t>(src.GetWidth()),
                    static_cast<int32_t>(src.GetHeight()), linear, 0
                };
                SDL_PushGPUVertexUniformData(cmd, 0, size, sizeof(size));
                SDL_PushGPUFragmentUniformData(cmd, 0, params, sizeof(params));
                return draw(cmd, dst, src, clip, count, true, false, clear);
            }
        };

        bool validSource(iTVPTexture2D &src, const tTVPRect &rect) {
            return src.GetFormat() == TVPTextureFormat::RGBA &&
                !rect.is_empty() && rect.left >= 0 && rect.top >= 0 &&
                static_cast<unsigned>(rect.right) <= src.GetWidth() &&
                static_cast<unsigned>(rect.bottom) <= src.GetHeight();
        }

        Quad affine(const tTVPPointD *p) {
            return { p[0], p[1], p[2],
                     tTVPPointD{ p[1].x - p[0].x + p[2].x,
                                 p[1].y - p[0].y + p[2].y } };
        }

        bool validGrid(const std::vector<tTVPPointD> &points, int cols,
                       int rows) {
            return cols >= 2 && rows >= 2 &&
                (cols - 1) <= 1000000 / (rows - 1) &&
                points.size() == size_t(cols) * rows;
        }
    } // namespace

    SurfaceOp BlendOp(int mode, SurfaceOp normal) {
        switch(mode & 15) {
            case 1:
                return SurfaceOp::PsAdd;
            case 2:
            case 5:
                return SurfaceOp::PsSub;
            case 3:
                return SurfaceOp::PsMul;
            case 4:
                return SurfaceOp::PsScreen;
            default:
                return normal;
        }
    }

    bool DrawQuad(iTVPTexture2D *target, iTVPTexture2D *source,
                  const tTVPRect &original, const Quad &p, const tTVPRect &rect,
                  SurfaceOp op, int opacity, bool linear, bool holdAlpha) {
        auto *dst = dynamic_cast<HybridTexture *>(target);
        if(!dst || !source || target == source || dst->CpuWriteActive() ||
           dst->GetFormat() != TVPTextureFormat::RGBA ||
           !validSource(*source, rect))
            return false;
        auto *device = dst->OwnerDevice();
        if(!device || !device->Valid() || device->StencilActive())
            return false;
        tTVPRect clip;
        const tTVPRect full(0, 0, dst->GetWidth(), dst->GetHeight());
        if(!TVPIntersectRect(&clip, original, full))
            return true;
        for(const auto &pt : p)
            if(!(std::abs(pt.x) <= std::numeric_limits<int>::max() &&
                 std::abs(pt.y) <= std::numeric_limits<int>::max()))
                return false;

        // 轴对齐的正向矩形按整数边界裁剪。源端按 float 比例截断，
        // 与逐格 OperateTriangles 的矩形分派一致，不能用透视采样。
        if(std::abs(p[0].y - p[1].y) < .001 &&
           std::abs(p[1].x - p[3].x) < .001 &&
           std::abs(p[0].x - p[2].x) < .001 &&
           std::abs(p[2].y - p[3].y) < .001) {
            const tTVPRect box(int(p[0].x), int(p[0].y), int(p[3].x),
                               int(p[3].y));
            if(box.left <= box.right && box.top <= box.bottom) {
                tTVPRect out;
                if(!TVPIntersectRect(&out, clip, box))
                    return true;
                tTVPRect ref = rect;
                const float sx = float(rect.get_width()) / box.get_width();
                const float sy = float(rect.get_height()) / box.get_height();
                if(out.left > box.left)
                    ref.left += sx * (out.left - box.left);
                if(out.right < box.right)
                    ref.right -= sx * (box.right - out.right);
                if(out.top > box.top)
                    ref.top += sy * (out.top - box.top);
                if(out.bottom < box.bottom)
                    ref.bottom -= sy * (box.bottom - out.bottom);
                return Composite(dst, source, out, ref, op, opacity, linear,
                                 holdAlpha);
            }
        }
        QuadParams params{};
        Transform fixed{};
        if(!prepareQuad(p, rect, original, clip, params, fixed))
            return false;
        auto *src = dynamic_cast<Texture *>(source);
        if(auto *hybrid = dynamic_cast<HybridTexture *>(source)) {
            if(hybrid->OwnerDevice() != device || hybrid->CpuWriteActive() ||
               !hybrid->EnsureGpu())
                return false;
            src = hybrid->Gpu();
        }
        if(!src || src->DeviceHandle() != device->Handle() || !src->Upload())
            return false;
        if(holdAlpha && op == SurfaceOp::Copy)
            op = SurfaceOp::CopyColor;
        if(!(op == SurfaceOp::Copy && clip == full ? dst->EnsureGpuAllocated()
                                                   : dst->EnsureGpu()))
            return false;
        // 右、下角 UV 增加一，再转成左闭右开的外接矩形。
        const tTVPRect bounds(
            rect.left, rect.top,
            std::min(rect.right + 2, int(source->GetWidth())),
            std::min(rect.bottom + 2, int(source->GetHeight())));
        return device->Client<Geometry>().warp(*device, *dst, *src, clip,
                                               bounds, params, fixed, op,
                                               opacity, linear, holdAlpha);
    }

    bool AffineCopy(tTJSNI_BaseLayer &layer, iTVPBaseBitmap &source,
                    const tTVPPointD *points, const tTVPRect &rect, bool linear,
                    bool clear) {
        auto *bitmap = layer.GetMainImage();
        const auto &clip = layer.GetClip();
        SurfaceOp face;
        auto *src = source.GetTexture();
        if(!bitmap || bitmap == &source || !bitmap->Is32BPP() || !src ||
           !validSource(*src, rect) ||
           !ResolveSurfaceOp(layer, omAlpha, face) || clip.is_empty())
            return false;
        const bool hold = face == SurfaceOp::Alpha && layer.GetHoldAlpha();
        auto *target = bitmap->GetTextureForRender(hold || !clear, &clip);
        if(clear && !Clear(target, clip, layer.GetNeutralColor(), hold))
            return false;
        if(!DrawQuad(target, src, clip, affine(points), rect, SurfaceOp::Copy,
                     255, linear, hold))
            return false;
        layer.NotifyMeshDraw(false);
        return true;
    }

    bool MeshCopy(tTJSNI_BaseLayer &layer, iTVPBaseBitmap &source,
                  const std::vector<tTVPPointD> &points, int cols, int rows,
                  const tTVPRect &rect, bool linear, bool clear) {
        static const bool enabled =
            krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_MESH", true) &&
            !krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_PARTIAL_UPLOAD", false);
        static const bool lod =
            krkr::sdl::EnvSwitchEnabled("KRKR2_MOTION_ADAPTIVE_LOD", false);
        if(!enabled || !validGrid(points, cols, rows))
            return false;
        auto *bitmap = layer.GetMainImage();
        SurfaceOp face;
        if(!bitmap || bitmap == &source || !bitmap->Is32BPP() ||
           !ResolveSurfaceOp(layer, omAlpha, face))
            return false;
        const auto *scope = krkr::mesh::DrawScope::current;
        if(scope && scope->points != points.data())
            scope = nullptr;
        // 位图树或转场可以在清屏通知中同步读图，不能推迟这次 Update。
        if(clear && !(scope && layer.GetFullMeshTarget(&source))) {
            if(!ClearLayer(layer, layer.GetClip(),
                           TVP_REVRGB(layer.GetNeutralColor())))
                return false;
            if(!MeshCopy(layer, source, points, cols, rows, rect, linear,
                         false))
                layer.MeshCopy(points.data(), cols, rows, &source, rect,
                               linear ? stFastLinear : stNearest, false);
            return true;
        }
        auto *src = dynamic_cast<HybridTexture *>(source.GetTexture());
        if(!src || src->CpuWriteActive() || !validSource(*src, rect))
            return false;
        auto *device = src->OwnerDevice();
        if(!device || !device->Valid() || device->StencilActive())
            return false;
        const auto &clip = layer.GetClip();
        auto *dst = dynamic_cast<HybridTexture *>(
            bitmap->GetTextureForRender(!clear, &clip));
        if(!dst || dst == src || dst->OwnerDevice() != device ||
           dst->CpuWriteActive() || !validSource(*dst, clip) ||
           !src->EnsureGpu() ||
           !(clear ? dst->EnsureGpuAllocated() : dst->EnsureGpu()))
            return false;
        std::vector<tTVPPointD> reduced;
        auto *data = points.data();
        if(lod && scope) {
            const int stride = krkr::mesh::motionGridStride(data, cols, rows);
            if(stride > 1) {
                for(int y = 0; y < rows; y += stride)
                    for(int x = 0; x < cols; x += stride)
                        reduced.push_back(data[y * cols + x]);
                data = reduced.data();
                cols = (cols - 1) / stride + 1;
                rows = (rows - 1) / stride + 1;
                scope = nullptr;
            }
        }
        std::optional<uint32_t> color;
        if(clear)
            color = layer.GetNeutralColor();
        if(!device->Client<Geometry>().mesh(*dst->Gpu(), *src->Gpu(), clip,
                                            rect, data, cols, rows, linear,
                                            scope, color))
            return false;
        if(clip == tTVPRect(0, 0, dst->GetWidth(), dst->GetHeight()))
            dst->MarkGpuModified();
        else
            dst->MarkGpuModifiedRect(clip);
        layer.NotifyMeshDraw(clear);
        if(clear && stats::current)
            ++stats::current->meshCombinedClears;
        return true;
    }

    bool OperateMesh(tTJSNI_BaseLayer &layer, iTVPBaseBitmap &source,
                     const std::vector<tTVPPointD> &points, int cols, int rows,
                     const tTVPRect &rect, int mode, int opacity, bool linear) {
        SurfaceOp op;
        auto *bitmap = layer.GetMainImage();
        auto *src = source.GetTexture();
        const auto &clip = layer.GetClip();
        if(!bitmap || bitmap == &source || !bitmap->Is32BPP() ||
           !validGrid(points, cols, rows) || !src || !validSource(*src, rect) ||
           mode != omAlpha || !ResolveSurfaceOp(layer, mode, op) ||
           clip.is_empty())
            return false;
        auto *dst = bitmap->GetTextureForRender(true, &clip);
        const bool hold = op == SurfaceOp::Alpha && layer.GetHoldAlpha();
        const auto method = op == SurfaceOp::AlphaOnAlpha ? bmAlphaOnAlpha
            : op == SurfaceOp::AlphaOnAddAlpha            ? bmAlphaOnAddAlpha
                                                          : bmAlpha;
        // Layer.operateMesh 的每个网格单元实际执行两次仿射合成。第一笔
        // 可能覆盖整个裁剪区，第二笔不能合并，也不能失败后重放前一笔。
        bool updated = false;
        auto blit = [&](const tTVPRect &cell, const tTVPPointD &a,
                        const tTVPPointD &b, const tTVPPointD &c) {
            const tTVPPointD tri[] = { a, b, c };
            updated |= DrawQuad(dst, src, clip, affine(tri), cell, op, opacity,
                                linear, hold) ||
                bitmap->AffineBlt(clip, &source, cell, tri, method, opacity,
                                  nullptr, hold,
                                  linear ? stFastLinear : stNearest, false, 0);
        };
        for(int y = 0; y < rows - 1; ++y) {
            const double v0 = double(y) / (rows - 1),
                         v1 = double(y + 1) / (rows - 1);
            for(int x = 0; x < cols - 1; ++x) {
                const double u0 = double(x) / (cols - 1),
                             u1 = double(x + 1) / (cols - 1);
                const tTVPRect cell(
                    int(std::floor(rect.left + rect.get_width() * u0)),
                    int(std::floor(rect.top + rect.get_height() * v0)),
                    int(std::ceil(rect.left + rect.get_width() * u1)),
                    int(std::ceil(rect.top + rect.get_height() * v1)));
                const auto *p = points.data() + y * cols + x;
                blit(cell, p[0], p[1], p[cols]);
                blit(cell, p[cols + 1], p[cols], p[1]);
            }
        }
        if(updated)
            layer.NotifyMeshDraw(false);
        return true;
    }
} // namespace motion::gpu
