#!/usr/bin/env python3
"""Render and check the scene matrix: which scene covers which blend method.

`scene_matrix.json` is the data: every render method the engine can dispatch for
a layer, plus the scenes that exercise it. Hand-written coverage tables rot, so
the table is checked against the code it claims to describe:

  * the dispatch names come from `Info[bmX].Init(...)` in `RenderManager.cpp`;
  * `BltImage` in `LayerIntf.cpp` maps a draw type plus destination type to a
    `bm*` method, and `drawable.h` says which destination types carry alpha;
  * the fixtures declare their cells in literal tables, so the methods they
    reach follow from those tables: blend cells (`CELLS`), fill cells
    (`FILL_CELLS` -> `ConstColorAlphaBlend*`) and cross-fade cells
    (`TRANS_CELLS` -> `ConstAlphaBlend_SD*`).

    python3 tools/trace/scene_matrix.py                 # table, human readable
    python3 tools/trace/scene_matrix.py --check         # fail on drift
    python3 tools/trace/scene_matrix.py --json          # machine readable
    python3 tools/trace/scene_matrix.py --method PsDiff5Blend

Exit codes: 0 consistent, 1 drift found by `--check` or an unknown `--method`,
2 usage error or unreadable input.
"""
import argparse
import json
import re
import sys
from pathlib import Path

MATRIX = "tools/trace/scene_matrix.json"
REGISTRY = "cpp/core/visual/backend/sdlgpu/GpuOperatorRegistry.cpp"


def parse_registry(source):
    """GpuOperatorRegistry.cpp 的 kGpuOperators 表行（每行一个算子）。"""
    start = source.find("const GpuOperatorSpec kGpuOperators[] = {")
    if start < 0:
        raise MatrixError("cannot find kGpuOperators in " + REGISTRY)
    end = source.find("};", start)
    if end < 0:
        raise MatrixError("unterminated kGpuOperators table in " + REGISTRY)
    pattern = re.compile(
        r'\{\s*"([^"]+)",\s*(OpFamily::\w+),\s*(GpuParamProfile::\w+),'
        r'\s*(GpuParamTransform::\w+),\s*(true|false),\s*(true|false),'
        r'\s*(DstBlendOp::\w+)\s*\}', re.S)
    rows = pattern.findall(source[start:end])
    if not rows:
        raise MatrixError("kGpuOperators has no parsable rows")
    return rows


class MatrixError(Exception):
    """The matrix or one of its inputs cannot be read."""


def read_text(root, relative):
    path = Path(root) / relative
    try:
        return path.read_text(encoding="utf-8")
    except OSError as error:
        raise MatrixError(f"cannot read {relative}: {error}") from error


def parse_dispatch(source):
    """bm* name -> [normal, hda, withOpa, withOpaHDA] (None when unbound)."""
    dispatch = {}
    for match in re.finditer(r"Info\[(bm\w+)\]\.Init\(mgr,(.*?)\);", source,
                             re.S):
        bm = match.group(1)
        names = []
        for raw in match.group(2).split(","):
            raw = raw.strip()
            found = re.fullmatch(r'"([^"]+)"', raw)
            names.append(found.group(1) if found else None)
        while len(names) < 4:
            names.append(None)
        dispatch[bm] = names
    if not dispatch:
        raise MatrixError("no Info[bm*].Init(...) entries found")
    return dispatch


def parse_unimplemented(source):
    """bm* methods whose GetRenderMethod() case returns nullptr."""
    unimplemented = set()
    match = re.search(r"GetRenderMethod\(tjs_int opa, bool hda,.*?\n    \}",
                      source, re.S)
    if not match:
        return unimplemented
    body = match.group(0)
    for case in re.finditer(r"case (bm\w+):(.*?)(?=case bm\w+:|\Z)", body,
                            re.S):
        if re.search(r"return nullptr;", case.group(2)):
            unimplemented.add(case.group(1))
    return unimplemented


def parse_alpha_types(source):
    """Layer types whose destination carries alpha / additive alpha."""
    def members(function):
        match = re.search(
            function + r"\s*\(tTVPLayerType type\)\s*\{(.*?)\n\}",
            source, re.S)
        if not match:
            raise MatrixError(f"cannot find {function} in drawable.h")
        return set(re.findall(r"type == (lt\w+)", match.group(1)))

    return (members("TVPIsTypeUsingAlpha"),
            members("TVPIsTypeUsingAddAlpha"))


