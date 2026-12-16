# 标签与参数

KAG3 的标签清单以官方手册为准：`.docs-cache/krkr2doc/docs/kag3doc/contents/Tags.html`
（由 `python tools/fetch-docs.py` 下载）。本文件是索引，不复制手册的参数表。

## 怎么查一个标签

1. 在 `Tags.html` 里搜索 `name="<标签名>"`，对应 `<h1><a name="<标签名>" ...>` 处，
   下面有「属性 / 必須? / 値 / 説明」四列的参数表。
2. 想看它实际做什么，在 `krkrz/kag3` 的 `data/system/MainWindow.tjs` 里搜索「标签名 : function(elm)」，
   该文件缓存在 `.docs-cache/kag3/`。
3. 标签不存在时，KAG3 抛出 `タグ/マクロ "<标签名>" は存在しません`。

## 语法规则（已实测）

| 写法 | 含义 |
|---|---|
| `[tag attr=value]` | 一个标签。`[` 后直接跟标签名，属性之间用半角空格分隔 |
| `@tag attr=value` | 命令行。一整行只能写一个标签，与 `[...]` 等价 |
| `attr="a b"` | 值里有空格时必须加引号；没有空格时加不加引号都一样 |
| `attr=&f.x` | `&` 开头的值按 TJS 式求值，求值结果作为属性值 |
| `attr`（省略 `=值`） | 等同于 `attr=true` |
| `*label` / `*label|name` | 标签行。带 `|name` 的是可存档的标签 |
| `;` 开头的行 | 注释 |
| `cond=式` | 除结构标签外，所有标签都可加 `cond`；为假时该标签不执行 |

以上各条都有依据：手册 `Tags.html` 的「タグの概要」「コマンド行」「cond 属性」三节；
实测见本技能的验证记录（`[eval]`、`@eval`、带引号的值、`&` 求值都正常）。

## 由引擎直接处理的结构标签

下面这些标签不经过 `MainWindow.tjs` 的处理函数，由引擎的 `KAGParser` 直接处理。
依据：`cpp/core/script/kag/KAGParserEx.cpp:1624-1644` 的特殊标签表，以及 `:1155-1173` 的 `[iscript]` 扫描。

| 标签 | 作用 |
|---|---|
| `[if exp=...]` `[elsif]` `[else]` `[endif]` | 条件执行。`exp` 为必填 |
| `[ignore exp=...]` `[endignore]` | `if` 的反义：`exp` 为真时跳过中间的内容。`exp` 同样必填，省略会报语法错误 |
| `[macro name=...]` `[endmacro]` | 定义宏 |
| `[erasemacro name=...]` | 删除宏 |
| `[emb exp=...]` | 把 TJS 式的结果作为文本显示 |
| `[jump target=...]` `[call target=...]` `[return]` | 跳转、子程序调用与返回 |
| `[iscript]` ... `[endscript]` | 中间的内容作为 TJS 脚本执行 |

`macropop`、`pmacro`、`erasepmacro` 也在引擎的特殊标签表里，但手册没有记载，不要使用。

## 标签索引

共 159 个，按手册的分类分组。括号里是手册的一句话说明。

### 変数・TJS 操作

