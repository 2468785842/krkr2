// Surface-chain evaluator ported from krkrsdl3
// plugins/emoteplayer/emotegeometry.h. Keeps the exact sdl3 evaluation order
// (renderMethod stack, per-node inheritMask, Bezier control nets, layout/icon
// surface coordinate mapping). 2D affine matrices replace glm; output stays in
// the player's local pixel space (the caller keeps the raw trans.y, no NDC Y
// flip).
#pragma once
#include "../../core/common/MotionMesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>
#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

namespace motion::surface {

    // A bilinear grid may be a trapezoid. In addition to the original
    // per-sample residual, bound the fourth corner AffineCopy omits.
    // Each measured corner contributes one tolerance to TL + BR - TR - BL.
    inline bool canUseAffineCopy(const std::vector<float> &grid, int div) {
        if(div < 1)
            return false;
        const size_t side = static_cast<size_t>(div) + 1;
        if(grid.size() != 2ull * side * side)
            return false;
        constexpr double tolerance = 0.02;
        const auto *tl = grid.data();
        const auto *tr = tl + 2 * (side - 1);
        const auto *bl = tl + 2 * side * div;
        const auto *br = bl + 2 * (side - 1);
        for(size_t k = 0; k < 2; ++k) {
            const double closure = double(tl[k]) - tr[k] + br[k] - bl[k];
            if(!(std::abs(closure) <= 4 * tolerance))
                return false;
        }
        for(size_t y = 0; y < side; ++y) {
            const double v = double(y) / div;
            for(size_t x = 0; x < side; ++x) {
                const double u = double(x) / div;
                for(size_t k = 0; k < 2; ++k) {
                    const double top = tl[k] + (tr[k] - tl[k]) * u;
                    const double bottom = bl[k] + (br[k] - bl[k]) * u;
                    const double value = top + (bottom - top) * v;
                    if(!(std::abs(grid[2 * (y * side + x) + k] - value) <=
                         tolerance))
                        return false;
                }
            }
        }
        return true;
    }

    struct SurfaceEntry {
        int type =
            0; // 1: bp mesh, 2: icon/blank surface, 3: layout/motion transform
        std::array<float, 32> controlPts{};
        float width = 0.0f;
        float height = 0.0f;
        float originX = 0.0f;
        float originY = 0.0f;
        float currCoordx = 0.0f;
        float currCoordy = 0.0f;
        float currCoordz = 0.0f;
        float currAngle = 0.0f;
        float currZx = 1.0f;
        float currZy = 1.0f;
        float currSx = 0.0f;
        float currSy = 0.0f;
        float currOx = 0.0f;
        float currOy = 0.0f;
        uint32_t currInheritMask = 0x20007FCu;
        int32_t transformOrder[4] = { 0, 1, 2, 3 };
        float opa = 1.0f;
    };

    struct SurfacePoint {
        double x = 0.0;
        double y = 0.0;
        uint32_t inheritMask = 0x1F0u;
    };

