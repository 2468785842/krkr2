Title: layerExDraw plugin
Author: わたなべごう

●これはなに？

Layer クラスに描画機能拡張を行うプラグインです。

※LayreExText は本プラグインに統合されました

描画バックエンドは Blend2D（全プラットフォーム共通）です。
スクリプト側の API 名（GdiPlus.*）と引数の意味は GDI+ 版との互換を保っています。

 == 特徴 ==

・アウトラインベースの描画が可能

　複数の PATH/FILL を組み合わせて様々なプリミティブを描画することができます

・テキスト描画にプライベートフォントセットが利用できる

　アーカイブ中にあるフォントファイルを
  直接指定してフォント生成させることができます

●使い方

manual.tjs 参照

●GDI+ 版との既知の差異

・Pen の alignment / compoundArray / dashCap は未対応（Blend2D に対応機能がない）

・HatchStyle は全 53 種を個別のパターンで近似。GDI+ の固定ピクセルパターンとは
  一致しない

・record の saveRecord/loadRecord はベクタ(EMF)ではなくラスタ画像として保存・読込

・drawImage で記録済みベクタ画像を描く場合、記録の再現は近似

●ライセンス

このプラグインのライセンスは吉里吉里本体に準拠してください。
