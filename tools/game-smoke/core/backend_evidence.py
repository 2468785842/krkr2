"""判断一次引擎运行"这条渲染路径真的执行了"的证据级别，供跨后端用例共用。

背景（t44）：`text-clip-alpha-runtime` 之类的用例最初把"必须出现 `[gpu] 接管 …` 行"
写成硬条件，用来防止"两侧都没画"被当成一致。但 Linux CI 的构建往往没有可用 GPU
路径，这类行永远不会出现，于是用例必然失败——那不是发现缺陷，而是判据绑死了环境。

统一做法：**按运行环境区分证据级别，但不降低像素判据**。
- `gpu`：引擎日志出现 `[gpu] 接管 <方法名>`（或文字快速路径命中计数 `[text] fast-path`），
  说明这次真的走了 GPU 接管分支，像素比对因此有意义。
- `software`：引擎自己记录了路径选择（`[text] route=… reason=…`，t30 起的探针）或
  运行在 software 后端上；软件路径的像素比对同样有意义，只是覆盖的分支不同。
- `None`：两类证据都没有，无法判断这条路径是否执行过 → 用例应失败（这才是要防的假通过）。

`--require-gpu` 留给"确定有 GPU 的 CI"：此时降级不算通过。
"""

TAKEOVER_PREFIX = "[gpu] 接管 "
FAST_PATH_MARKER = "[text] fast-path"
ROUTE_MARKER = "[text] route="

TIER_GPU = "gpu"
TIER_SOFTWARE = "software"


def _takeover_name(line):
    """取接管行里的方法名。

    方法名后面可能紧跟全角括号（例如
    `[gpu] 接管 ApplyColorMap_d（8bit 覆盖率查表合成）`），所以不能直接 split()。
    """
    position = line.find(TAKEOVER_PREFIX)
    if position < 0:
        return None
    rest = line[position + len(TAKEOVER_PREFIX):]
    end = len(rest)
    for index, char in enumerate(rest):
        if not (char.isalnum() or char in "_"):
            end = index
            break
    return rest[:end] or None


def takeover_methods(lines):
    """按出现顺序去重，返回本批日志里被 GPU 接管的方法名。"""
    seen = []
    for line in lines:
        name = _takeover_name(line)
        if name and name not in seen:
            seen.append(name)
    return seen


def engine_route(lines):
    """解析 `[text] route=<选择> reason=<原因>`，返回 (route, reason) 或 None。"""
    for line in lines:
        position = line.find(ROUTE_MARKER)
        if position < 0:
            continue
        text = line[position + len(ROUTE_MARKER):].strip()
        route, _, tail = text.partition(" reason=")
        return route.strip(), tail.strip()
    return None


def classify_run(lines, renderer=None, methods=None):
    """classify() 的补充：显式跑在 software 后端时也算 software 级证据。

    这类用例（例如转场 SD、文字 alpha 层）在 software 上跑的像素比对同样有意义，
    只是不覆盖 GPU 接管分支；把它记成"无证据"会让 CPU-only 环境必然失败。
    """
    tier, detail = classify(lines, methods=methods)
    if tier is None and renderer == "software":
        return TIER_SOFTWARE, "renderer=software（软件路径，不要求 GPU 接管）"
    return tier, detail


def classify(lines, methods=None):
    """返回 (tier, detail)；tier 是 "gpu" / "software" / None。

    `methods` 限定"算证据"的方法名（例如只看文字算子）；None 表示任何接管行都算。
    文字快速路径的命中计数也算 GPU 级证据：它只在引擎选择了 GPU 快速分支时才打印。
    """
    takeover = takeover_methods(lines)
    if methods is not None:
        takeover = [name for name in takeover if name in methods]
    if takeover:
        return TIER_GPU, f"[gpu] 接管 {takeover[0]}"
    for line in lines:
        if FAST_PATH_MARKER in line:
            return TIER_GPU, line.strip()
    route = engine_route(lines)
    if route:
        return TIER_SOFTWARE, f"[text] route={route[0]} reason={route[1]}"
    return None, None
