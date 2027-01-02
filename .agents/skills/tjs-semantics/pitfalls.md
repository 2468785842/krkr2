# 已知坑

记录容易被按 JavaScript 习惯写错、或排查时容易误判的地方。每条都有证据，新的坑按同样格式追加在末尾。

发现日期取第一次确认的日期。

### `AfterStartup.tjs` 里的异常不会让进程失败

- 错误做法：在 `AfterStartup.tjs` 里写探针脚本，看到进程正常退出就以为脚本执行完了。
- 正确行为：`AfterStartup.tjs` 的异常会被引擎吞掉，进程照常退出。脚本中途抛异常时，后面的语句都不会执行，也没有结果输出。
- 排查方法：看日志里的 `An exception occurred at afterstartup.tjs(<行号>)`；每个用例单独包在 `try/catch` 里，并给每条输出加可检索的前缀。
- 证据：`docs/engine-concepts.md`「启动链路」一节写明 `AfterStartup.tjs` 的异常被吞掉；实测见下条。
- 发现日期：2026-12-13

### 用 PowerShell 生成 TJS 探针时，`$` 和反斜杠会被改写

- 错误做法：用双引号 here-string（`@"..."@`）写 TJS 脚本。`#$41` 里的 `$41` 被当成 PowerShell 变量展开成空，`7 \ 2` 里的反斜杠也需要转义。
- 正确行为：用单引号 here-string（`@'...'@`），它不做变量展开。
- 排查方法：生成后先把脚本读回来，确认含 `$`、`\`、`"` 的行与预期一致，再运行。
- 证据：本次生成探针时，`#$41` 被改写成 `#`，引擎报 `Syntax error at afterstartup.tjs(28)`。
- 发现日期：2026-12-13

### `$41` 不是 `"A"`

- 错误做法：把 `$41` 当成"十六进制 0x41 对应的字符"。
- 正确行为：`$` 接收的是**十进制**整数。`$41` 是字符编码为 41 的字符，即 `")"`。要得到 `"A"` 应写 `$65`，或者 `#'A'` 取它的编码。
- 证据：手册 `expr_and_op.html`「$ 演算子」；实测 `$41` → `")"`，`$65` → `"A"`，`#'A'` → 65。
- 发现日期：2026-12-13

### 把字符串方法当值读取会抛异常

- 错误做法：写 `var f = 'abc'.charAt;`，或者 `typeof 'abc'.charAt`，想先判断方法是否存在。
- 正确行为：字符串的方法只有直接调用时才存在。读取方法本身会抛 `Member "charAt" does not exist`。
- 排查方法：需要判断字符串的某个能力时，直接调用它，并包在 `try/catch` 里。
- 证据：`cpp/core/tjs2/tjsInterCodeExec.cpp` 的 `GetStringProperty` 只识别 `length` 和数字下标，其余抛错；方法表在 `ProcessStringFunction`。实测 `'abcdef'.charAt(3)` → `"d"`，`return 'abc'.charAt;` 抛异常。
- 发现日期：2026-12-13

### 引用块级变量或已删除的变量会抛异常

- 错误做法：离开 `{}` 以后还引用块内 `var` 声明的变量，或者 `delete` 以后还引用它，并以为会得到 `void`。
- 正确行为：两种情况都抛 `Member "<名字>" does not exist`。只有**对象的成员**不存在时才得到 `void`。
- 证据：手册 `variable.html`「変数のスコープ」；实测：块内 `var r = 7` 不影响块外的 `r`，块外引用块内变量抛 `Member "inner" does not exist`；`delete x` 之后再读 `x` 抛 `Member "x" does not exist`。
- 发现日期：2026-12-13

### 脚本完全没有输出时，先怀疑编译期失败

- 错误做法：脚本一行输出都没有，却以为引擎没有执行 `AfterStartup.tjs`，或者去查目录结构和编码。
- 正确行为：常量表达式在编译时就会被计算。如果其中一步失败（例如直接写 `+null`、`(int)null`），整个脚本都不执行，连 `try` 之前的语句也不会运行，`try/catch` 包不住。
- 排查方法：看日志里是否有 `An exception occurred at afterstartup.tjs(...)` 和紧随其后的反汇编转储。把可疑的常量表达式改成先赋给变量再用，如果能正常执行并抛出同样的异常信息，就说明是编译期失败。
- 证据：一元 `+` 作用在常量节点上时直接调用 `val.tonumber()`，见 `cpp/core/tjs2/tjsInterCodeGen.cpp:3843-3846`，原版相同逻辑在 `external/krkrz/tjs2/tjsInterCodeGen.cpp:3726-3731`；`AfterStartup.tjs` 在 `cpp/core/script/ScriptMgnIntf.cpp:982-987` 里由一个吞掉所有异常的 `try/catch` 执行。实测 `var n = null; +n` 能被捕获，`+null` 让脚本不执行。
- 发现日期：2026-12-13

### 二分排查脚本时要确认输出确实来自被测语句

- 错误做法：脚本中途失败后，把失败前一条语句的输出当成了被测语句的结果。
- 正确行为：判断一条语句是否通过，要看它**自己**的输出，以及脚本末尾的完成标记。只看"有没有输出"会得出错误结论。
- 证据：本次排查时，`%[a:1]` 曾被误判为语法错误，原因是输出来自它前面的语句；单独运行后确认它合法。
- 发现日期：2026-12-13

### 实例方法里新建同类对象时，裸类名可能指向构造方法

- 在 `MenuEntry.onClick` 里写 `new MenuEntry(...)` 会先解析到实例上的同名构造方法。
  全局声明的类可写成 `new global.MenuEntry(...)`，显式取得类对象。
- 证据：`tests/smoke/repros/fixtures/menu-item/startup.tjs`。Windows Debug 的 TJS2
  事件日志在 `new` 指令上报 `Not a function or invalid method/property type`，
  寄存器显示 `(function) MenuEntry.MenuEntry`。限定为全局类后，启动器通道能取得
  模态窗口的菜单并成功调用返回项。
- 发现日期：2026-12-31

### 启动脚本执行期间请求退出不会终止游戏

- 在 `startup.tjs` 最后直接调用 `System.exit()` 或 `System.terminate()` 时，启动尚未结束。
  带窗口探针可用一次性 Timer 等到脚本返回后再请求退出，或在命令行限定帧数。
- 证据见 `cpp/core/system/SystemIntf.cpp` 的两处 `TVPStartupSuccess` 判断和
  `cpp/core/script/ScriptMgnIntf.cpp` 中启动文件执行后的赋值。Windows 的
  `tests/unit/data/dialog_host/startup.tjs` 在对话框关闭后直接退出曾等待超时，
  改用 Timer 后保存和取消路径均正常退出。此结论限本仓库宿主。
- 发现日期：2027-01-02