    inline void evalBezierSurface(const float *cp, float u, float v,
                                  float &outX, float &outY) {
        const float su = 1.0f - u;
        const float sv = 1.0f - v;
        const float bu[4] = { su * su * su, 3.0f * su * su * u,
                              3.0f * su * u * u, u * u * u };
        const float bv[4] = { sv * sv * sv, 3.0f * sv * sv * v,
                              3.0f * sv * v * v, v * v * v };
        float rx = 0.0f;
        float ry = 0.0f;
        for(int row = 0; row < 4; ++row) {
            for(int col = 0; col < 4; ++col) {
                const int idx = (row * 4 + col) * 2;
                const float basis = bu[row] * bv[col];
                rx += cp[idx] * basis;
                ry += cp[idx + 1] * basis;
            }
        }
        outX = rx;
        outY = ry;
    }

#if defined(__SSE2__) || defined(_M_X64)
    // Each lane owns one vertex. Keep the scalar basis and summation order.
    inline void evalBezierFour(const float *cp, float *us, float *vs) {
        const auto basis = [](__m128 t, __m128 *b) {
            const auto s = _mm_sub_ps(_mm_set1_ps(1.0f), t);
            const auto threeS = _mm_mul_ps(_mm_set1_ps(3.0f), s);
            b[0] = _mm_mul_ps(_mm_mul_ps(s, s), s);
            b[1] = _mm_mul_ps(_mm_mul_ps(threeS, s), t);
            b[2] = _mm_mul_ps(_mm_mul_ps(threeS, t), t);
            b[3] = _mm_mul_ps(_mm_mul_ps(t, t), t);
        };
        __m128 bu[4], bv[4];
        basis(_mm_loadu_ps(us), bu);
        basis(_mm_loadu_ps(vs), bv);
        auto x = _mm_setzero_ps(), y = _mm_setzero_ps();
        // Keep the four column weights live across rows. The order of
        // the sixteen additions must match evalBezierSurface exactly.
        const auto row = [&](__m128 u) {
            for(int i = 0; i < 4; ++i) {
                const auto w = _mm_mul_ps(u, bv[i]);
                x = _mm_add_ps(x, _mm_mul_ps(_mm_set1_ps(cp[2 * i]), w));
                y = _mm_add_ps(y, _mm_mul_ps(_mm_set1_ps(cp[2 * i + 1]), w));
            }
            cp += 8;
        };
        row(bu[0]);
        row(bu[1]);
        row(bu[2]);
        row(bu[3]);
        _mm_storeu_ps(us, x);
        _mm_storeu_ps(vs, y);
    }
#endif

    // buildMotionLinear: apply angle/zoom/slant in transformOrder via
    // left-multiplication, filtered by inheritMask bits
    // 0x10/0x20/0x40/0x80/0x100.
    inline void buildMotionLinear(const SurfaceEntry &m, uint32_t inheritMask,
                                  double &a, double &b, double &c, double &d) {
        const float angle = (inheritMask & 0x10u) ? m.currAngle : 0.0f;
        const float zoomX = (inheritMask & 0x20u) ? m.currZx : 1.0f;
        const float zoomY = (inheritMask & 0x40u) ? m.currZy : 1.0f;
        const float slantX = (inheritMask & 0x80u) ? m.currSx : 0.0f;
        const float slantY = (inheritMask & 0x100u) ? m.currSy : 0.0f;
        a = 1.0;
        b = 0.0;
        c = 0.0;
        d = 1.0;
        for(int step = 0; step < 4; ++step) {
            const int op = m.transformOrder[step];
            if(op == 1 && angle != 0.0f) {
                const double rad =
                    static_cast<double>(angle) * 3.14159265358979323846 / 180.0;
                const double cs = std::cos(rad);
                const double sn = std::sin(rad);
                const double na = cs * a - sn * c;
                const double nb = cs * b - sn * d;
                const double nc = sn * a + cs * c;
                const double nd = sn * b + cs * d;
                a = na;
                b = nb;
                c = nc;
                d = nd;
            } else if(op == 2 && (zoomX != 1.0f || zoomY != 1.0f)) {
                a *= zoomX;
                b *= zoomX;
                c *= zoomY;
                d *= zoomY;
            } else if(op == 3 && (slantX != 0.0f || slantY != 0.0f)) {
                const double na = a + static_cast<double>(slantX) * c;
                const double nb = b + static_cast<double>(slantX) * d;
                const double nc = c + static_cast<double>(slantY) * a;
                const double nd = d + static_cast<double>(slantY) * b;
                a = na;
                b = nb;
                c = nc;
                d = nd;
            }
        }
    }

    struct SurfaceLinearMatrix {
        double a = 1.0;
        double b = 0.0;
        double c = 0.0;
        double d = 1.0;
    };

