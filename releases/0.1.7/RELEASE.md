# Tamago for Windows 0.1.7

udへの単語登録を「設定したjserverへ直接登録」「WnnSync経由」から選べるようにしました。

## 更新方法

`TamagoForWindows-Setup-0.1.7.exe` をダウンロードし、実行してください。既存の接続・辞書・学習・キー設定を維持します。開いている設定・単語登録画面は先に閉じてください。更新後は対象アプリを開き直してください。

設定画面の「単語登録の方法…」で登録経路を選んで保存できます。直接登録にはEmacs・WSL・WnnSyncは不要です。

- GUIでの初回設定は直接登録を初期値にします。
- 既存環境ではWnnSync経由を維持します。直接登録に変える場合は明示的に選択してください。
- `registration.conf` の `word_registration=local`／`wnn-sync` で切り替えます。
- WnnSync失敗時に直接登録へ自動で切り替えません。
- 設定変更は次に開く単語登録画面から反映します。

## 配布物

- `TamagoForWindows-Setup-0.1.7.exe`：Windows 10/11 x64用。32bit・64bitアプリに対応。
- `TamagoForWindows-Sources-0.1.7.zip`：依存ソース・ライセンス・再ビルド手順を含む対応ソース。
- `SHA256SUMS.txt`：上記ファイルのSHA256。

jserver・辞書は同梱しません。コード署名はしていません。
タスクバーの方式表示が「日本」のまま残る既知の現象は、今回の修正対象に含めていません。

[導入・設定](https://www.sakaki.works/doku/doku.php?id=tamagoforwin) / [GitHub](https://github.com/realskk/tamago-for-windows)

## 検証

- x64：46件成功、対話TSF 1件skip。
- x86：42件成功、対話TSF 1件skip。
- 設定画面の初期値・保存・取消、既存環境のWnnSync維持、接続設定変更時の経路保持を確認。
- 不正な設定、競合編集、保存失敗時に別経路へ切り替えないことを確認。
- 独立した試験用jserver／udで直接登録・保存・再起動後の保持・重複登録時の非書込を確認。
- 実際の利用者環境での新しい設定画面と登録操作は、インストール後に確認してください。
