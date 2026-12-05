# tools/psbfile

Role: PSB 合成夹具生成与 PSBFile TJS 接口冒烟。
Lifecycle: 长期；随 PSBFile 的 TJS 接口与格式边界维护。
Platform: 需显示服务的桌面，引擎以窗口模式启动。
Needs: 构建出的 `krkr2`（内建 `psbfile`、`layerExDraw`）；`--generate` 只需 Python 3.11+。

```sh
python3 tools/psbfile/smoke.py --engine <krkr2>            # 生成夹具 → 跑引擎 → 断言
python3 tools/psbfile/smoke.py --generate out/psb-fixtures # 只写自制夹具，不启动引擎
```

只生成自制数据，不需要游戏或第三方 DLL；通过判据是输出含 `PSBFILE_SMOKE_OK` 且退出 0。
接口与格式边界见 [PSBFile](../../docs/subsystems/psbfile.md)。