    // Evaluates many (u,v) samples against the same renderMethod chain. The
    // per-surface linear transforms depend only on the surface and inherit
    // mask, not on the grid coordinate: cache them across vertices and reuse
    // the points scratch across calls. One evaluator must finish before the
    // next one starts on the same thread (the scratch is intentionally shared
    // to keep steady-state mesh building allocation-free).
    class SurfaceChainEvaluator {
    public:
        explicit SurfaceChainEvaluator(const std::vector<SurfaceEntry> &chain) :
            chain_(chain.data()), count_(chain.size()) {
            auto &caches = Caches();
            // 深浅链交替时保留已分配的矩阵，仅清除本次会访问的有效位。
            if(caches.size() < count_)
                caches.resize(count_);
            for(size_t i = 0; i < count_; ++i)
                caches.data()[i].ready = 0;
        }

        void evaluate(float u, float v, float &outX, float &outY) const {
            float result[2];
            evaluateBatch<1>(&u, &v, result);
            outX = result[0];
            outY = result[1];
        }

        void buildSubdivMesh(int div, std::vector<float> &outPoints) const;

        // Independent segments of a pre-sized row-major mesh. Split only at
        // 16-vertex boundaries to keep batch and tail arithmetic identical.
        void sampleGrid(int div, int first, int end, float *points) const;
        std::shared_ptr<const krkr::mesh::Surface> compileSurface() const;

        // All samples in a batch follow the same mask and point-stack changes.
        // Keep the scalar accumulation order inside each independent lane.
        template <size_t N>
        void evaluateBatch(const float *us, const float *vs,
                           float *dest) const {
            evaluateBatchImpl<N>(us, vs, dest, true);
        }

    private:
        // 两个通道分别处理两个采样点，单点的坐标仍按原顺序逐层相加。
        template <size_t N>
        static void addOffset(std::array<double, N> &x,
                              std::array<double, N> &y, double dx, double dy) {
#if defined(__SSE2__) || defined(_M_X64)
            if constexpr(N % 2 == 0) {
                const auto px = _mm_set1_pd(dx), py = _mm_set1_pd(dy);
                for(size_t k = 0; k < N; k += 2) {
                    _mm_storeu_pd(x.data() + k,
                                  _mm_add_pd(_mm_loadu_pd(x.data() + k), px));
                    _mm_storeu_pd(y.data() + k,
                                  _mm_add_pd(_mm_loadu_pd(y.data() + k), py));
                }
                return;
            }
#endif
            for(size_t k = 0; k < N; ++k) {
                x[k] += dx;
                y[k] += dy;
            }
        }

        static bool translationOnly(const SurfaceEntry &surface) {
            return surface.currAngle == 0 && surface.currSx == 0 &&
                surface.currSy == 0 && surface.currZx == 1 &&
                surface.currZy == 1;
        }

        struct GridStep {
            int index;
            bool translate;
        };

        // 同一网格的各批次沿用相同的继承和变换。只跳过不入栈、不汇总
        // 坐标且没有位移的中间层，外层曲面前的汇总和所有非零加法保留。
        const std::vector<GridStep> *prepareGridSteps() const {
            thread_local std::vector<GridStep> steps;
            steps.clear();
            steps.reserve(count_);
            bool fullInheritance = true;
            for(size_t i = count_; i-- > 0;) {
                const auto &surface = chain_[i];
                fullInheritance &= (surface.currInheritMask & 0x1F0u) == 0x1F0u;
                const bool translate = translationOnly(surface);
                if(fullInheritance && i + 1 < count_ && i > 0 &&
                   surface.type != 1 && chain_[i - 1].type != 1 && translate &&
                   surface.currCoordx == 0 && surface.currCoordy == 0)
                    continue;
                steps.push_back({ static_cast<int>(i), translate });
            }
            return &steps;
        }

