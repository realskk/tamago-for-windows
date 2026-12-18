# ソースからのビルド

## 必要なツール

Windows x64上で、MSVCのC/C++コンパイラー、Windows SDK、CMake（3.20以上）、Ninja、Git、Python 3を用意します。Visual Studioの「C++によるデスクトップ開発」または同等のBuild Toolsが使えます。Visual Studio付属のDeveloper PowerShellを使ってください。

Windows用TSFのDLLを作るため、Linux／FreeBSD／WSLだけでは本体をビルドできません。Pythonの単語移動規則テストはそれらの環境でも実行できます。

以下のPowerShell例はリポジトリのルートで実行します。一時ファイルは利用者の `tmp\codex\` 以下へ置きます。x64とx86は、共有する依存ソースのヘッダーを変更するため並行ビルドしないでください。

## FreeWnnクライアントソースの準備

固定版はFreeWnn 1.1.1-a021です。配布元とハッシュは `experiments/libwnn/upstream.json` に記録しています。

```powershell
$work = Join-Path $env:USERPROFILE 'tmp\codex\tamago-build'
New-Item -ItemType Directory -Force -Path $work | Out-Null
$archive = Join-Path $work 'FreeWnn-1.1.1-a021.tar.bz2'
curl.exe --fail --location 'https://ftp.iij.ad.jp/pub/sourceforge.jp/freewnn/17724/FreeWnn-1.1.1-a021.tar.bz2' --output $archive
if ($LASTEXITCODE) { throw 'FreeWnn download failed.' }
$freewnn = Join-Path $work 'freewnn'
python.exe experiments/libwnn/prepare.py $archive $freewnn
if ($LASTEXITCODE) { throw 'FreeWnn preparation failed.' }
```

`prepare.py` は元アーカイブのSHA256を照合し、クライアントに必要なソースだけを展開して `windows.patch` を適用します。出力先は新しいディレクトリを指定してください。辞書やサーバー本体は展開しません。

libIME2は初回のCMake構成時に固定commitのアーカイブを取得し、ハッシュを照合します。依存先の版と改変内容は `THIRD-PARTY.org` に記載しています。

## x64ビルドとテスト

x64向けのDeveloper PowerShellで実行します。

```powershell
$work = Join-Path $env:USERPROFILE 'tmp\codex\tamago-build'
$freewnn = Join-Path $work 'freewnn'
$build = Join-Path $work 'x64'
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
cmake -S . -B $build -G Ninja -DCMAKE_BUILD_TYPE=Debug "-DWNN_SOURCE=$($freewnn.Replace('\','/'))"
if ($LASTEXITCODE) { throw 'CMake configure failed.' }
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/windows/set-ninja-msvc-prefix.ps1 -BuildRoot $build
if ($LASTEXITCODE) { throw 'MSVC dependency configuration failed.' }
cmake --build $build
if ($LASTEXITCODE) { throw 'Build failed.' }
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/windows/test-build-dependencies.ps1 -BuildRoot $build -Ninja (Get-Command ninja.exe).Source
if ($LASTEXITCODE) { throw 'Dependency tracking test failed.' }
ctest --test-dir $build --output-on-failure
if ($LASTEXITCODE) { throw 'Tests failed.' }
```

CMakeを再構成するたびに、ビルド前に `set-ninja-msvc-prefix.ps1` を実行します。日本語環境のMSVCが出すincludeメッセージとNinjaの依存追跡を合わせる処理です。

x86はx86向けのDeveloper PowerShellで、`$build` を `...\x86` に変更して同じ順序で実行します。Windows x64の両方のアプリに対応するため、通常のインストーラーにはx64・x86の両成果物が必要です。

`ctest` はモデル・読み編集・通信・合成環境の学習などを検査します。対話TSFテストはセッションによりskipになります。実際のアプリへの入力確認とは区別してください。ビルドや `ctest` だけではIMEをWindowsへ登録しません。

単語移動規則の追加テスト：

```text
python3 -B -m unittest discover -s experiments/word-motion -p 'test_*.py' -v
```

## オフラインビルド

対応ソースZIPには `project/` と、準備済みの `upstream/freewnn/`、固定版 `upstream/libime2/` を含めます。FreeWnnはWindows用差分適用済みです。

その展開先で、次のように依存先を明示します。その後のprefix設定・ビルド・テストの順序は同じです。

```text
cmake -S project -B build-x64 -G Ninja -DCMAKE_BUILD_TYPE=Debug -DWNN_SOURCE=C:/absolute/source-kit/upstream/freewnn -DFETCHCONTENT_SOURCE_DIR_WNN_LIBIME2=C:/absolute/source-kit/upstream/libime2
```

## インストーラー作成

`installer/tamago.iss` と `installer/deploy.ps1` が配布の実装です。コンパイルにはInno Setupを使います。0.1.9候補は6.7.4で作成しました。

`scripts/package-sources.py` に固定版のFreeWnn／libIME2アーカイブを渡すと、本体・依存ソース・ライセンス・ビルド資料を含むオフライン用ZIPを生成します。アーカイブは `THIRD-PARTY.org` に記載した配布元・固定版を使います。

```text
python scripts/package-sources.py --freewnn C:/path/FreeWnn-1.1.1-a021.tar.bz2 --libime2 C:/path/libIME2-pinned.tar.gz --output C:/path/TamagoForWindows-Sources-0.1.9.zip
```

各ビルド配置でパッケージのハッシュ一覧を生成してから、次のようにSetupを作成します。すでに前の例で定義した `$work` を使っています。出力先にはまだ存在しないディレクトリを指定します。

```powershell
foreach ($arch in @('x64','x86')) {
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/windows/write-package-manifest.ps1 -BuildDirectory (Join-Path $work $arch)
    if ($LASTEXITCODE) { throw 'Package validation failed.' }
}
$sourceZip = 'C:\path\TamagoForWindows-Sources-0.1.9.zip'
$sourceSha = (Get-FileHash -LiteralPath $sourceZip).Hash.ToLowerInvariant()
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts/windows/build-installer.ps1 -Compiler 'C:\path\ISCC.exe' -X64BuildDirectory (Join-Path $work 'x64') -X86BuildDirectory (Join-Path $work 'x86') -SourceArchive $sourceZip -SourceArchiveSha256 $sourceSha -OutputDirectory (Join-Path $work 'installer-0.1.9')
if ($LASTEXITCODE) { throw 'Installer build failed.' }
```

製品Setupと、実COMを登録しないSandbox用Setupを生成します。製品Setupの実行・公開はビルドとは別の手順です。

公開時には `releases/0.1.9/RELEASE.md` の一覧と照合し、**GitHubのソース自動生成ZIPだけで済ませず、0.1.9のSetup.exeも必ず添付してください。**

通常の利用者向け更新とGitHub Releaseの作業手順は [docs/RELEASING.md](docs/RELEASING.md) を参照してください。

Unicode登録のWnnSync境界は、Emacsを利用できる開発環境で `emacs --batch -Q -l tests/registration-bridge-tests.el -f ert-run-tests-batch-and-exit` を実行して検査できます。これは模擬RPC・記録を使い、本番辞書・同期記録・認証にはアクセスしません。`unicode_escape` のネイティブ試験は通常のCTestに含まれます。
