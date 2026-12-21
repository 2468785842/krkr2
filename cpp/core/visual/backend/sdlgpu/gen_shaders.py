#!/usr/bin/env python3
"""把 GLSL 编成 SPIR-V（macOS 另编 MSL），并生成内嵌字节数组头文件。

构建期执行，运行时不依赖任何着色器工具链。SPIR-V 给 Vulkan/Android，
MSL 只给 Metal。任何工具缺失或转换失败都直接中止构建，不生成 stub 头文件。
"""

import argparse
import os
import subprocess
import sys

# (源文件, 阶段, 生成符号前缀)
SHADERS = [
    ("gpu.vert", "vert", "kGpuVert"),
    ("gpu_present.vert", "vert", "kGpuPresentVert"),
    ("gpu_solid.frag", "frag", "kGpuSolidFrag"),
    ("gpu_texture.frag", "frag", "kGpuTextureFrag"),
    ("gpu_rect.vert", "vert", "kGpuRectVert"),
    ("gpu_blend_instances.vert", "vert", "kGpuBlendInstancesVert"),
    ("gpu_blend2.frag", "frag", "kGpuBlend2Frag"),
    ("gpu_fill.frag", "frag", "kGpuFillFrag"),
    ("gpu_colormap.frag", "frag", "kGpuColorMapFrag"),
    ("gpu_resize.frag", "frag", "kGpuResizeFrag"),
    ("gpu_filter.frag", "frag", "kGpuFilterFrag"),
    ("gpu_univtrans.frag", "frag", "kGpuUnivTransFrag"),
    ("gpu_area.frag", "frag", "kGpuAreaFrag"),
    ("gpu_patch9.frag", "frag", "kGpuPatch9Frag"),
    ("gpu_gauss.frag", "frag", "kGpuGaussFrag"),
    ("gpu_motionmask.frag", "frag", "kGpuMotionMaskFrag"),
    ("gpu_warp.vert", "vert", "kGpuWarpVert"),
    ("gpu_warp.frag", "frag", "kGpuWarpFrag"),
]


def run(cmd):
    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode != 0:
        sys.stderr.write("command failed: %s\n%s\n%s\n" %
                         (" ".join(cmd), result.stdout, result.stderr))
        raise SystemExit(1)


def emit_array(name, data):
    lines = ["static const unsigned char %s[] = {" % name]
    for i in range(0, len(data), 16):
        chunk = ", ".join("0x%02x" % b for b in data[i:i + 16])
        lines.append("    " + chunk + ",")
    lines.append("};")
    lines.append("static const unsigned long %sSize = %d;" % (name, len(data)))
    return "\n".join(lines)


# MSVC 的单个字符串字面量上限是 16380 字节（C2026），整段 MSL 一次性写成
# 一个字面量会在 Windows 上编译失败，所以按块切开后用相邻字面量拼接。
MSL_CHUNK_SIZE = 8000


def emit_string(name, text):
    chunks = [text[i:i + MSL_CHUNK_SIZE]
              for i in range(0, len(text), MSL_CHUNK_SIZE)] or [""]
    parts = "\n".join('R"msl(%s)msl"' % chunk for chunk in chunks)
    return "static const char %s[] =\n%s;" % (name, parts)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--glslang", required=True)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument("--spirv-cross")
    mode.add_argument("--spirv-only", action="store_true")
    ap.add_argument("--source", required=True)
    ap.add_argument("--output", required=True)
    ap.add_argument("--workdir", required=True)
    args = ap.parse_args()

    tools = [args.glslang] if args.spirv_only else [
        args.glslang, args.spirv_cross]
    for tool in tools:
        if not os.path.isfile(tool):
            ap.error("missing host shader compiler: " + tool)

    os.makedirs(args.workdir, exist_ok=True)
    blocks = []
    try:
        for source, stage, prefix in SHADERS:
            src = os.path.join(args.source, source)
            spv = os.path.join(args.workdir, source + ".spv")
            msl = os.path.join(args.workdir, source + ".msl")

            run([args.glslang, "-V", "--target-env", "vulkan1.0",
                 "-S", stage, "-o", spv, src])
            with open(spv, "rb") as fh:
                spv_data = fh.read()
            if not spv_data.startswith(b"\x03\x02\x23\x07"):
                raise SystemExit("Invalid SPIR-V: " + source)
            msl_text = ""
            if not args.spirv_only:
                run([args.spirv_cross, spv, "--msl", "--msl-version", "20100",
                     "--output", msl])
                with open(msl, "r", encoding="utf-8") as fh:
                    msl_text = fh.read()

            blocks.append(emit_array(prefix + "Spirv", spv_data))
            blocks.append(emit_string(prefix + "Msl", msl_text))
    except OSError as error:
        sys.stderr.write("shader tool failed: %s\n" % error)
        raise SystemExit(1)

    os.makedirs(os.path.dirname(args.output) or ".", exist_ok=True)
    with open(args.output, "w", encoding="utf-8") as fh:
        fh.write("// 由 sdlgpu/gen_shaders.py 生成，不要手工编辑。\n")
        fh.write("#pragma once\n")
        fh.write("#define KRKR2_SDLGPU_SHADERS_AVAILABLE 1\n\n")
        fh.write("\n\n".join(blocks))
        fh.write("\n")


main()
