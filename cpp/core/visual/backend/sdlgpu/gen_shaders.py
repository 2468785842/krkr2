#!/usr/bin/env python3
"""把 GLSL 编成 SPIR-V（macOS 另编 MSL），并生成内嵌字节数组头文件。

构建期执行，运行时不依赖任何着色器工具链。SPIR-V 给 Vulkan/Android，
MSL 只给 Metal。任何工具缺失或转换失败都直接中止构建，不生成 stub 头文件。
"""

import argparse
import os
import re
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
    ("gpu_alpha.comp", "comp", "kGpuAlphaComp"),
    ("gpu_fill.frag", "frag", "kGpuFillFrag"),
    ("gpu_colormap.frag", "frag", "kGpuColorMapFrag"),
    ("gpu_resize.frag", "frag", "kGpuResizeFrag"),
    ("gpu_filter.frag", "frag", "kGpuFilterFrag"),
    ("gpu_univtrans.frag", "frag", "kGpuUnivTransFrag"),
    ("gpu_area.frag", "frag", "kGpuAreaFrag"),
    ("gpu_patch9.frag", "frag", "kGpuPatch9Frag"),
    ("gpu_gauss.frag", "frag", "kGpuGaussFrag"),
    ("gpu_warp.vert", "vert", "kGpuWarpVert"),
    ("gpu_warp.frag", "frag", "kGpuWarpFrag"),
    ("gpu_sr_easu.frag", "frag", "kGpuSrEasuFrag"),
    ("gpu_sr_rcas.frag", "frag", "kGpuSrRcasFrag"),
    ("gpu_sr_lanczos.frag", "frag", "kGpuSrLanczosFrag"),
    ("gpu_fi_blend.frag", "frag", "kGpuFiBlendFrag"),
    ("gpu_fi_flow_field.frag", "frag", "kGpuFiFlowFieldFrag"),
    ("gpu_fi_flow_warp.frag", "frag", "kGpuFiFlowWarpFrag"),
]

