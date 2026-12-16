# 配布ファイルの検査・コピー用の共通関数。IME登録や設定変更は行わない。
function Get-WnnExperimentalPackage {
    param([Parameter(Mandatory=$true)][string]$Directory, [string]$ExpectedVersion = '')
    $directoryPath = [IO.Path]::GetFullPath($Directory)
    $manifestPath = Join-Path $directoryPath 'experimental-package.json'
    $manifest = Get-Content -Raw -LiteralPath $manifestPath -Encoding UTF8 | ConvertFrom-Json
    $files = @('wnn_experimental_ime.dll', 'wnn_experimental_register.exe', 'libIME2-LICENSE.txt', 'libwnn-LICENSE.txt', 'wnn_backend.exe', 'wnn_learning_probe.exe', 'THIRD-PARTY.org')
    # 旧版7ファイルを保持し、新版は窓口と登録画面を対で必須にする。
    if($null -ne $manifest.'wnn_broker.exe' -or $null -ne $manifest.'wnn_word_register.exe') {
        $files+=@('wnn_broker.exe','wnn_word_register.exe')
    }
    if($null -ne $manifest.'wnn_settings.exe') {
        if($files.Count -ne 9){throw 'Settings require the broker package.'}
        $files+='wnn_settings.exe'
    }
    $wordFiles=@('wnn_word_motion.exe','wnn-word-motion-COPYING.txt','wnn-word-motion-sources.zip')
    if(@($wordFiles|Where-Object {$null -ne $manifest.$_}).Count){
        if($null -eq $manifest.'wnn_broker.exe'){throw 'Word motion requires the broker package.'}
        $files+=$wordFiles
    }
    $properties = @($manifest.PSObject.Properties)
    if ($properties.Count -ne $files.Count) { throw 'Unexpected package manifest entries.' }
    foreach ($name in $files) {
        if ($manifest.$name -isnot [string] -or $manifest.$name -cnotmatch '^[0-9a-f]{64}$') { throw "Invalid package hash: $name" }
        if (-not (Test-Path -LiteralPath (Join-Path $directoryPath $name) -PathType Leaf)) { throw "Package file missing: $name" }
        if ((Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $directoryPath $name)).Hash -ine $manifest.$name) { throw "Package hash mismatch: $name" }
    }
    $packageIdentity = ($files | Sort-Object | ForEach-Object { $_ + '=' + $manifest.$_ }) -join "`n"
    $sha = [Security.Cryptography.SHA256]::Create()
    try { $version = ([BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($packageIdentity)))).Replace('-', '').ToLowerInvariant() }
    finally { $sha.Dispose() }
    if ($ExpectedVersion -and ($ExpectedVersion -cnotmatch '^[0-9a-f]{64}$' -or $version -cne $ExpectedVersion)) { throw 'Package version mismatch.' }
    [pscustomobject]@{ Directory=$directoryPath; Version=$version; Files=$files; Manifest=$manifest }
}

function Get-WnnLearningEnabled {
    param([string]$RegistryPath = 'HKCU:\Software\wnn-win-ime')
    # backendの設定読取と同じく、欠落/読取失敗/不正な型や値は無効。
    try {
        $key = Get-Item -LiteralPath $RegistryPath -ErrorAction Stop
        return $key.GetValueKind('LearningEnabled') -eq [Microsoft.Win32.RegistryValueKind]::DWord -and $key.GetValue('LearningEnabled') -eq 1
    } catch { return $false }
}

function Copy-WnnExperimentalPackage {
    param([Parameter(Mandatory=$true)][string]$SourceDirectory,
          [Parameter(Mandatory=$true)][string]$Destination,
          [Parameter(Mandatory=$true)][string]$ExpectedVersion)
    $package = Get-WnnExperimentalPackage -Directory $SourceDirectory -ExpectedVersion $ExpectedVersion
    $targetFolder = [IO.Path]::GetFullPath($Destination)
    New-Item -ItemType Directory -Path $targetFolder -Force | Out-Null
    foreach ($name in $package.Files) {
        $target = Join-Path $targetFolder $name
        # 読み込まれている同一版も上書きしない。既存ファイルの不一致は拒否。
        if (-not (Test-Path -LiteralPath $target)) {
            Copy-Item -LiteralPath (Join-Path $package.Directory $name) -Destination $targetFolder -ErrorAction Stop
        }
        if ((Get-FileHash -LiteralPath $target).Hash -ine $package.Manifest.$name) { throw "Destination package hash mismatch: $name" }
    }
    $sourceManifest = Join-Path $package.Directory 'experimental-package.json'
    $targetManifest = Join-Path $targetFolder 'experimental-package.json'
    if ([IO.Path]::GetFullPath($sourceManifest) -ine [IO.Path]::GetFullPath($targetManifest)) {
        Copy-Item -LiteralPath $sourceManifest -Destination $targetFolder -Force
    }
    Get-WnnExperimentalPackage -Directory $targetFolder -ExpectedVersion $ExpectedVersion
}
