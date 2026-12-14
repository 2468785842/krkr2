"""扫描引擎的原生类注册代码，生成 engine-api 的类参考（classes/<ClassName>.md 与 index.md）。

由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/<ClassName>.md。

用法（仓库根目录执行）：
    python tools/gen-api-docs.py                 # 生成到 .agents/skills/engine-api/
    python tools/gen-api-docs.py --check         # 只比较，不写文件；有差异时退出码 1（供 CI 使用）
    python tools/gen-api-docs.py --only Layer System

每个成员的来源与合并规则
------------------------
1. 成员清单以**引擎源码**为准。扫描 TJS_BEGIN_NATIVE_METHOD_DECL / TJS_BEGIN_NATIVE_PROP_DECL /
   TJS_BEGIN_NATIVE_CONSTRUCTOR_DECL 及对应的 END 宏，得到：所属类、成员名、是方法还是属性、
   是否 static、是否 hidden、源码的文件与行号。END 宏里的名字是权威名字（字符串化后注册）。
2. 参数签名以**手册**为准。成员名在源码里没有参数表（原生方法的 C++ 签名是固定的
   Process(result, numparams, param, objthis)，参数按位置在运行时读取），所以签名不能从源码得到。
   手册页面按 `.docs-cache/krkr2doc/docs/kr2doc/contents/f_<Class>_<成员名>.html` 命名，
   取其中的「構文」行作为签名。找不到页面时签名写"手册未记载"。
3. overrides/<ClassName>.md 是人工补充，不参与扫描。脚本只把它原样附在类文件末尾，
   不解析、不改写。文件用 `## <成员名>` 开头的小节对应到成员，其余小节整段附加。
4. 「状态」一栏默认写"未验证"。只有 overrides 里用 `状态：已实现 / 部分实现 / 未实现 / 已验证`
   明确给出的成员才改成对应的值，其余一律保持"未验证"。

扫描范围的限制（如实说明，不假装完整）
- 只扫描经 TJS_*_NATIVE_*_DECL 宏注册的成员。用 ncbind 的 NCB_REGISTER_CLASS 注册的插件类
  不在这里，插件清单见 plugin-api/plugins.md。
- 类名取自 END 宏的注册目标：TJS_NCM_REG_THIS 时用所在的 TVPCreateNativeClass_<Name>() 函数名，
  否则用传入的对象表达式（如 cls）并在注释里保留原样。
- 同名成员在源码里注册多次时，保留第一条并标注"重复注册"。
"""

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT_DIR = ROOT / ".agents" / "skills" / "engine-api"
MANUAL_DIR = ROOT / ".docs-cache" / "krkr2doc" / "docs" / "kr2doc" / "contents"

_MANUAL_NAMES = None


def manual_page(cls, name):
    """按目录里的实际文件名精确匹配手册页。

    macOS 默认文件系统大小写不敏感，直接 is_file() 会把 f_Debug_controller.html
    当成 Debug.Controller 的页面，Linux 上又找不到；这里统一按精确文件名匹配，
    保证两个平台生成同一份文档。
    """
    global _MANUAL_NAMES
    if _MANUAL_NAMES is None:
        _MANUAL_NAMES = ({p.name for p in MANUAL_DIR.iterdir()}
                         if MANUAL_DIR.is_dir() else set())
    filename = f"f_{cls}_{name}.html"
    if filename not in _MANUAL_NAMES:
        return None
    return MANUAL_DIR / filename

GENERATED_HEADER = "<!-- 由 tools/gen-api-docs.py 生成，勿手改；补充请写 overrides/{cls}.md -->"

# 扫描哪些目录：引擎内置类的注册代码都在 cpp/core 下
SCAN_DIRS = ["cpp/core"]

BEGIN_RE = re.compile(
    r"TJS_BEGIN_NATIVE_(METHOD|PROP|CONSTRUCTOR|STATIC_CONSTRUCTOR)_DECL(?:_NO_INSTANCE)?\s*\(\s*"
    r"(?:/\*\s*[^*]*\*/\s*)?(?:[^,()]+,\s*)?[^,()]*?(\w+)\s*\)"
)
END_RE = re.compile(
    r"TJS_END_NATIVE_(HIDDEN_METHOD|STATIC_METHOD|METHOD|PROP|STATIC_PROP|CONSTRUCTOR|"
    r"STATIC_CONSTRUCTOR)_DECL(?:_OUTER)?\s*\(\s*(?:/\*\s*[^*]*\*/\s*)*([^,()]+?)\s*(?:,\s*(?:/\*\s*[^*]*\*/\s*)*(\w+)\s*)?\)"
)


