#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace krkr::imageops {

    enum class PixelFormat { Gray8 = 1, RGBA8 = 4 };
    enum class Interpolation { Nearest = 0, Area = 1, Linear = 2, Cubic = 3 };

    // 视图借用调用方缓冲区，不保留指针；pitch 按字节计，0 表示紧密排列。
    // 支持正向行布局；缓冲区须覆盖 (height-1)*pitch + width*通道数。
    // 四通道按原始字节独立处理，不交换颜色、不预乘或反预乘 alpha。
    struct ConstImageView {
        const std::uint8_t *data;
        int width, height;
        std::ptrdiff_t pitch;
        PixelFormat format;
    };

    struct ImageView {
        std::uint8_t *data;
        int width, height;
        std::ptrdiff_t pitch;
        PixelFormat format;
        operator ConstImageView() const {
            return { data, width, height, pitch, format };
        }
    };

    struct Point {
        float x, y;
        Point(float x, float y) : x(x), y(y) {}
    };
    using Quad = std::array<Point, 4>;
    // WarpPerspective 双三次采样的 Q15 权重，行号为 fy * 32 + fx。
    using WarpTable = std::array<std::array<short, 16>, 1024>;
    const WarpTable &CubicWarpTable();

    using Matrix3 = std::array<double, 9>;

    class ImageBuffer {
        int width_, height_;
        PixelFormat format_;
        std::unique_ptr<std::uint8_t[]> pixels_;

    public:
        ImageBuffer(int width, int height, PixelFormat format);
        int width() const { return width_; }
        int height() const { return height_; }
        std::ptrdiff_t pitch() const;
        // 可移动、不可复制。初始像素未初始化；Warp 操作会写满输出（含边界）。
        std::uint8_t *data() { return pixels_.get(); }
        const std::uint8_t *data() const { return pixels_.get(); }
        ImageView view();
        ConstImageView view() const;
    };

    // 同步图像任务的线程上限；0 自动选择（最多 8），1 串行。
    void SetThreadCount(int count);
    int GetThreadCount();

    // 同步执行互不依赖的半开区间。嵌套调用串行，所有任务结束后再重抛异常。
    void ForRanges(int count, int maxWorkers,
                   const std::function<void(int, int)> &task);

    // 参数错误抛 std::invalid_argument；内存/线程资源错误按标准 C++ 异常传播。
    // Resize 保留既有 Nearest/Area/Linear/Cubic 映射及像素坐标、舍入语义。
    // 全平台使用独立实现；Linear 保持 OpenCV 4.7.0 的 8 位定点公式，
    // 含 2 倍整数缩小与恒等复制。浮点系数固定计算顺序，不依赖宿主 SIMD 分派。
    // 输入输出缓冲区应独立，允许相同视图的原位恒等操作。
    void Resize(ConstImageView source, ImageView destination,
                Interpolation mode);

    // 一维重采样滤波表，供需要纯权重表达式的消费者（GPU 后端）与 Resize
    // 共用同一份系数生成代码，避免两套实现漂移。
    //
    // 每个目标索引固定 4 个抽头槽位：Linear 只用前 2 个，其余权重为 0；Cubic
    // 用满 4 个。weight 是 Q11（2048）定点系数，与 Resize 内部完全同值。
    // offset 相对源视图原点、**未**按源尺寸钳制，消费者读取时自行钳制（软件
    // Resize 也是在取样时钳制）。vertical 只影响 Linear：水平方向按 OpenCV 的
    // xmin/xmax 钳制系数，垂直方向保留可为负的外推行号。
    struct AxisTap {
        int offset;
        int weight;
    };
    struct AxisFilter {
        std::vector<std::array<AxisTap, 4>> taps;
    };

    // from / to 必须为正；只接受 Linear 与 Cubic（Area 是变长权重，不在此
    // 表达），其它模式抛 std::invalid_argument。
    AxisFilter MakeAxisFilter(int from, int to, Interpolation mode,
                              bool vertical);

    // 与既有 boxFilter 一致：归一化、中心 anchor（偶数核向下取整）、REFLECT_101
    // 边界。 边界相对当前视图，输出尺寸及格式必须等于输入；支持原位操作。
    void BoxBlur(ConstImageView source, ImageView destination, int kernelWidth,
                 int kernelHeight);

    // 输入点采用 float，矩阵为行优先 double；保持旧 Point2f 的精度与顶点顺序。
    Matrix3 PerspectiveTransform(const Quad &source, const Quad &destination);

    // 保持既有零常量边界和正向变换语义；输出独立持有紧密排列的像素。
    // Affine 仅用前三个点，与旧四点数组传入 getAffineTransform 的行为一致。
    ImageBuffer WarpAffine(ConstImageView source, int width, int height,
                           const Quad &sourcePoints,
                           const Quad &destinationPoints, Interpolation mode);
    ImageBuffer WarpPerspective(ConstImageView source, int width, int height,
                                const Quad &sourcePoints,
                                const Quad &destinationPoints,
                                Interpolation mode);

} // namespace krkr::imageops
