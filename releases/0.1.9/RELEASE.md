# Tamago for Windows 0.1.9

補助平面の漢字・異体字セレクタ・絵文字などを含む単語の登録と変換に対応しました。通常の登録画面へ元のUnicode文字列を入力すれば、登録用コピーだけをTUE1表記へ変換し、候補・変換中本文・確定結果はUnicodeで扱います。

直接jserver登録とWnnSync経由の両方で同じ保存表記を使います。WnnSync adapterには保存表記であることを明示し、二重エスケープを防ぎます。元の選択範囲と登録画面は書き換えません。

Emacsでも同じ辞書を使う場合は、[tamago-unicode-escape](https://github.com/realskk/tamago-unicode-escape) との併用を推奨します。対応していないクライアントでは保存表記がそのまま表示されます。

## 更新方法と制限

`TamagoForWindows-Setup-0.1.9.exe` をダウンロードして実行してください。開いている設定・単語登録画面を先に閉じ、更新後は対象アプリを開き直してください。既存の接続・辞書・学習・キー・登録方法設定は維持します。

- jserver・辞書は同梱しません。インストーラーはコード署名していません。
- 表記が対象です。読み・品詞・FreeWnnのプロトコルや辞書形式をUnicode化しません。
- 元表記は128コードポイント以内、エスケープ後も既存の128文字以内です。上限超過は登録前に停止します。
- Windowsは常にUnicodeで表示し、端末用のエスケープ表示モードは設けません。IVSの字形はフォントと入力先アプリに依存します。
- タスクバーの「日本」表示は引き続き保留しています。

[Unicode文字の登録・互換性](https://github.com/realskk/tamago-for-windows/blob/main/docs/UNICODE.md)

## 配布物

- `TamagoForWindows-Setup-0.1.9.exe`：Windows 10/11 x64、32bit・64bitアプリ対応。
- `TamagoForWindows-Sources-0.1.9.zip`：依存ソースとライセンスを含む対応ソース。
- `SHA256SUMS.txt`：上記ファイルのSHA256。

## 検証

- x64：47件成功、対話TSF 1件skip。x86：43件成功、対話TSF 1件skip。
- Emacs基準のcodec 68ケースを両bit数で照合し、13,104文字すべてのEUC対応・バイト列も照合。
- 専用jserver・試験用UDで、Windows登録→Emacs変換・確定を5例、Emacs登録→Windows変換・確定を1例確認。保存・再起動後の保持・重複登録時の非書込も確認。
- Unicodeの選択範囲受渡し、登録画面の元表記保持、候補・UTF-16位置・確定・取消しを検査。
- 模擬TSFの実Service確定経路で元の候補番号による学習要求を確認。WnnSync adapterのRPC・送信記録へ同じ保存表記を渡し、二重エスケープしないことを検査。

本番辞書・認証・同期記録を試験に使っていません。普段使うアプリでの字形表示や実操作は、更新後に確認してください。