def strip_comments(text):
    """去掉 C/C++ 注释，但保留行数（把注释内容替换成空格）。"""
    out = []
    i = 0
    n = len(text)
    while i < n:
        if text.startswith("//", i):
            j = text.find("\n", i)
            if j < 0:
                j = n
            out.append(" " * (j - i))
            i = j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            if j < 0:
                j = n
            else:
                j += 2
            out.append(re.sub(r"[^\n]", " ", text[i:j]))
            i = j
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


def enclosing_guards(path, line):
    """返回成员所在的 #if / #ifdef 条件（由外到内）。空列表表示无条件编译。

    只做简单的嵌套跟踪，不展开宏：扫描器不知道当前构建定义了哪些宏，
    所以这里的结果要原样写进文档，由读者按构建判断。
    """
    names = []
    text = path.read_text(encoding="utf-8", errors="replace").split("\n")
    for l in text[:line]:
        m = re.match(r"\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)", l)
        if not m:
            continue
        d, rest = m.group(1), m.group(2).strip()
        if d in ("ifdef", "ifndef", "if"):
            names.append("#" + d + " " + rest)
        elif d == "endif":
            names = names[:-1]
        elif d in ("elif", "else") and names:
            names[-1] = names[-1] + " / #" + d + " " + rest
    return names


def find_enclosing_function(lines, idx):
    """从 idx 往上找最近的函数定义行，返回它的名字。"""
    for k in range(idx, max(-1, idx - 20000), -1):
        m = re.match(r"\s*(?:static\s+)?[\w:<>,\s\*&]+?\b(\w+)\s*\([^;]*\)\s*\{?\s*$", lines[k])
        if m and m.group(1) not in ("if", "for", "while", "switch", "return", "else"):
            return m.group(1)
    return None


BEGIN_MEMBERS_RE = re.compile(r"TJS_BEGIN_NATIVE_MEMBERS\s*\(\s*(\w+)\s*\)")
END_MEMBERS_RE = re.compile(r"TJS_END_NATIVE_MEMBERS")


def scan_file(path):
    rel = path.relative_to(ROOT).as_posix()
    raw = path.read_text(encoding="utf-8", errors="replace")
    text = strip_comments(raw)
    lines = text.split("\n")
    members = []
    # 成员定义在类的构造函数里，由 TJS_BEGIN_NATIVE_MEMBERS(<类名>) ... TJS_END_NATIVE_MEMBERS 包住。
    # 先记下这些块的范围，再给块里的每个 END 宏配上类名。
    blocks = []
    opens = [(m.start(), m.group(1)) for m in BEGIN_MEMBERS_RE.finditer(text)]
    for start, cls in opens:
        close = END_MEMBERS_RE.search(text, start)
        blocks.append((start, close.start() if close else len(text), cls))
    # 宏的参数可以跨多行，所以在整段文本上匹配，再由偏移量换算行号。
    for m in END_RE.finditer(text):
        kind = m.group(1)
        first = (m.group(2) or "").strip()
        second = (m.group(3) or "").strip()
        # _OUTER 形式：第一个参数是对象，第二个是名字；否则第一个参数是名字
        is_outer = "_OUTER" in m.group(0)
        if is_outer:
            obj, name = first, second
        else:
            obj, name = "TJS_NCM_REG_THIS", first
        idx = text.count("\n", 0, m.start())
        # 往上找同一成员的 BEGIN 行，作为实现起始位置
        begin_line = None
        for k in range(idx, max(-1, idx - 400), -1):
            if "TJS_BEGIN_NATIVE_" in lines[k]:
                begin_line = k
                break
        # 类名有两种来源，按优先级：
        #   1. 所在的 TJS_BEGIN_NATIVE_MEMBERS(<类名>) 块（成员写在类构造函数里）；
        #   2. 所在的 TVPCreateNativeClass_<类名>() 函数（成员用 _OUTER 形式注册到局部变量 cls）。
        cls = None
        for start, end, bcls in blocks:
            if start <= m.start() < end:
                cls = bcls
                break
        if cls is None:
            for k in range(idx, max(-1, idx - 3000), -1):
                mm = re.search(r"\bTVPCreateNativeClass_(\w+)\s*\(", lines[k])
                if mm:
                    cls = mm.group(1)
                    break
        if cls is None:
            cls = "(unknown)"
        members.append({
            "kind": kind, "name": name, "obj": obj, "cls": cls,
            "line": idx + 1, "begin_line": begin_line + 1 if begin_line is not None else None,
            "file": rel, "func": find_enclosing_function(lines, idx), "_lines": lines,
        })
    return members