        // 贝塞尔的 u 来自 Y、v 来自 X。除法仍在 double 中进行，完成后才缩成
        // float。
        template <size_t N>
        static void normalizeAxis(const std::array<double, N> &coords,
                                  float origin, float extent,
                                  std::array<float, N> &out) {
            const double scale = extent != 0.0f ? extent : 1.0f;
#if defined(__SSE2__) || defined(_M_X64)
            if constexpr(N % 4 == 0) {
                const auto offset = _mm_set1_pd(origin);
                const auto divisor = _mm_set1_pd(scale);
                const auto pair = [&](const double *src) {
                    return _mm_cvtpd_ps(_mm_div_pd(
                        _mm_add_pd(_mm_loadu_pd(src), offset), divisor));
                };
                for(size_t k = 0; k < N; k += 4) {
                    const auto *src = coords.data() + k;
                    _mm_storeu_ps(out.data() + k,
                                  _mm_movelh_ps(pair(src), pair(src + 2)));
                }
                return;
            }
#endif
            for(size_t k = 0; k < N; ++k)
                out[k] = static_cast<float>((coords[k] + origin) / scale);
        }

        // 像素坐标先按原顺序做三次 float 运算，再以 double 减去上一层的总位移。
        template <size_t N>
        static void restoreAxis(const std::array<float, N> &coords,
                                float extent, float origin, float offset,
                                bool layout, const std::array<double, N> &trans,
                                std::array<double, N> &out) {
#if defined(__SSE2__) || defined(_M_X64)
            if constexpr(N % 4 == 0) {
                for(size_t k = 0; k < N; k += 4) {
                    auto b = _mm_loadu_ps(coords.data() + k);
                    if(!layout) {
                        b = _mm_mul_ps(b, _mm_set1_ps(extent));
                        b = _mm_sub_ps(b, _mm_set1_ps(origin));
                        b = _mm_sub_ps(b, _mm_set1_ps(offset));
                    }
                    const auto lo = _mm_cvtps_pd(b);
                    const auto hi = _mm_cvtps_pd(_mm_movehl_ps(b, b));
                    _mm_storeu_pd(
                        out.data() + k,
                        _mm_sub_pd(lo, _mm_loadu_pd(trans.data() + k)));
                    _mm_storeu_pd(
                        out.data() + k + 2,
                        _mm_sub_pd(hi, _mm_loadu_pd(trans.data() + k + 2)));
                }
                return;
            }
#endif
            for(size_t k = 0; k < N; ++k) {
                float b = coords[k];
                if(!layout)
                    b = b * extent - origin - offset;
                out[k] = static_cast<double>(b) - trans[k];
            }
        }