def parse_blt_image(source):
    """Draw type -> [bm for alpha destination, add-alpha, plain]."""
    start = source.find("void tTJSNI_BaseLayer::BltImage(")
    if start < 0:
        raise MatrixError("cannot find BltImage in LayerIntf.cpp")
    body = brace_block(source, source.find("{", start))
    mapping = {}
    cases = list(re.finditer(r"case (lt\w+):", body))
    for index, case in enumerate(cases):
        end = cases[index + 1].start() if index + 1 < len(cases) else len(body)
        methods = re.findall(r"met = (bm\w+);", body[case.start():end])
        if methods:
            mapping[case.group(1)] = methods
    if not mapping:
        raise MatrixError("no 'met = bm*;' assignments in BltImage")
    return mapping


def brace_block(source, open_index):
    """Text of the { } block starting at open_index."""
    if open_index < 0 or source[open_index] != "{":
        raise MatrixError("expected a block start")
    depth = 0
    for index in range(open_index, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[open_index:index + 1]
    raise MatrixError("unterminated block")


def parse_cells(scene_source):
    """The blend-matrix CELLS table: (draw, dest, holdAlpha, opacity)."""
    match = re.search(r"const CELLS = \[(.*?)\n\];", scene_source, re.S)
    if not match:
        raise MatrixError("cannot find a literal CELLS table in the scene")
    cells = []
    for line in match.group(1).splitlines():
        entry = re.match(
            r"^\s*\[(lt\w+),\s*(lt\w+),\s*(\d+),\s*(\d+)\]\s*,?", line)
        if entry:
            cells.append((entry.group(1), entry.group(2),
                          bool(int(entry.group(3))), int(entry.group(4))))
    if not cells:
        raise MatrixError("CELLS table holds no entries")
    return cells


# ColorRect(opa<255) picks the fill method from the layer's DrawFace, which the
# layer type determines (`tTJSNI_BaseLayer::ColorRect`).
FILL_METHODS = {
    "ltAlpha": "ConstColorAlphaBlend_d",
    "ltAddAlpha": "ConstColorAlphaBlend_a",
    "ltOpaque": "ConstColorAlphaBlend",
}

# The cross-fade handler selects its SD variant from the destination layer type
# (`tTVPCrossFadeTransHandler::Blend`).
TRANS_METHODS = {
    "ltOpaque": "ConstAlphaBlend_SD",
    "ltAlpha": "ConstAlphaBlend_SD_d",
    "ltAddAlpha": "ConstAlphaBlend_SD_a",
}


def parse_fill_cells(scene_source):
    """The fixture's FILL_CELLS table: (layer type, fill opacity)."""
    match = re.search(r"const FILL_CELLS = \[(.*?)\n\];", scene_source, re.S)
    if not match:
        return []
    cells = []
    for line in match.group(1).splitlines():
        entry = re.match(r"^\s*\[(lt\w+),\s*(\d+)\]\s*,?", line)
        if entry:
            cells.append((entry.group(1), int(entry.group(2))))
    return cells


def parse_trans_cells(scene_source):
    """The transition scene's TRANS_CELLS table: (destination layer type)."""
    match = re.search(r"const TRANS_CELLS = \[(.*?)\n\];", scene_source, re.S)
    if not match:
        return []
    cells = []
    for line in match.group(1).splitlines():
        entry = re.match(r"^\s*\[(lt\w+)\]\s*,?", line)
        if entry:
            cells.append(entry.group(1))
    return cells


def cell_method(cell, mapping, alpha_types, add_alpha_types, dispatch):
    """(bm, method name) for one cell, or (bm, None) when unimplemented."""
    draw, dest, hold_alpha, opacity = cell
    methods = mapping.get(draw)
    if not methods:
        raise MatrixError(f"BltImage has no case for {draw}")
    if len(methods) == 3:
        # Opaque/alpha/add-alpha draws pick the method by destination kind.
        index = 0 if dest in alpha_types else (
            1 if dest in add_alpha_types else 2)
        bm = methods[index]
        hda = hold_alpha
    else:
        bm = methods[0]
        hda = hold_alpha or dest in alpha_types or dest in add_alpha_types
    return bm, method_name(bm, hda, opacity, dispatch)


def method_name(bm, hda, opacity, dispatch):
    names = dispatch.get(bm)
    if not names:
        return None
    copy_like = bm in ("bmCopy", "bmCopyOnAlpha", "bmCopyOnAddAlpha")
    if copy_like and opacity == 255:
        return names[1] if hda else names[0]
    return names[3] if hda else names[2]


def scene_coverage(matrix, root):
    """Methods the fixture tables really reach, plus the parsed cell lists."""
    fixtures = matrix["sources"]
    dispatch = parse_dispatch(read_text(root, fixtures["dispatch"]))
    unimplemented = parse_unimplemented(read_text(root, fixtures["dispatch"]))
    alpha_types, add_alpha_types = parse_alpha_types(
        read_text(root, fixtures["layer_types"]))
    mapping = parse_blt_image(read_text(root, fixtures["blt_image"]))
    blend = matrix["scenes"]["blend-matrix"]
    scene_source = read_text(root, Path(blend["path"]) / blend["scene_file"])
    cells = parse_cells(scene_source)
    reached = {}
    skipped = {}
    for cell in cells:
        bm, name = cell_method(cell, mapping, alpha_types, add_alpha_types,
                               dispatch)
        if bm in unimplemented:
            skipped.setdefault(bm, cell)
            continue
        if name:
            reached.setdefault(name, cell)
        else:
            skipped.setdefault(bm, cell)

    fill_cells = parse_fill_cells(scene_source)
    for layer_type, opa in fill_cells:
        # opa == 255 takes FillColor/FillARGB instead of the blend variant.
        name = FILL_METHODS.get(layer_type) if opa < 255 else None
        if name:
            reached.setdefault(name, ("fill", layer_type, opa))

    trans_cells = []
    if "sd-transition" in matrix["scenes"]:
        trans = matrix["scenes"]["sd-transition"]
        trans_source = read_text(root, Path(trans["path"]) /
                                 trans["scene_file"])
        trans_cells = parse_trans_cells(trans_source)
        for layer_type in trans_cells:
            name = TRANS_METHODS.get(layer_type)
            if name:
                reached.setdefault(name, ("trans", layer_type))
    return {"reached": reached, "skipped": skipped, "cells": cells,
            "fill_cells": fill_cells, "trans_cells": trans_cells,
            "dispatch": dispatch, "unimplemented": unimplemented}


def check(matrix, root):
    """Return a list of drift problems; empty means the matrix is accurate."""
    problems = []
    try:
        coverage = scene_coverage(matrix, root)
    except MatrixError as error:
        # A missing scene or an unparsable table is itself drift; report it and
        # still check everything that does not depend on the fixture.
        problems.append(f"cannot derive scene coverage: {error}")
        coverage = {"reached": {}, "skipped": {}, "cells": [],
                    "dispatch": parse_dispatch(
                        read_text(root, matrix["sources"]["dispatch"])),
                    "unimplemented": set()}
    dispatch = coverage["dispatch"]
    reached = coverage["reached"]

    dispatch_names = {name for names in dispatch.values()
                      for name in names if name}
    methods = matrix["methods"]

    for name in sorted(dispatch_names - set(methods)):
        problems.append(f"method {name} is dispatched by the engine but "
                        f"missing from the matrix")
    for name, entry in sorted(methods.items()):
        if entry.get("blocked") is not None:
            if not str(entry["blocked"]).strip():
                problems.append(f"{name}: blocked needs a reason")
        if entry.get("dispatch", True) is False:
            if not entry.get("used_by"):
                problems.append(f"{name}: dispatch=false needs 'used_by'")
            continue
        if name not in dispatch_names:
            problems.append(f"{name}: not a dispatch name in RenderManager.cpp")
            continue
        scene = entry.get("scene")
        if scene:
            if scene not in matrix["scenes"]:
                problems.append(f"{name}: unknown scene {scene}")
            elif name not in reached:
                problems.append(
                    f"{name}: matrix claims {scene} covers it, but no fixture "
                    f"table entry dispatches to it")
        elif entry.get("blocked"):
            if not entry["blocked"].strip():
                problems.append(f"{name}: blocked needs a reason")
        elif name in reached:
            problems.append(
                f"{name}: marked blank, but blend-matrix CELLS entry "
                f"{reached[name]} dispatches to it")
        unit = entry.get("unit")
        if unit and unit not in read_text(root, matrix["sources"]["unit_tests"]):
            problems.append(f"{name}: unit test text {unit!r} not found")

    for scene, entry in sorted(matrix["scenes"].items()):
        directory = Path(root) / entry["path"]
        if not directory.is_dir():
            problems.append(f"scene {scene}: missing path {entry['path']}")
        elif not (directory / entry["scene_file"]).is_file():
            problems.append(f"scene {scene}: missing {entry['scene_file']}")
        if not entry.get("runner"):
            problems.append(f"scene {scene}: no runnable command recorded")

    for bm in sorted(coverage["skipped"]):
        if bm not in coverage["unimplemented"]:
            problems.append(f"cell with {bm} resolved to no method name")

    # 单一真源：GPU 算子登记表的 62 名必须与矩阵全集一致。测试构造的
    # 临时根目录没有该文件时跳过；仓库树存在时必须通过。
    registry_path = Path(root) / REGISTRY
    if registry_path.is_file():
        try:
            rows = parse_registry(read_text(root, REGISTRY))
        except MatrixError as error:
            problems.append(str(error))
        else:
            names = [row[0] for row in rows]
            if len(names) != 62:
                problems.append(
                    f"operator registry has {len(names)} rows, expected 62")
            if len(set(names)) != len(names):
                problems.append("operator registry contains duplicate names")
            for name in sorted(set(names) - set(methods)):
                problems.append(
                    f"operator registry method {name} missing from the matrix")
            for name in sorted(set(methods) - set(names)):
                problems.append(
                    f"matrix method {name} missing from the operator registry")
    return problems


def render_rows(matrix, coverage):
    rows = []
    for name in sorted(matrix["methods"]):
        entry = matrix["methods"][name]
        if entry.get("blocked"):
            status = "blocked"
        elif entry.get("scene"):
            status = f"scene:{entry['scene']}"
        elif name in coverage["reached"]:
            status = "unexpected scene coverage"
        else:
            status = "blank"
        rows.append({
            "method": name,
            "family": entry.get("family", ""),
            "status": status,
            "unit": entry.get("unit") or "",
            "note": entry.get("note", ""),
        })
    return rows


def print_table(matrix, rows):
    width = max(len(row["method"]) for row in rows)
    print(f"{'method':{width}}  {'family':22s}  {'covered by':18s}  unit")
    for row in rows:
        print(f"{row['method']:{width}}  {row['family']:22s}  "
              f"{row['status']:18s}  {row['unit']}")
    blanks = [row for row in rows if row["status"] in ("blank", "blocked")]
    print(f"\n{len(rows)} methods, {len(blanks)} without a live scene:")
    for row in blanks:
        print(f"  {row['method']:24s} {row['family']:10s} {row['note']}")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=str(
        Path(__file__).resolve().parents[2]),
        help="repository root (default: two levels above this script)")
    parser.add_argument("--matrix", default=MATRIX,
                        help=f"matrix file relative to the root ({MATRIX})")
    parser.add_argument("--check", action="store_true",
                        help="exit 1 when the matrix disagrees with the code")
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--method", default=None,
                        help="print one method and the scene cells reaching it")
    args = parser.parse_args(argv)

    try:
        matrix = json.loads(read_text(args.root, args.matrix))
        coverage = scene_coverage(matrix, args.root)
    except (MatrixError, json.JSONDecodeError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 2

    if args.method:
        entry = matrix["methods"].get(args.method)
        if entry is None:
            print(f"unknown method: {args.method}", file=sys.stderr)
            return 1
        print(json.dumps({"method": args.method, "entry": entry,
                          "cell": coverage["reached"].get(args.method)},
                         indent=2, ensure_ascii=False))
        return 0

    rows = render_rows(matrix, coverage)
    problems = check(matrix, args.root) if args.check else []
    if args.json:
        print(json.dumps({"methods": rows, "problems": problems,
                          "cells": len(coverage["cells"])},
                         indent=2, ensure_ascii=False))
    else:
        print_table(matrix, rows)
        if args.check:
            if problems:
                print("\ndrift:")
                for problem in problems:
                    print(f"  - {problem}")
            else:
                print("\nmatrix matches the engine dispatch and scene tables")
    return 1 if problems else 0


if __name__ == "__main__":
    raise SystemExit(main())
