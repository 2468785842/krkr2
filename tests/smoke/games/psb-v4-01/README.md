# PSB v4 标题与正文推进

`python tests/smoke/core/run_game.py psb-v4-01 --source <GAME_ROOT>`

启动后经片头进入标题，点击开始，分四组点击消息区。位置断言覆盖标题和正文入口。
另查报告中的 `eval` 值与截图，标题背景中心的遮罩应为 255，正文游标应逐组增加。
`start.ks` 停在播放标签期间，外层行号不会随对白变化。