        template <size_t N>
        void
        evaluateBatchImpl(const float *us, const float *vs, float *dest,
                          bool allowIdentitySkip,
                          const std::vector<GridStep> *steps = nullptr) const {
            if(count_ == 0) {
                std::fill_n(dest, 2 * N, 0.0f);
                return;
            }
            struct Batch {
                std::array<double, N> x, y;
                uint32_t inheritMask;
            };
            thread_local std::vector<Batch> storage;
            if(storage.size() < count_ * 2 + 1)
                storage.resize(count_ * 2 + 1);
            auto *points = storage.data();
            auto *caches = Caches().data();
            size_t pointCount = 0;
            // trans 已按顺序累加的栈前缀。下一层曲面只会在栈尾追加
            // 位移，未被变换的前缀无需重复求和。
            size_t summed = 0;
            uint32_t geometryMask = 0x1F0u;
            std::array<double, N> transX{}, transY{};
            const size_t stepCount = steps ? steps->size() : count_;
            for(size_t step = 0; step < stepCount; ++step) {
                const int i = steps ? (*steps)[step].index
                                    : static_cast<int>(count_ - 1 - step);
                const SurfaceEntry &surface = chain_[static_cast<size_t>(i)];
                const bool innermost = step == 0;
                if(innermost || surface.type == 1) {
                    auto &point = points[pointCount++];
                    point.inheritMask = geometryMask;
                    std::array<float, N> xs, ys;
                    if(innermost) {
                        std::copy_n(us, N, xs.data());
                        std::copy_n(vs, N, ys.data());
                    } else {
                        normalizeAxis(transY, surface.originY, surface.height,
                                      xs);
                        normalizeAxis(transX, surface.originX, surface.width,
                                      ys);
                    }
                    if(surface.type == 1) {
#if defined(__SSE2__) || defined(_M_X64)
                        if constexpr(N % 4 == 0) {
                            for(size_t k = 0; k < N; k += 4)
                                evalBezierFour(surface.controlPts.data(),
                                               xs.data() + k, ys.data() + k);
                        } else
#endif
                        {
                            for(size_t lane = 0; lane < N; ++lane)
                                evalBezierSurface(surface.controlPts.data(),
                                                  xs[lane], ys[lane], xs[lane],
                                                  ys[lane]);
                        }
                    } else if(surface.type != 3) {
                        xs.swap(ys);
                    }
                    restoreAxis(xs, surface.width, surface.originX,
                                surface.currOx, surface.type == 3, transX,
                                point.x);
                    restoreAxis(ys, surface.height, surface.originY,
                                surface.currOy, surface.type == 3, transY,
                                point.y);
                }
                // 只有平移时各点的线性变换均为单位阵。部分继承仍需更新
                // 逐点掩码，后续的位移分栈和外层旋转、缩放都依赖它。
                const bool translate = steps
                    ? (*steps)[step].translate
                    : allowIdentitySkip && translationOnly(surface);
                if(translate && (surface.currInheritMask & 0x1F0u) != 0x1F0u) {
                    for(size_t pi = 0; pi < pointCount; ++pi)
                        points[pi].inheritMask &= surface.currInheritMask;
                } else if(!translate) {
                    summed = 0;
                    uint32_t previousMask = 0;
                    const SurfaceLinearMatrix *matrix = nullptr;
                    for(size_t pi = 0; pi < pointCount; ++pi) {
                        auto &point = points[pi];
                        const uint32_t mask =
                            (i == 0 || innermost) ? 0x1F0u : point.inheritMask;
                        if(pi == 0 || mask != previousMask) {
                            matrix = &linearFor(caches[i], surface, mask);
                            previousMask = mask;
                        }
#if defined(__SSE2__) || defined(_M_X64)
                        // Pair independent samples, never two summands of the
                        // same sample. The point order and precision stay
                        // intact.
                        if constexpr(N % 2 == 0) {
                            const auto a = _mm_set1_pd(matrix->a);
                            const auto b = _mm_set1_pd(matrix->b);
                            const auto c = _mm_set1_pd(matrix->c);
                            const auto d = _mm_set1_pd(matrix->d);
                            for(size_t k = 0; k < N; k += 2) {
                                const auto x = _mm_loadu_pd(point.x.data() + k);
                                const auto y = _mm_loadu_pd(point.y.data() + k);
                                const auto ox = _mm_add_pd(_mm_mul_pd(a, x),
                                                           _mm_mul_pd(b, y));
                                const auto oy = _mm_add_pd(_mm_mul_pd(c, x),
                                                           _mm_mul_pd(d, y));
                                _mm_storeu_pd(point.x.data() + k, ox);
                                _mm_storeu_pd(point.y.data() + k, oy);
                            }
                        } else
#endif
                        {
                            for(size_t lane = 0; lane < N; ++lane) {
                                const double x = point.x[lane],
                                             y = point.y[lane];
                                const double ox = matrix->a * x + matrix->b * y;
                                const double oy = matrix->c * x + matrix->d * y;
                                point.x[lane] = ox;
                                point.y[lane] = oy;
                            }
                        }
                        point.inheritMask &= surface.currInheritMask;
                    }
                }
                const double posX = surface.currCoordx;
                const double posY = surface.currCoordy;
                // 只有下一块曲面或最终输出会读取合计。按原栈序求和后
                // 再加本层位移，提前并入栈顶会改变舍入结果。
                if(i == 0 || chain_[i - 1].type == 1) {
                    if(!summed) {
                        transX.fill(0.0);
                        transY.fill(0.0);
                    }
                    for(size_t pi = summed; pi < pointCount; ++pi) {
                        const auto &point = points[pi];
#if defined(__SSE2__) || defined(_M_X64)
                        if constexpr(N % 2 == 0) {
                            for(size_t k = 0; k < N; k += 2) {
                                _mm_storeu_pd(
                                    transX.data() + k,
                                    _mm_add_pd(
                                        _mm_loadu_pd(transX.data() + k),
                                        _mm_loadu_pd(point.x.data() + k)));
                                _mm_storeu_pd(
                                    transY.data() + k,
                                    _mm_add_pd(
                                        _mm_loadu_pd(transY.data() + k),
                                        _mm_loadu_pd(point.y.data() + k)));
                            }
                        } else
#endif
                            for(size_t lane = 0; lane < N; ++lane) {
                                transX[lane] += point.x[lane];
                                transY[lane] += point.y[lane];
                            }
                    }
                    addOffset(transX, transY, posX, posY);
                    if(i == 0)
                        break;
                    // 仅在本层没有向栈顶另加位移时，合计才与实际栈前缀
                    // 逐位一致。非零位移与栈顶合并后必须按原顺序重算。
                    summed = allowIdentitySkip && posX == 0.0 && posY == 0.0
                        ? pointCount
                        : 0;
                }
                geometryMask &= surface.currInheritMask;
                auto &last = points[pointCount - 1];
                if(last.inheritMask == 0x1F0u) {
                    if(allowIdentitySkip && posX == 0.0 && posY == 0.0)
                        continue;
                    addOffset(last.x, last.y, posX, posY);
                } else {
                    auto &offset = points[pointCount++];
                    offset.x.fill(posX);
                    offset.y.fill(posY);
                    offset.inheritMask = 0x1F0u;
                }
            }
            // 单位阵中的 0 * Inf 会产生 NaN。非有限值会一直传播到最终
            // 合计，此时在写出前用完整矩阵重算这一批，保留异常值语义。
#if defined(__SSE2__) || defined(_M_X64)
            if constexpr(N % 2 == 0) {
                // 先检查整批，再交错写出 XY。输入与输出重叠时，异常值
                // 重算仍能读取完整的原始样本。无序比较也将 NaN 判为异常。
                const auto sign = _mm_set1_pd(-0.0);
                const auto inf =
                    _mm_set1_pd(std::numeric_limits<double>::infinity());
                auto bad = _mm_setzero_pd();
                for(size_t k = 0; k < N; k += 2) {
                    const auto x = _mm_loadu_pd(transX.data() + k);
                    const auto y = _mm_loadu_pd(transY.data() + k);
                    const auto bx = _mm_cmpnlt_pd(_mm_andnot_pd(sign, x), inf);
                    const auto by = _mm_cmpnlt_pd(_mm_andnot_pd(sign, y), inf);
                    bad = _mm_or_pd(bad, _mm_or_pd(bx, by));
                }
                if(allowIdentitySkip && _mm_movemask_pd(bad))
                    return evaluateBatchImpl<N>(us, vs, dest, false);
                for(size_t k = 0; k < N; k += 2) {
                    const auto x =
                        _mm_cvtpd_ps(_mm_loadu_pd(transX.data() + k));
                    const auto y =
                        _mm_cvtpd_ps(_mm_loadu_pd(transY.data() + k));
                    _mm_storeu_ps(dest + 2 * k, _mm_unpacklo_ps(x, y));
                }
                return;
            }
#endif
            if(allowIdentitySkip) {
                for(size_t lane = 0; lane < N; ++lane)
                    if(!std::isfinite(transX[lane]) ||
                       !std::isfinite(transY[lane]))
                        return evaluateBatchImpl<N>(us, vs, dest, false);
            }
            for(size_t lane = 0; lane < N; ++lane) {
                dest[2 * lane] = static_cast<float>(transX[lane]);
                dest[2 * lane + 1] = static_cast<float>(transY[lane]);
            }
        }

