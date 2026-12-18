# 実装の概要

- `src/experimental/service.cpp`：TSFの入力処理、読みと変換状態、候補ポップアップ。
- `src/experimental/backend.c`：FreeWnnクライアントを使ったjserver通信、辞書準備、変換・学習。
- `src/broker.cpp`：通常権限の通信窓口。AppContainer等の入力元からの要求を仲介する。
- `src/settings.cpp`：利用者ごとの接続、辞書一覧、句読点、学習、キー設定。
- `src/word_register.cpp` と `scripts/registration-bridge/`：単語登録UI、jserver直接登録と既存Emacs登録経路の切替。
- `src/experimental/registration_settings.h`：`registration.conf` の読込と検証。開いた登録画面ごとに経路を固定する。
- `experiments/libwnn/`：固定版FreeWnnクライアントのWindows移植差分と試験。
- `experiments/word-motion/`：Emacsの規則を参考にした、別プロセスの単語移動計算。
- `installer/`：両bit数の登録、版別配置、更新・削除、既存設定の保持。

歴史的な理由からソース・バイナリ・設定キーの一部には `wnn`、`experimental` という名前が残っています。製品名はTamago for Windowsです。公開用ソースの整理では、これらの内部名や既存利用者の設定先を変更していません。

開発用のSSH接続、端末専用の配布ランチャー、調査結果、辞書・頻度の実データは、この公開用リポジトリへ持ち込みません。

## Unicode保存表記

`unicode_escape.h` がTUE1のencode/decodeを行います。登録UIからworkerへの入力は元のUnicode、workerから直接登録またはWnnSync adapterへの出力は保存表記です。WnnSync request schema 2の `surface_format=tue1-storage` はこの境界を明示します。adapterは通常のUnicode登録入口を再度呼ばず、既存のロック・記録・保存・送信経路へ保存表記を渡します。

`session::Snapshot` は元の候補とIDを保持し、`make_view` は保存表記の同一性に基づく従来の整理の後で表示用コピーだけをdecodeします。ModelはUnicodeの表示・カーソル位置を扱い、確定と描画で同じ文字列を使います。選択・伸縮・学習要求はViewのslotsから元の候補番号へ戻し、表示文字列で再検索しません。変換結果を読みとして再送しません。
