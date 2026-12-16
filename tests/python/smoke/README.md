# tests/python/smoke

`tests/smoke` 与 `tools/trace` 各脚本的 Python 单元测试。测试与被测脚本分开放：这里只放 `test_*.py`，
被测模块仍在 `tests/smoke/{core,repros,drivers}/` 与 `tools/trace/`。

## 运行

```sh
python -m unittest discover -s tests/python/smoke -p "test_*.py" -v
```

ctest 与 CI 用同一命令：`headless-tests.yml` 跑全量；`tests.yml` 的 Windows job 只跑
`test_sdl_windows_repro.py`；`windowex-lifetime-runtime`、`launch_cli_smoke`、
`runtime_asset_sync`、`headless-client-unit` 四项在 ctest 里直接指向本目录的单个文件。

## 约定

- 每个文件头部有 `Path bootstrap`：把 `tests/smoke/{core,repros,drivers/win32,drivers/x11}`
  和（用到时）`tools/trace` 加进 `sys.path`，因此可以直接 `import text_repro` /
  `import window_parity`。新增测试照抄该段，不要把路径写死。
- 单元测试不启动引擎：需要真实引擎的用例在 `tests/smoke/repros/` 里，由 ctest 或 CI 调用。
- 只有能判定"证据是否成立/报告是否可被伪造"的检查才放在这里，避免与场景探针重复。