        struct MatrixCache {
            SurfaceLinearMatrix matrices[32];
            uint32_t ready = 0;
        };

        static std::vector<MatrixCache> &Caches() {
            thread_local std::vector<MatrixCache> caches;
            return caches;
        }

        static const SurfaceLinearMatrix &linearFor(MatrixCache &cache,
                                                    const SurfaceEntry &surface,
                                                    uint32_t mask) {
            const uint32_t key = (mask >> 4) & 0x1Fu;
            const uint32_t bit = 1u << key;
            if((cache.ready & bit) == 0) {
                auto &matrix = cache.matrices[key];
                buildMotionLinear(surface, key << 4, matrix.a, matrix.b,
                                  matrix.c, matrix.d);
                cache.ready |= bit;
            }
            return cache.matrices[key];
        }

        const SurfaceEntry *chain_;
        size_t count_;
    };

    inline void evaluateSurfaceChain(const std::vector<SurfaceEntry> &chain,
                                     float u, float v, float &outX,
                                     float &outY) {
        SurfaceChainEvaluator(chain).evaluate(u, v, outX, outY);
    }

    // sdl3 buildRectMesh corner UVs: {texX, texY} mapped to evaluator (u=texY,
    // v=texX). Our corner order is TL, TR, BR, BL.
    inline void buildRectCorners(const std::vector<SurfaceEntry> &chain,
                                 std::array<float, 8> &outCorners) {
        SurfaceChainEvaluator evaluator(chain);
        constexpr float us[] = { 0.0f, 0.0f, 1.0f, 1.0f };
        constexpr float vs[] = { 0.0f, 1.0f, 1.0f, 0.0f };
        evaluator.evaluateBatch<4>(us, vs, outCorners.data());
    }

