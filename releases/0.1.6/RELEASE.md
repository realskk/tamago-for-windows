# Tamago for Windows 0.1.6

jserverを使い、EmacsのTamagoに近い操作で日本語入力するWindows用IMEです。
Windows 10/11 x64向けに、32bit・64bitアプリ用のIMEを同時に導入します。

## 配布ファイル

- `TamagoForWindows-Setup-0.1.6.exe`：Windows用インストーラー。
- `TamagoForWindows-Sources-0.1.6.zip`：本体・依存ソース・ライセンス・ビルド手順を含む対応ソース。
- `SHA256SUMS.txt`：上記ファイルのSHA256。

[ダウンロード](https://github.com/realskk/tamago-for-windows/releases/tag/v0.1.6) / [ソース](https://github.com/realskk/tamago-for-windows) / [導入・設定の説明](https://www.sakaki.works/doku/doku.php?id=tamagoforwin)

jserver・辞書・WSLは同梱しません。インストーラーはコード署名していません。
標準のud単語登録にはUbuntu-24.04のWSLと、既存のwnn-syncを読み込んで起動済みのEmacsが必要です。通常の変換・学習にはEmacsは不要です。詳細は `docs/WORD-REGISTRATION.md` を参照してください。

## 0.1.6の変更と既知事項

卵とWを組み合わせた製品アイコンをIME選択・設定画面・単語登録画面・Setupへ追加しました。既存利用者の設定と学習設定は維持します。

一部のWindows環境ではタスクバーの入力方式表示が「日本」のまま残ります。方式選択画面には卵アイコンが表示されます。次の通常の再起動まで調査を保留しており、修正済みとは扱いません。「あ／A」の入力モード表示は変更していません。

## 整理後の検証

- 公開用ソースの独立配置でWindows x64：46件成功、対話TSF 1件skip。
- 同x86：42件成功、対話TSF 1件skip。
- Pythonの単語移動規則：5テスト成功。
- 対応ソースZIPの全540ファイルをSHA256一覧と照合。
- 公開用の案内・対応ソースを同梱したSetupを作成。模擬導入・更新・削除・復旧の試験に成功。
- Inno SetupのSandboxで実ファイルの配置・ハッシュ照合・削除も成功。実COMは不変。
- 実環境の製品更新と、再起動後のタスクバー表示は未確認。
