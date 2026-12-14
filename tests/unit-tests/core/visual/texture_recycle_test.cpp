#include <catch2/catch_test_macros.hpp>

#include "RenderManager.h"

// t10：iTVPTexture2D 释放队列（RecycleProcess）的回归。
//
// 背景（macOS 实测）：`RecycleProcess()` 原来直接 range-for 遍历文件内静态
// vector `_toDeleteTextures`，并在循环里 `delete tex`。`delete` 会沿析构链
// 释放这张纹理持有的其它纹理（双驻留纹理释放它的软件纹理），那些 `Release()`
// 又会往同一个 vector 里 `push_back`；一旦 push 触发重新分配，range-for 的
// 迭代器就悬垂 —— `KRKR2_GPU_COPY=1 KRKR2_GPU_RESIZE_COPY=1` 跑
// `tools/game-smoke/repros/motion_sla_baseline.py` 得到
// `EXC_BAD_ACCESS @ iTVPTexture2D::RecycleProcess`（栈：RecycleProcess ←
// event::UpdateFrame）。同一段代码末尾的 `clear()` 还会把"删除过程中新入队"
// 的条目一起丢掉（迭代器被破坏时就是泄漏）。
//
// 还有一条**重复入队**路径：`TextureLease::AddPresentRef()` 对"已经交给释放
// 队列"的纹理（PresentRefs==0 && RefCount==0）直接返回，但租约仍记下 owner、
// 并在 Reset 时照旧调用 `ReleasePresentRef()` → 同一个指针进队两次、被 delete
// 两次（第二次落在已释放内存上）。
//
// 本文件用最小的 iTVPTexture2D 子类把这三条契约钉住（不需要设备、不需要
// Window/Layer）：
//   1. 释放后的纹理在下一轮 RecycleProcess 里析构恰好一次；
//   2. 在析构链里新入队的纹理延到下一轮回收，既不丢失也不二次释放；
//   3. 重复入队（Release + ReleasePresentRef）只析构一次；
//   4. 入队后被 AddRef 复活的纹理不能删，重新释放后也只析构一次。

namespace {
    // 只用于队列测试的纹理：所有像素接口都是空实现，析构时计数，并可选地
    // 在析构里再 Release 另一张（复刻"删除过程中新入队"）。
    struct ProbeTexture : iTVPTexture2D {
        explicit ProbeTexture(int w = 8, int h = 8) : iTVPTexture2D(w, h) {}

        ~ProbeTexture() override {
            ++Destroyed();
            // 复刻双驻留纹理的析构链：删自己时顺手 Release 另一张纹理，
            // 于是删除过程中队列里又出现新条目。
            if(auto *next = ReleaseOnDestroy) {
                ReleaseOnDestroy = nullptr;
                next->Release();
            }
        }

        TVPTextureFormat::e GetFormat() const override {
            return TVPTextureFormat::RGBA;
        }
        void Update(const void *, TVPTextureFormat::e, int,
                    const tTVPRect &) override {}
        uint32_t GetPoint(int, int) override { return 0; }
        void SetPoint(int, int, uint32_t) override {}
        bool IsStatic() override { return false; }
        bool IsOpaque() override { return false; }
        krkr::render::TextureFrame GetPresentationFrame() override {
            return krkr::render::RGBAFrame{ 0, 0, nullptr, 0 };
        }

        // 析构时顺手 Release 的"下一张"（nullptr 表示没有）。
        ProbeTexture *ReleaseOnDestroy = nullptr;

        static int &Destroyed() {
            static int count = 0;
            return count;
        }
    };

    // 每个用例前把队列清空、计数归零（同一进程里其它用例可能留下条目）。
    void ResetQueue() {
        iTVPTexture2D::RecycleProcess();
        iTVPTexture2D::RecycleProcess();
        ProbeTexture::Destroyed() = 0;
    }
} // namespace

TEST_CASE("released textures are destroyed exactly once by RecycleProcess") {
    ResetQueue();
    auto *first = new ProbeTexture;
    auto *second = new ProbeTexture;
    auto *third = new ProbeTexture;

    first->Release();
    second->Release();
    third->Release();

    iTVPTexture2D::RecycleProcess();
    CHECK(ProbeTexture::Destroyed() == 3);

    // 队列已空：再跑一轮不应有任何析构（也不应崩）。
    iTVPTexture2D::RecycleProcess();
    CHECK(ProbeTexture::Destroyed() == 3);
}

TEST_CASE("a texture queued from a destructor is deferred, not lost") {
    ResetQueue();
    auto *outer = new ProbeTexture;
    auto *inner = new ProbeTexture;

    // outer 析构时 Release inner → inner 在"删除过程中"入队。
    outer->ReleaseOnDestroy = inner;
    outer->Release();

    iTVPTexture2D::RecycleProcess();
    // 这一代只删 outer；inner 是删除过程中入队的，延到下一轮（修复前这里是
    // 悬垂迭代器 + 末尾 clear 丢条目，表现为崩溃或泄漏）。
    CHECK(ProbeTexture::Destroyed() == 1);

    iTVPTexture2D::RecycleProcess();
    CHECK(ProbeTexture::Destroyed() == 2); // 恰好一次，没有二次释放

    iTVPTexture2D::RecycleProcess();
    CHECK(ProbeTexture::Destroyed() == 2);
}

TEST_CASE("duplicate queueing does not double delete") {
    ResetQueue();
    auto *texture = new ProbeTexture;

    // 重复入队的三条真实路径：Release 两次、以及"已交队列"后仍被
    // ReleasePresentRef 再 push 一次（TextureLease::AddPresentRef 会提前返回，
    // 但租约照样在 Reset 时调 ReleasePresentRef）。
    texture->Release();
    texture->Release(); // RefCount 已经是 0：直接返回
    texture->ReleasePresentRef(); // PresentRefs==0 && RefCount==0：重复入队

    iTVPTexture2D::RecycleProcess();
    CHECK(ProbeTexture::Destroyed() == 1);

    iTVPTexture2D::RecycleProcess();
    CHECK(ProbeTexture::Destroyed() == 1);
}

TEST_CASE("a texture revived after queueing is not destroyed") {
    ResetQueue();
    auto *texture = new ProbeTexture;

    texture->Release(); // 入队
    texture->AddRef(); // 复活（RefCount 0 → 1）

    iTVPTexture2D::RecycleProcess();
    // 仍被引用：不能删，挂回队列等下一次。
    CHECK(ProbeTexture::Destroyed() == 0);

    texture->Release(); // 真正释放（队列里已有它，入队必须幂等）
    iTVPTexture2D::RecycleProcess();
    CHECK(ProbeTexture::Destroyed() == 1);

    iTVPTexture2D::RecycleProcess();
    CHECK(ProbeTexture::Destroyed() == 1);
}