def member_type(kind):
    if kind.endswith("CONSTRUCTOR"):
        return "constructor"
    if kind.endswith("PROP"):
        return "property"
    return "method"


def class_name_for(m, lines):
    """类的脚本可见名：由所在的 TJS_BEGIN_NATIVE_MEMBERS(<类名>) 块决定。"""
    return m["cls"]


def read_manual(cls, name):
    """读手册页面，返回 (类型行, 签名行)。页面不存在时返回 (None, None)。"""
    p = manual_page(cls, name)
    if p is None:
        return None, None
    import html as _html
    h = p.read_text(encoding="utf-8", errors="replace")

    def clean(s):
        return re.sub(r"\s+", " ", _html.unescape(re.sub(r"<[^>]+>", "", s))).strip()

    typ = sig = None
    # 类型行里带 <a> 链接（如「Layerクラスのプロパティ (読み書き可能)」），要取整个 <dd> 再去标签。
    m = re.search(r"タイプ\s*</dt>\s*<dd[^>]*>(.*?)</dd>", h, re.S)
    if m:
        typ = clean(m.group(1))
    # 签名：構文 之后的第一个 <dd>。参数各自包在 <span class="arg"> 里，去标签后要留在同一行。
    m = re.search(r"構文\s*</\w+>\s*<dd[^>]*>(.*?)</dd>", h, re.S)
    if m:
        sig = clean(m.group(1))
    if sig is None:
        t = re.sub(r"(?i)<br\s*/?>", "\n", h)
        t = _html.unescape(re.sub(r"<[^>]+>", "\n", t))
        ls = [x.strip() for x in t.split("\n") if x.strip()]
        for k, x in enumerate(ls):
            if x == "タイプ" and k + 1 < len(ls) and typ is None:
                typ = ls[k + 1]
            if x == "構文" and k + 1 < len(ls):
                sig = ls[k + 1]
    return typ, sig


def load_override(cls):
    p = OUT_DIR / "overrides" / f"{cls}.md"
    if not p.is_file():
        return None, {}
    text = p.read_text(encoding="utf-8")
    sections = {}
    parts = re.split(r"(?m)^## ", text)
    for part in parts[1:]:
        title, _, body = part.partition("\n")
        sections[title.strip()] = body.strip()
    return text, sections


OVERRIDE_STATUS_RE = re.compile(r"状态[:：]\s*(已实现|部分实现|未实现|已验证)")


def override_status(body):
    m = OVERRIDE_STATUS_RE.search(body or "")
    return m.group(1) if m else None


def implementation_body(m):
    """成员实现所在的源码行（从 BEGIN 行到 END 宏行）。"""
    ls = (ROOT / m["file"]).read_text(encoding="utf-8", errors="replace").split("\n")
    start = (m["begin_line"] or m["line"]) - 1
    end = m["line"] - 1
    return "\n".join(ls[start:end + 1])


def source_param_count(body):
    """实现里按位置读取到的最大参数下标 + 1；没有读取任何参数时返回 0。"""
    idx = [int(x) for x in re.findall(r"param\[(\d+)\]", body)]
    return (max(idx) + 1) if idx else 0


def manual_arg_count(sig):
    """手册签名里的参数个数（含带默认值的）。"""
    inner = sig[sig.find("(") + 1: sig.rfind(")")] if "(" in sig and sig.rstrip().endswith(")") else ""
    return len([p for p in inner.split(",") if p.strip()])


