# Tamago for Windows

<img src="assets/icon/tamago-egg-w-v1.png" alt="Tamago for Windows の卵とWのアイコン" width="160" height="160">

**jserverを使い、EmacsのTamagoに近い操作で日本語を入力するWindows用IMEです。**

WindowsのTSFに対応し、32bit・64bitアプリでかな入力、漢字変換、文節の伸縮、候補選択、学習を利用できます。変換中の操作はTamagoを参考にしています。Tamagoのすべての機能や各アプリの編集操作を再現するものではありません。

## 導入

配布するインストーラーは `TamagoForWindows-Setup-0.1.9.exe` です。
[0.1.9のダウンロード（インストーラー・対応ソース・SHA256）](https://github.com/realskk/tamago-for-windows/releases/tag/v0.1.9)

詳しい導入説明は [DokuWikiの記事](https://www.sakaki.works/doku/doku.php?id=tamagoforwin) にも掲載しています。

1. 接続先のjserverと日本語辞書を準備します。本製品にはサーバー・辞書・WSLを同梱していません。
2. Setupを実行し、Windowsの管理者確認に応答します。
3. スタートメニューから「Tamago for Windows の設定」を開き、接続先・辞書ルート・Wnn利用者名・辞書一覧TSVを設定します。
4. 「設定を検査」「接続・辞書を保存」「このユーザーでIMEを有効化」を実行します。
5. Win+SpaceでTamago for Windowsを選び、半角/全角または `C-\` で日本語入力を有効にします。

Windows 10/11 x64向けです。主な実機確認はWindows 11で行っています。ARM64は未対応です。既存アプリには更新前のDLLが残る場合があるため、更新後にそのアプリを開き直してください。インストーラーはコード署名していません。

詳しくは [導入・設定](docs/CONFIGURATION.md)、[キー操作](docs/KEYS.md)、[単語登録](docs/WORD-REGISTRATION.md) を参照してください。

## 入力例

`nihongo` →「にほんご」→ Space →「日本語」。再度Spaceで候補一覧を開きます。
候補一覧が開いているときのEnter／`C-m`は候補の選択と一覧の終了です。その後、もう一度Enter／`C-m`で入力全体を確定します。

`C-i`／`C-o`で文節を縮める／伸ばす、`C-n`／`C-p`で候補を次／前へ、`M-f`／`M-b`で変換中の文節間を移動できます。`M-`はAltを表します。読み入力中の `M-k` はカタカナ化です。

## Unicode文字の登録と変換

補助平面の漢字や異体字セレクタを含む語も、通常の単語登録画面から登録できます。辞書には共通のTUE1表記で保存し、候補・変換中本文・確定結果はUnicodeへ戻します。Emacsと辞書を共有する場合は [tamago-unicode-escape](https://github.com/realskk/tamago-unicode-escape) との併用を推奨します。使い方・文字数制限・互換性は [Unicode文字の説明](docs/UNICODE.md) を参照してください。

## 構成と制約

- IME本体はC++／TSF、jserverとの通信にはWindows向けに移植したFreeWnnのクライアントライブラリを使います。
- 設定は利用者ごとの `%APPDATA%\wnn-win-ime\` に保存します。辞書一覧TSVを実行時に読み、辞書一覧をビルドに固定しません。設定用Elispの実行環境は不要です。
- バージョンは設定画面のタイトルと右上で確認できます。
- 学習は設定画面で有効にできます。新規設定では無効です。有効にすると確定結果に応じてjserver側の頻度を更新・保存します。
- **udへの登録は「設定したjserverへ直接登録」「WnnSync経由」から選べます。** 直接登録にはEmacsやWSLは不要です。WnnSync経由の場合は、既存のUbuntu-24.04／Emacs／wnn-sync環境が必要です。設定画面の「単語登録の方法…」から変更できます。詳細は単語登録の説明を確認してください。
- Chrome／Slack、Thunderbird、Windows Terminal、WhatsApp、スタート検索などで実入力を確認しています。すべてのアプリ・Windows構成での動作を保証するものではありません。
- 卵アイコンは入力方式の選択画面等で表示されます。一部環境ではタスクバーの方式名表示が「日本」のまま残ることがあります。入力モード表示「あ／A」は別の表示です。

## ソースからビルドする

[BUILDING.md](BUILDING.md) にWindows上でのビルド、テスト、インストーラー作成の手順を記載しています。元の開発端末やSSH接続は不要です。

## ライセンス

IME本体・バックエンド・設定・登録画面の新規コードは **LGPL-2.1-or-later** です。
別プロセスの単語移動計算プログラムは **GPL-3.0-or-later** です。依存ソースの権利表示と条件は [THIRD-PARTY.org](THIRD-PARTY.org)、[LICENSE](LICENSE)、`experiments/word-motion/COPYING.txt` を参照してください。

このプロジェクトはTamagoおよびWnnの開発元による公式Windows版ではありません。
