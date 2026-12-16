# 配布と更新の運用

利用者の更新は **GitHub ReleasesからSetup.exeをダウンロードして実行する方式** に統一します。開発端末からインストールスクリプトを実行する作業は、通常の利用者向け更新手順には含めません。

ソースの正本は `https://github.com/realskk/tamago-for-windows`、通常の更新先は `https://github.com/realskk/tamago-for-windows/releases/latest` です。

## リリース作成

1. 対象の変更をコミットし、x64・x86のビルドと必要なテストを実行する。
2. `installer/tamago.iss` と `scripts/windows/build-installer.ps1` の版を合わせる。
3. 対応する完全ソースZIPを生成し、両bit数のパッケージ一覧を生成してSetupを作る。手順は [BUILDING.md](../BUILDING.md) を参照。
4. 模擬配布テストと、通常のIME登録を行わないSandboxのファイル配置・ハッシュ照合・削除を確認する。
5. `releases/<版>/assets.json` に実ファイルのSHA256と検証範囲を記録し、対象コミットへ `v<版>` タグを付ける。
6. GitHub Releaseをdraftで作成し、**Setup.exe・完全ソースZIP・SHA256SUMS.txtの3点**を添付する。GitHubのソース自動生成ZIPだけで済ませない。
7. 添付物を再ダウンロードして一致を確認し、Releaseを公開する。公開後も匿名ダウンロードとSHA256を確認する。
8. README、DokuWikiの導入説明、公開状態の記録を更新する。

一度公開した版のバイナリは差し替えず、修正は次の版として公開します。利用者の端末にインストールされたことと、配布ファイルの検証成功は区別して記録します。

## 利用者への案内

GitHub ReleasesのURLとSetup.exeの名前を案内します。更新前に設定・単語登録画面を閉じ、更新後に対象アプリを開き直してもらいます。既存設定の保持と、新機能の既定値・移行時の扱いも説明します。
