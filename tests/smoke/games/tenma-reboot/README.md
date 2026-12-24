# tenma-reboot（天使☆騒々 RE-BOOT!）

只放数据，不放游戏文件、截图或对白：`manifest.json` 是 `data.xp3` 的 SHA-256；
`steps.json` 从启动告知页推进到标题、正篇开头，再走真实 SAVE 界面存到 `0001-01`。

```sh
python tests/smoke/core/run_game.py tenma-reboot --source games-local/天使骚骚 \
    --engine out/windows/debug/bin/krkr2/krkr2.exe --fresh
```

脚本是编译过的 `.ks.scn`，所以 `text` / `expect_position` 只到入口脚本
（`custom.ks:88` → `title.ks:35` → `start.ks:32`），画面推进靠截图观察：
`opening-scene` 是进入房间后的第一段对话，`save-confirm` 是存档确认框，
`saved-slot` 是保存后的存读档列表（应显示缩略图、日期与标题）。

检查点：最后两个 `eval` 断言 `data_0001_01.jpg` 存在且 `Scripts.loadDataPack`
能读取它（该文件是 JPEG 缩略图 + `KBAD100` 存档数据）。本组步骤覆盖
PackinOne 存档接口与存读档界面；不覆盖音频、视频或完整剧情。
窗口 FPS 叠加层另跑：
`python tests/smoke/core/run_steps.py tenma-reboot --engine <krkr2> --game-root <copy> --allow-savedata --windowed --engine-arg=--show-fps`。