    inline constexpr size_t ellipseSegments = 64;

    // Point and ellipse hit meshes have the same sampled perimeter. Keep
    // the original angular step, UV orientation and center at vertex zero.
    inline void buildEllipse(const std::vector<SurfaceEntry> &chain,
                             std::vector<float> &outPoints) {
        struct Perimeter {
            std::array<float, ellipseSegments> us, vs;
            Perimeter() {
                for(size_t i = 0; i < ellipseSegments; ++i) {
                    const double angle = i * 6.28318530718 / ellipseSegments;
                    us[i] = static_cast<float>(0.5 + 0.5 * std::sin(angle));
                    vs[i] = static_cast<float>(0.5 + 0.5 * std::cos(angle));
                }
            }
        };
        static const Perimeter ring;
        SurfaceChainEvaluator evaluator(chain);
        outPoints.resize(2 * (ellipseSegments + 1));
        evaluator.evaluate(0.5f, 0.5f, outPoints[0], outPoints[1]);
        constexpr size_t batchSize = 16;
        static_assert(ellipseSegments % batchSize == 0);
        for(size_t i = 0; i < ellipseSegments; i += batchSize)
            evaluator.evaluateBatch<batchSize>(ring.us.data() + i,
                                               ring.vs.data() + i,
                                               outPoints.data() + 2 * (i + 1));
    }

    // sdl3 buildSubdivMesh: (div+1)^2 vertices. Grid column gx maps to texture
    // x; row gy to texture y. Returns vertex count per axis = div+1.
    inline void SurfaceChainEvaluator::buildSubdivMesh(
        int div, std::vector<float> &outPoints) const {
        div = std::clamp(div, 1, 254);
        const int n = div + 1;
        outPoints.resize(static_cast<size_t>(n) * n * 2u);
        sampleGrid(div, 0, n * n, outPoints.data());
    }