def render_class(cls, members):
    lines = [f"# {cls}", GENERATED_HEADER, ""]
    lines.append(f"- 源码：{', '.join(sorted({m['file'] for m in members}))}")
    lines.append("- 状态一栏默认“未验证”，只有 overrides 明确给出时才改变。")
    lines.append("")
    lines.append(f"共 {len(members)} 个成员："
                 f"方法 {sum(1 for m in members if member_type(m['kind']) == 'method')}，"
                 f"属性 {sum(1 for m in members if member_type(m['kind']) == 'property')}，"
                 f"构造函数 {sum(1 for m in members if member_type(m['kind']) == 'constructor')}。")
    lines.append("")
    _, osec = load_override(cls)
    order = {"constructor": 0, "method": 1, "property": 2}
    for m in sorted(members, key=lambda x: (order[member_type(x['kind'])], x['name'].lower())):
        typ = member_type(m['kind'])
        static = "STATIC" in m['kind']
        hidden = "HIDDEN" in m['kind']
        mtyp, sig = read_manual(cls, m['name'])
        obody = osec.get(m['name'])
        status = override_status(obody) or "未验证"
        typ_jp = typ and ("プロパティ" in typ)
        lines.append(f"## {cls}.{m['name']}" + ("（构造函数）" if typ == "constructor" else ""))
        lines.append("")
        lines.append(f"- 类型：{ {'method': '方法', 'property': '属性', 'constructor': '构造函数'}[typ] }"
                     + ("，static" if static else "") + ("，hidden" if hidden else ""))
        lines.append(f"- 源码：`{m['file']}:{m['line']}`"
                     + (f"（BEGIN 在 :{m['begin_line']}）" if m['begin_line'] else ""))
        guards = enclosing_guards(ROOT / m["file"], m["line"])
        if guards:
            lines.append("- 编译条件：" + "，位于 ".join(f"`{g}`" for g in guards)
                         + " 之内；条件不成立时这个成员不存在")
        lines.append(f"- 状态：{status}")
        # 属性页没有「構文」，只有说明读写权限的「タイプ」；只有方法和构造函数才有签名。
        page = manual_page(cls, m['name']) is not None
        if sig:
            lines.append(f"- 签名（手册）：`{sig}`")
            if typ == "method":
                n_src = source_param_count(implementation_body(m))
                n_man = manual_arg_count(sig)
                if n_src > n_man:
                    lines.append(f"- 源码还读取了第 {n_man + 1} 到第 {n_src} 个参数（手册的签名里没有）；"
                                 "是否可用未验证，用前先读源码")
        elif mtyp:
            lines.append(f"- 属性（手册）：{mtyp}")
        elif page:
            lines.append("- 签名：手册页面存在，但没有记载签名")
        else:
            lines.append("- 手册：未记载（krkr2 的实现见上方源码位置）")
        lines.append("- 与原版差异：" + ("见下方 overrides" if obody else "无记录"))
        lines.append("")
    # overrides 原样附加：有对应小节的只附在该类末尾一次，标题保留
    otext, sections = load_override(cls)
    if otext:
        lines.append("---")
        lines.append("")
        lines.append("## 人工补充（来自 overrides/%s.md，原样附加）" % cls)
        lines.append("")
        lines.append(otext.rstrip())
        lines.append("")
    return "\n".join(lines) + "\n"


def collect(only):
    classes = {}
    for d in SCAN_DIRS:
        for p in sorted((ROOT / d).rglob("*.cpp")):
            for m in scan_file(p):
                cls = class_name_for(m, m.pop("_lines"))
                if only and cls not in only:
                    continue
                classes.setdefault(cls, []).append(m)
    # 去重：同名同类型保留第一条
    for cls in classes:
        seen = set()
        uniq = []
        for m in classes[cls]:
            key = (m['name'], member_type(m['kind']))
            if key in seen:
                m['dup'] = True
                continue
            seen.add(key)
            uniq.append(m)
        classes[cls] = uniq
    return classes


