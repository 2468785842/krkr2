#!/usr/bin/env python3
"""把 GLSL 编成 SPIR-V 与 MSL，并生成内嵌字节数组头文件。

构建期执行，运行时不依赖任何着色器工具链。SPIR-V 给 Vulkan，MSL 给 Metal；
D3D12 需要 DXIL，只能在装有 dxc 的 Windows 构建上生成，见生成的宏。
"""

import argparse
import os
import subprocess
import sys

# (源文件, 阶段, 生成符号前缀)
SHADERS = [
    ("gpu.vert", "vert", "kGpuVert"),
    ("gpu_solid.frag", "frag", "kGpuSolidFrag"),
    ("gpu_texture.frag", "frag", "kGpuTextureFrag"),
    ("gpu_rect.vert", "vert", "kGpuRectVert"),
    ("gpu_blend2.frag", "frag", "kGpuBlend2Frag"),
    ("gpu_fill.frag", "frag", "kGpuFillFrag"),
    ("gpu_colormap.frag", "frag", "kGpuColorMapFrag"),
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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--glslang", required=True)
    ap.add_argument("--spirv-cross", required=True)
    ap.add_argument("--source", required=True)
    ap.add_argument("--output", required=True)
    ap.add_argument("--workdir", required=True)
    args = ap.parse_args()

    os.makedirs(args.workdir, exist_ok=True)
    blocks = []
    for source, stage, prefix in SHADERS:
        src = os.path.join(args.source, source)
        spv = os.path.join(args.workdir, source + ".spv")
        msl = os.path.join(args.workdir, source + ".msl")

        run([args.glslang, "-V", "--target-env", "vulkan1.0",
             "-S", stage, "-o", spv, src])
        run([args.spirv_cross, spv, "--msl", "--msl-version", "20100",
             "--output", msl])

        with open(spv, "rb") as fh:
            spv_data = fh.read()
        with open(msl, "r", encoding="utf-8") as fh:
            msl_text = fh.read()

        blocks.append(emit_array(prefix + "Spirv", spv_data))
        blocks.append("static const char %sMsl[] = R\"msl(%s)msl\";" %
                      (prefix, msl_text))

    os.makedirs(os.path.dirname(args.output) or ".", exist_ok=True)
    with open(args.output, "w", encoding="utf-8") as fh:
        fh.write("// 由 sdlgpu/gen_shaders.py 生成，不要手工编辑。\n")
        fh.write("#pragma once\n\n")
        fh.write("\n\n".join(blocks))
        fh.write("\n")


main()
