# tslm（天神乱漫）

只放数据，不放游戏文件、截图或对白：

- `manifest.json`：识别版本用的归档哈希（`data.xp3`）与预期引擎/分辨率。
- `steps.json`：输入序列与检查点；坐标相对窗口（0–1），检查点用区域哈希。

运行：

```sh
export KRKR_GAMES_DIR=/path/to/games      # 该目录下有 tslm/
python tools/game-smoke/core/run_steps.py tslm
```

行为：

- 游戏目录不存在，或 `data.xp3` 的 SHA256 与 manifest 不符时，打印 `skipped` 并以 0 退出；
  换版本不算失败。
- `checkpoint.hash` 为 `null` 时只记录当前区域哈希、不做断言；首次本机跑通后把值填回去。
- 截图为无头合成帧（BMP），不含窗口边框；它不是窗口截图证据。

已验证的能力与限制见 [游戏验证范围](../../../../docs/reference/game-compatibility.md)。