| 标签 | 说明 |
|---|---|
| `clearvar` | ゲーム変数の全消去 |
| `else` | if の中身が実行されなかったときに実行 |
| `elsif` | それまでの if の中身が実行されていなかったときに、条件付きで実行 |
| `emb` | 式評価結果の埋め込み |
| `endif` | 条件によりシナリオを実行(の終了 |
| `endignore` | 条件によりシナリオを無視(の終了 |
| `endscript` | TJS スクリプトの記述(の終了 |
| `eval` | 式の評価 |
| `if` | 条件によりシナリオを実行 |
| `ignore` | 条件によりシナリオを無視 |
| `input` | 文字列の入力 |
| `iscript` | TJS スクリプトの記述 |
| `trace` | コンソールへ値の出力 |
| `waittrig` | トリガを待つ |

### 栞・通過記録操作

| 标签 | 说明 |
|---|---|
| `copybookmark` | 栞のコピー |
| `disablestore` | 栞の機能の一時的な使用不可 |
| `erasebookmark` | 栞の消去 |
| `goback` | 前に戻る |
| `gotostart` | 最初に戻る |
| `load` | 栞の読み込み |
| `locksnapshot` | スナップショットのロック |
| `record` | 通過記録を行う |
| `save` | 栞の保存 |
| `startanchor` | 「最初に戻る」の有効・無効 |
| `store` | 栞機能の設定 |
| `tempload` | 栞のメモリ上からの読み込み |
| `tempsave` | 栞のメモリ上への保存 |
| `unlocksnapshot` | スナップショットのロックの解除 |

### 効果音・BGM・ビデオ操作

| 标签 | 说明 |
|---|---|
| `bgmopt` | BGM の設定 |
| `cancelvideoevent` | ピリオドイベントの解除 |
| `cancelvideosegloop` | ビデオのセグメントループ再生の解除 |
| `clearbgmlabel` | BGM のラベル通過処理の解除 |
| `clearbgmstop` | BGM の停止処理の解除 |
| `clearvideolayer` | ビデオレイヤ解除 |
| `fadebgm` | BGMのフェード |
| `fadeinbgm` | フェードインしながらのBGM再生開始 |
| `fadeinse` | 効果音のフェードイン再生 |
| `fadeoutbgm` | BGMのフェードアウト |
| `fadeoutse` | 効果音のフェードアウト |
| `fadepausebgm` | BGM 演奏のフェードアウトしながらの一時停止 |
| `fadese` | 効果音のフェード |
| `openvideo` | ビデオ/SWFの再生準備 |
| `pausebgm` | BGM 演奏の一時停止 |
| `pausevideo` | ビデオの一時停止 |
| `playbgm` | BGM の演奏 |
| `playse` | 効果音の再生 |
| `playvideo` | ビデオ/SWFの再生 |
| `preparevideo` | ビデオの再生準備 |
| `resumebgm` | BGM 演奏の再開 |
| `resumevideo` | ビデオ再生の再開 |
| `rewindvideo` | ビデオの巻き戻し |
| `seopt` | 効果音の設定 |
| `setbgmlabel` | BGM のラベル通過処理の登録 |
| `setbgmstop` | BGM の停止処理の登録 |
| `stopbgm` | BGM 演奏の停止 |
| `stopse` | 効果音再生の停止 |
| `stopvideo` | ビデオ/SWF再生の停止 |
| `video` | ビデオ/SWF表示領域の属性を指定 |
| `videoevent` | ピリオドイベントの発生 |
| `videolayer` | ビデオレイヤ設定 |
| `videosegloop` | ビデオのセグメントループ再生 |
| `wb` | BGM フェードの終了待ち |
| `wf` | 効果音フェードの終了待ち |
| `wl` | BGM 再生の終了待ち |
| `wp` | ビデオピリオドイベント待ち |
| `ws` | 効果音再生の終了待ち |
| `wv` | ビデオ再生の終了待ち |
| `xchgbgm` | BGM を入れ替える |

### システム操作

| 标签 | 说明 |
|---|---|
| `autowc` | 自動ウェイト |
| `clearsysvar` | システム変数の全消去 |
| `clickskip` | クリックスキップの設定 |
| `close` | ウィンドウを閉じる |
| `cursor` | マウスカーソルの変更 |
| `hidemessage` | メッセージを消す |
| `loadplugin` | プラグインの読み込み |
| `mappfont` | レンダリング済みフォントの割り当て |
| `nextskip` | 「次の選択肢まですすむ」の設定 |
| `quake` | 画面を揺らす |
| `rclick` | 右クリックの設定 |
| `resetwait` | ウェイトの初期化 |
| `s` | 停止する |
| `stopquake` | 画面揺らしの停止 |
| `title` | タイトル指定 |
| `wait` | ウェイトを入れる |
| `waitclick` | クリックを待つ |
| `wc` | 文字数分のウェイトを入れる |
| `wq` | 画面揺らしの終了待ち |

### フォーム操作

| 标签 | 说明 |
|---|---|
| `checkbox` | チェックボックスの作成 |
| `commit` | フォーム内容の確定 |
| `edit` | 単一行エディットの作成 |

### マクロ操作

| 标签 | 说明 |
|---|---|
| `endmacro` | マクロの記述(の終了 |
| `erasemacro` | マクロの消去 |
| `macro` | マクロの記述 |

### メッセージ操作

| 标签 | 说明 |
|---|---|
| `cancelautomode` | 「自動的に読み進む」の解除 |
| `cancelskip` | スキップの解除 |
| `ch` | 文字を表示する |
| `cm` | すべてのメッセージレイヤのクリア |
| `ct` | メッセージレイヤのリセット |
| `current` | 操作対象のメッセージレイヤの指定 |
| `deffont` | デフォルトの文字属性設定 |
| `defstyle` | デフォルトのスタイルの設定 |
| `delay` | 文字の表示速度の設定 |
| `endindent` | インデントの解除 |
| `endnowait` | 文字表示ノーウェイト(の終了 |
| `er` | メッセージレイヤの文字の消去 |
| `font` | 文字属性設定 |
| `glyph` | クリック待ち記号の指定 |
| `graph` | インライン画像表示 |
| `hch` | 縦中横を表示する |
| `indent` | インデントの設定 |
| `l` | 行末クリック待ち |
| `locate` | 文字表示位置の指定 |
| `locklink` | リンクのロック |
| `nowait` | 文字表示ノーウェイト |
| `p` | 改ページクリック待ち |
| `position` | メッセージレイヤの属性 |
| `r` | 改行する |
| `resetfont` | 文字属性をデフォルトに戻す |
| `resetstyle` | スタイルをデフォルトに戻す |
| `ruby` | ルビ指定 |
| `style` | スタイルの設定 |
| `unlocklink` | リンクのロックの解除 |

### メッセージ履歴操作

| 标签 | 说明 |
|---|---|
| `endhact` | メッセージ履歴アクションの終了 |
| `hact` | メッセージ履歴アクション |
| `history` | メッセージ履歴の設定 |
| `hr` | メッセージ履歴の改行/改ページ |
| `showhistory` | メッセージ履歴の表示 |

### ラベル・ジャンプ操作

| 标签 | 说明 |
|---|---|
| `button` | グラフィカルボタン |
| `call` | サブルーチンの呼び出し |
| `cclick` | クリック待ち解除 |
| `click` | クリック待ちジャンプ |
| `ctimeout` | タイムアウト待ち解除 |
| `cwheel` | ホイール待ち解除 |
| `endlink` | ハイパーリンク(の終了 |
| `jump` | シナリオのジャンプ |
| `link` | ハイパーリンク |
| `return` | サブルーチンから戻る |
| `timeout` | タイムアウト待ちジャンプ |
| `wheel` | ホイール待ちジャンプ |

### レイヤ操作

| 标签 | 说明 |
|---|---|
| `animstart` | アニメーションの開始 |
| `animstop` | アニメーションの停止 |
| `backlay` | レイヤ情報の表ページから裏ページへのコピー |
| `copylay` | レイヤ情報のコピー |
| `freeimage` | レイヤ画像の解放 |
| `image` | 画像の読み込み |
| `laycount` | レイヤの数の変更 |
| `layopt` | レイヤの属性 |
| `mapaction` | クリッカブルマップ用領域アクション定義ファイルの指定 |
| `mapdisable` | クリッカブルマップの無効化 |
| `mapimage` | クリッカブルマップ用領域画像の指定 |
| `move` | レイヤの自動移動 |
| `pimage` | 画像の部分追加読み込み |
| `ptext` | レイヤへの文字描画 |
| `stopmove` | レイヤの自動移動の停止 |
| `stoptrans` | レイヤのトランジションの停止 |
| `trans` | レイヤのトランジション |
| `wa` | アニメーションの停止待ち |
| `wm` | 自動移動の終了待ち |
| `wt` | トランジションの終了待ち |

## 宏

依据：手册 `Macro.html`；实测宏的单行与多行写法、`mp`、`%` 展开、`|` 默认值、`*` 透传都可用。

```
[macro name=MyTag][font color=%color|0xff0000]文字[resetfont][endmacro]
[MyTag color=0x00ff00]
```

- `%属性名` 在宏展开时被替换成调用时传入的属性值；`%属性名|默认值` 在未传入时使用默认值。
- 属性值写成 `*` 时，把调用时的全部属性原样传给该标签，例如 `[trans *][wt]`。
- 宏体内用 `mp` 读取传入的属性：`mp.name`。未传入的属性读出来是 `void`，`typeof mp.missing` 得到 `"undefined"`。
- 属性名只能用小写半角英文字母，大写不能正常工作（手册 `Macro.html` 的 Note）。
- 宏可以嵌套，但不能在宏里引用它自己。
- 宏内不能出现标签行（`*label`）。实测写了会报错，脚本停在该宏定义处；判定位置在 `cpp/core/script/kag/KAGParserEx.cpp:1123-1124`。