MOTION_SHADERS = [
    ("gpu_motion_cut.frag", "frag", "kGpuMotionCutFrag"),
    ("gpu_motionmask.frag", "frag", "kGpuMotionMaskFrag"),
    ("gpu_motion_mesh.comp", "comp", "kGpuMotionMeshComp"),
    ("gpu_motion_mesh.comp", "comp", "kGpuMotionMeshUniformComp"),
    ("gpu_motion_tween.comp", "comp", "kGpuMotionTweenComp"),
    ("gpu_motion_physics.comp", "comp", "kGpuMotionPhysicsComp"),
    ("gpu_motion_grid.vert", "vert", "kGpuMotionGridVert"),
    ("gpu_motion_grid.frag", "frag", "kGpuMotionGridFrag"),
    ("gpu_motion_quad.vert", "vert", "kGpuMotionQuadVert"),
    ("gpu_motion_surface.comp", "comp", "kGpuMotionSurfaceComp"),
    ("gpu_motion_batch.comp", "comp", "kGpuMotionBatchComp"),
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


_GLSL_BUFFER = re.compile(
    r"layout\s*\(([^)]*)\)\s*(?:(readonly|writeonly)\s+)?"
    r"(buffer|uniform)\s+([A-Za-z_]\w*)\s*\{",
    re.MULTILINE,
)
_MSL_KERNEL_BUFFER = re.compile(
    r"(\b(?:constant|device)\s+)([A-Za-z_]\w*)(\s*&\s*[A-Za-z_]\w*"
    r"\s*\[\[\s*buffer\(\s*)(\d+)(\s*\)\s*\]\])"
)

_GLSL_TEXTURE = re.compile(
    r"layout\s*\(([^)]*)\)\s*(?:(readonly|writeonly)\s+)?"
    r"uniform\s+(sampler2D|image2D)\s+([A-Za-z_]\w*)\s*;",
    re.MULTILINE,
)
_MSL_KERNEL_TEXTURE = re.compile(
    r"(\btexture2d\s*<[^>]*>\s*)([A-Za-z_]\w*)"
    r"(\s*\[\[\s*texture\(\s*)(\d+)(\s*\)\s*\]\])"
)


def reorder_compute_msl_textures(source, msl_text):
    """Match SDL_GPU's Metal compute texture order.

    SDL_GPU's Metal backend binds sampled textures first, followed by
    read-only storage textures, followed by read-write storage textures.
    SPIRV-Cross numbers MSL textures by first use instead, so compute shaders
    need their generated indices remapped to the SDL_GPU order.
    """
    entries = []
    for match in _GLSL_TEXTURE.finditer(source):
        layout, qualifier, kind, name = match.groups()
        set_match = re.search(r"\bset\s*=\s*(\d+)", layout)
        binding_match = re.search(r"\bbinding\s*=\s*(\d+)", layout)
        if not set_match or not binding_match:
            continue
        group = 0 if kind == "sampler2D" else (
            1 if qualifier == "readonly" else 2)
        entries.append((group, int(set_match.group(1)),
                        int(binding_match.group(1)), name))
    entries.sort()
    assignment = {name: index for index, (_, _, _, name) in enumerate(entries)}
    if not assignment:
        return msl_text

    seen = set()

    def replace(match):
        name = match.group(2)
        if name not in assignment:
            raise SystemExit(
                "MSL compute texture %s is not declared in GLSL" % name)
        index = assignment[name]
        if index in seen:
            raise SystemExit(
                "MSL compute texture %s was assigned twice" % name)
        seen.add(index)
        return "%s%s%s%d%s" % (match.group(1), name, match.group(3),
                               index, match.group(5))

    remapped = _MSL_KERNEL_TEXTURE.sub(replace, msl_text)
    indices = [int(match.group(4))
               for match in _MSL_KERNEL_TEXTURE.finditer(remapped)]
    if indices and (seen != set(range(len(assignment))) or
                    sorted(indices) != list(range(len(assignment)))):
        raise SystemExit(
            "MSL compute textures do not cover the reflected SDL_GPU layout")
    return remapped


_GLSL_SAMPLER = re.compile(
    r"uniform\s+sampler2D\s+([A-Za-z_]\w*)\s*;",
    re.MULTILINE,
)
_MSL_KERNEL_SAMPLER = re.compile(
    r"(\b[A-Za-z_]\w*)Smplr(\s*\[\[\s*sampler\(\s*)(\d+)"
    r"(\s*\)\s*\]\])"
)


def reorder_compute_msl_samplers(source, msl_text):
    """Match SDL_GPU's Metal compute sampler order (GLSL declaration order)."""
    names = [match.group(1) for match in _GLSL_SAMPLER.finditer(source)]
    assignment = {name: index for index, name in enumerate(names)}
    if not assignment:
        return msl_text
    seen = set()

    def replace(match):
        name = match.group(1)
        if name not in assignment:
            raise SystemExit(
                "MSL compute sampler %s is not declared in GLSL" % name)
        index = assignment[name]
        if index in seen:
            raise SystemExit(
                "MSL compute sampler %s was assigned twice" % name)
        seen.add(index)
        return "%sSmplr%s%d%s" % (name, match.group(2), index,
                                  match.group(4))

    remapped = _MSL_KERNEL_SAMPLER.sub(replace, msl_text)
    indices = [int(match.group(3))
               for match in _MSL_KERNEL_SAMPLER.finditer(remapped)]
    if indices and (seen != set(range(len(assignment))) or
                    sorted(indices) != list(range(len(assignment)))):
        raise SystemExit(
            "MSL compute samplers do not cover the reflected SDL_GPU layout")
    return remapped


def reorder_compute_msl_buffers(source, msl_text):
    """Match SDL_GPU's Metal compute buffer order.

    SDL_GPU's Metal backend binds uniform buffers first, followed by
    read-only storage buffers, followed by read-write storage buffers.
    SPIRV-Cross numbers MSL buffers by first use instead, so compute shaders
    need their generated indices remapped to the SDL_GPU order.
    """
    entries = []
    for match in _GLSL_BUFFER.finditer(source):
        layout, qualifier, kind, name = match.groups()
        set_match = re.search(r"\bset\s*=\s*(\d+)", layout)
        binding_match = re.search(r"\bbinding\s*=\s*(\d+)", layout)
        if not set_match or not binding_match:
            continue
        readonly = kind == "buffer" and qualifier == "readonly"
        if kind == "uniform":
            group = 0
        elif readonly:
            group = 1
        else:
            group = 2
        entries.append((group, int(set_match.group(1)),
                        int(binding_match.group(1)), name))
    entries.sort()
    assignment = {name: index for index, (_, _, _, name) in enumerate(entries)}
    if not assignment:
        return msl_text

    seen = set()

    def replace(match):
        type_name = match.group(2)
        if type_name not in assignment:
            raise SystemExit(
                "MSL compute buffer %s is not declared in GLSL" % type_name)
        index = assignment[type_name]
        if index in seen:
            raise SystemExit(
                "MSL compute buffer %s was assigned twice" % type_name)
        seen.add(index)
        return "%s%s%s%d%s" % (match.group(1), type_name, match.group(3),
                               index, match.group(5))

    remapped = _MSL_KERNEL_BUFFER.sub(replace, msl_text)
    indices = [int(match.group(4))
               for match in _MSL_KERNEL_BUFFER.finditer(remapped)]
    if indices and (seen != set(range(len(assignment))) or
                    sorted(indices) != list(range(len(assignment)))):
        raise SystemExit(
            "MSL compute buffers do not cover the reflected SDL_GPU layout")
    return remapped


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--glslang", required=True)
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument("--spirv-cross")
    mode.add_argument("--spirv-only", action="store_true")
    ap.add_argument("--source", required=True)
    ap.add_argument("--motion-source", required=True)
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
        shaders = [(args.source, *entry) for entry in SHADERS]
        shaders.extend((args.motion_source, *entry) for entry in MOTION_SHADERS)
        for directory, source, stage, prefix in shaders:
            src = os.path.join(directory, source)
            mesh_uniform = prefix == "kGpuMotionMeshUniformComp"
            variant = ".uniform" if mesh_uniform else ""
            defines = ["-DKRKR_MESH_UNIFORM=1"] if mesh_uniform else []
            spv = os.path.join(args.workdir, source + variant + ".spv")
            msl = os.path.join(args.workdir, source + ".msl")

            run([args.glslang, "-V", "--target-env", "vulkan1.0",
                 "-S", stage, *defines, "-o", spv, src])
            with open(spv, "rb") as fh:
                spv_data = fh.read()
            if not spv_data.startswith(b"\x03\x02\x23\x07"):
                raise SystemExit("Invalid SPIR-V: " + source)
            msl_text = ""
            # 原地混合、批量合成与曲面遮罩同时供 Vulkan 与 Metal。
            vulkan_only = False
            if not args.spirv_only and not vulkan_only and not mesh_uniform:
                # SDL_GPU 按 binding 绑定片元纹理和采样器。SPIRV-Cross 默认按
                # 首次使用编号，会把 flow warp 的 uMotion 和 uNext 对调。
                # 计算着色器的多个资源组仍需按下方 SDL_GPU 布局分别重排。
                bindings = ["--msl-decoration-binding"] if stage == "frag" else []
                run([args.spirv_cross, spv, "--msl", "--msl-version", "20100",
                     *bindings, "--output", msl])
                with open(msl, "r", encoding="utf-8") as fh:
                    msl_text = fh.read()
                if stage == "comp":
                    with open(src, "r", encoding="utf-8") as fh:
                        msl_text = reorder_compute_msl_buffers(
                            fh.read(), msl_text)
                    with open(src, "r", encoding="utf-8") as fh:
                        msl_text = reorder_compute_msl_textures(
                            fh.read(), msl_text)
                    with open(src, "r", encoding="utf-8") as fh:
                        msl_text = reorder_compute_msl_samplers(
                            fh.read(), msl_text)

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