    inline void SurfaceChainEvaluator::sampleGrid(int div, int first, int end,
                                                  float *points) const {
        const int n = div + 1;
        float *dest = points + 2 * first;
        std::array<float, 255> uv;
        for(int i = 0; i < n; ++i)
            uv[i] = static_cast<float>(i) / static_cast<float>(div);
        // Carry partial batches across rows, preserving row-major output.
        constexpr int batchSize = 16;
        const auto *steps =
            end - first >= 2 * batchSize ? prepareGridSteps() : nullptr;
        float us[batchSize], vs[batchSize];
        int used = 0;
        int column = first % n;
        for(int gy = first / n; gy * n < end; ++gy) {
            const int limit = std::min(n, end - gy * n);
            for(int gx = column; gx < limit; ++gx) {
                us[used] = uv[gy];
                vs[used++] = uv[gx];
                if(used == batchSize) {
                    evaluateBatchImpl<batchSize>(us, vs, dest, true, steps);
                    dest += 2 * batchSize;
                    used = 0;
                }
            }
            column = 0;
        }
        int k = 0;
        for(; k + 4 <= used; k += 4) {
            evaluateBatch<4>(us + k, vs + k, dest);
            dest += 8;
        }
        // A square has remainder zero or one modulo four.
        if(k < used)
            evaluate(us[k], vs[k], dest[0], dest[1]);
    }

    inline void buildSubdivMesh(const std::vector<SurfaceEntry> &chain, int div,
                                std::vector<float> &outPoints) {
        SurfaceChainEvaluator(chain).buildSubdivMesh(div, outPoints);
    }

    // Compile on the same thread immediately after sampling the grid, while
    // its mask-dependent matrices are still available. linearFor also builds
    // missing matrices when called without a preceding CPU grid evaluation.
    inline std::shared_ptr<const krkr::mesh::Surface>
    SurfaceChainEvaluator::compileSurface() const {
        using krkr::mesh::Surface;
        if(count_ == 0 || count_ > Surface::maxDepth)
            return {};
        auto result = std::make_shared<Surface>();
        result->depth = static_cast<int>(count_);
        auto &out = result->stages;
        // Each stage has 12 scalar fields and at least one 2x2 matrix.
        // A patch adds its control net and, unless innermost, one matrix
        // here and in each ancestor. Partial inheritance can split off
        // additional offsets, in which case the vector grows normally.
        size_t fields = 16 * count_;
        for(size_t i = 0; i < count_; ++i)
            if(chain_[i].type == 1)
                fields += 32 + (i + 1 == count_ ? 0 : 4 * (i + 1));
        out.reserve(fields);
        auto *caches = Caches().data();
        std::array<uint32_t, Surface::maxDepth * 2> masks{};
        size_t count = 0;
        uint32_t geometry = 0x1F0u;
        for(size_t i = count_; i-- > 0;) {
            const auto &m = chain_[i];
            const bool inner = i + 1 == count_;
            const bool push = inner || m.type == 1;
            if(push)
                masks[count++] = geometry;
            // Header, optional 4x4 patch, then one linear matrix per live
            // point.
            out.insert(out.end(),
                       { double(m.type), double(count), double(push), m.width,
                         m.height, m.originX, m.originY, m.currOx, m.currOy,
                         m.currCoordx, m.currCoordy });
            if(m.type == 1)
                out.insert(out.end(), m.controlPts.begin(), m.controlPts.end());
            for(size_t j = 0; j < count; ++j) {
                const auto &linear = linearFor(
                    caches[i], m, inner || i == 0 ? 0x1F0u : masks[j]);
                out.insert(out.end(),
                           { linear.a, linear.b, linear.c, linear.d });
                masks[j] &= m.currInheritMask;
            }
            bool split = masks[count - 1] != 0x1F0u;
            out.push_back(split);
            if(split)
                masks[count++] = 0x1F0u;
            geometry &= m.currInheritMask;
        }
        return result;
    }

    inline std::shared_ptr<const krkr::mesh::Surface>
    compileSurface(const std::vector<SurfaceEntry> &chain) {
        if(chain.size() > krkr::mesh::Surface::maxDepth)
            return {};
        return SurfaceChainEvaluator(chain).compileSurface();
    }

} // namespace motion::surface