def render_status(classes):
    """按类汇总成员状态。状态只来自 overrides；没有 overrides 的一律算“未验证”。"""
    keys = ["已实现", "部分实现", "未实现", "已验证", "未验证", "手册未记载"]
    tot = {k: 0 for k in keys}
    rows = []
    for cls in sorted(classes, key=str.lower):
        _, osec = load_override(cls)
        cnt = {k: 0 for k in keys}
        for m in classes[cls]:
            st = override_status(osec.get(m["name"])) or "未验证"
            cnt[st] += 1
            if manual_page(cls, m['name']) is None:
                cnt["手册未记载"] += 1
        for k in keys:
            tot[k] += cnt[k]
        rows.append((cls, len(classes[cls]), cnt))
    lines = ["# 内置类状态汇总", GENERATED_HEADER, "",
             "状态一栏的含义：", "",
             "- **已实现 / 已验证**：只在 `overrides/<类名>.md` 里写明时才出现，并且必须附证据。",
             "- **部分实现**：overrides 里写明，并说明哪一部分没有做。",
             "- **未实现**：overrides 里写明。",
             "- **未验证**：默认值。表示没有做过运行时验证，**不表示没有实现**。",
             "- **手册未记载**：在吉里吉里2 的手册里找不到这个成员的页面。这类成员的用法只能看源码。",
             "", "## 总数", "", "| 状态 | 成员数 |", "|---|---|"]
    for k in keys:
        lines.append(f"| {k} | {tot[k]} |")
    lines += ["", f"共 {len(classes)} 个类、{sum(len(v) for v in classes.values())} 个成员。", "",
              "## 按类", "",
              "| 类 | 成员数 | 已实现 | 部分实现 | 未实现 | 已验证 | 未验证 | 手册未记载 |",
              "|---|---|---|---|---|---|---|---|"]
    for cls, n, c in rows:
        lines.append(f"| [{cls}](classes/{cls}.md) | {n} | {c['已实现']} | {c['部分实现']} | {c['未实现']} | "
                     f"{c['已验证']} | {c['未验证']} | {c['手册未记载']} |")
    lines += ["", "## 怎么改变一个成员的状态", "",
              "1. 在 `overrides/<类名>.md` 里加一个小节，标题是 `## <成员名>`。",
              "2. 正文第一行写 `状态：已实现`、`部分实现`、`未实现` 或 `已验证`。",
              "3. 写明证据：测试路径、实测命令和输出，或源码位置。",
              "4. 重跑 `python tools/gen-api-docs.py`。",
              "",
              "不要直接改 `classes/` 下的文件，下次生成时会被覆盖。"]
    return "\n".join(lines) + "\n"


def main(argv=None):
    sys.path.insert(0, str(ROOT / "tools" / "game-smoke" / "core"))
    from console_io import ensure_utf8_console
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="只比较不写入")
    parser.add_argument("--only", nargs="*", default=None, help="只处理这些类")
    args = parser.parse_args(argv)
    # 签名来自本地缓存的手册。缓存不存在时如果继续，会把所有签名写成"未记载"，
    # --check 会因此误报 19 个类过期，不带 --check 时则会把已有签名全部抹掉。所以直接拒绝。
    if not MANUAL_DIR.is_dir():
        print(f"找不到手册缓存 {MANUAL_DIR.relative_to(ROOT).as_posix()}。"
              "先运行 python tools/fetch-docs.py 下载，再重新生成。", file=sys.stderr)
        return 3
    classes = collect(args.only)
    if not classes:
        print("没有扫描到任何原生成员，检查 SCAN_DIRS。", file=sys.stderr)
        return 2
    (OUT_DIR / "classes").mkdir(parents=True, exist_ok=True)
    (OUT_DIR / "overrides").mkdir(parents=True, exist_ok=True)
    changed = []
    index = ["# 类名索引", GENERATED_HEADER, "",
             "| 类 | 成员数 | 文件 |", "|---|---|---|"]
    for cls in sorted(classes, key=str.lower):
        body = render_class(cls, classes[cls])
        target = OUT_DIR / "classes" / f"{cls}.md"
        old = target.read_text(encoding="utf-8") if target.is_file() else None
        if old != body:
            changed.append(cls)
            if not args.check:
                target.write_text(body, encoding="utf-8", newline="\n")
        index.append(f"| {cls} | {len(classes[cls])} | [classes/{cls}.md](classes/{cls}.md) |")
    index.append("")
    index_body = "\n".join(index) + "\n"
    index_path = OUT_DIR / "index.md"
    old_index = index_path.read_text(encoding="utf-8") if index_path.is_file() else None
    if old_index != index_body:
        changed.append("index.md")
        if not args.check:
            index_path.write_text(index_body, encoding="utf-8", newline="\n")
    # status.md 只在全量生成时更新；--only 时它反映的不是全貌，避免写出误导的汇总
    if not args.only:
        status_body = render_status(classes)
        status_path = OUT_DIR / "status.md"
        old_status = status_path.read_text(encoding="utf-8") if status_path.is_file() else None
        if old_status != status_body:
            changed.append("status.md")
            if not args.check:
                status_path.write_text(status_body, encoding="utf-8", newline="\n")
    total = sum(len(v) for v in classes.values())
    print(f"{len(classes)} 个类，{total} 个成员；需要更新的文件 {len(changed)} 个"
          + ("：" + ", ".join(changed) if changed else ""))
    if args.check and changed:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
