[CmdletBinding()]
param([ValidateSet('CheckOnly','Install','Uninstall')][string]$Action='CheckOnly', [Alias('VersionDirectory')][string]$PayloadDirectory='', [switch]$MigrateDevelopment)
$ErrorActionPreference='Stop'
function Get-TamagoPayload([string]$Directory) {
    $directoryPath=[IO.Path]::GetFullPath($Directory).TrimEnd('\')
    $version=Split-Path $directoryPath -Leaf
    if($version -cnotmatch '^[0-9a-f]{64}$'){throw 'Invalid release directory.'}
    $manifest=Join-Path $directoryPath 'release-files.json'
    if((Get-Item -LiteralPath $manifest).Length -gt 65536){throw 'Oversized release manifest.'}
    if((Get-FileHash -LiteralPath $manifest).Hash -ine $version){throw 'Release identity mismatch.'}
    $files=Get-Content -Raw -LiteralPath $manifest -Encoding UTF8 | ConvertFrom-Json
    $expected=@('wnn_settings.exe','deploy.ps1','FIRST-STEPS.txt','sources.zip')
    foreach($arch in @('x64','x86')) {
        foreach($name in @('wnn_experimental_ime.dll','wnn_experimental_register.exe','wnn_backend.exe','wnn_learning_probe.exe','libIME2-LICENSE.txt','libwnn-LICENSE.txt','THIRD-PARTY.org','experimental-package.json')) { $expected+=($arch+'/'+$name) }
    }
    if($null -ne $files.'x64/wnn_broker.exe' -or $null -ne $files.'x64/wnn_word_register.exe' -or
        $null -ne $files.'x86/wnn_broker.exe' -or $null -ne $files.'x86/wnn_word_register.exe') {
        foreach($arch in @('x64','x86')){foreach($name in @('wnn_broker.exe','wnn_word_register.exe')){$expected+=($arch+'/'+$name)}}
    }
    if($null -ne $files.'x64/wnn_settings.exe' -or $null -ne $files.'x86/wnn_settings.exe') {
        foreach($arch in @('x64','x86')){$expected+=($arch+'/wnn_settings.exe')}
    }
    $wordNames=@('wnn_word_motion.exe','wnn-word-motion-COPYING.txt','wnn-word-motion-sources.zip')
    $wordPresent=$false
    foreach($arch in @('x64','x86')){foreach($name in $wordNames){if($null -ne $files.($arch+'/'+$name)){$wordPresent=$true}}}
    if($wordPresent){foreach($arch in @('x64','x86')){foreach($name in $wordNames){$expected+=($arch+'/'+$name)}}}
    if(@($files.PSObject.Properties).Count -ne $expected.Count){throw 'Unexpected release manifest entries.'}
    foreach($name in $expected) {
        if($files.$name -isnot [string] -or $files.$name -cnotmatch '^[0-9a-f]{64}$'){throw ('Invalid hash: '+$name)}
        if((Get-FileHash -LiteralPath (Join-Path $directoryPath $name)).Hash -ine $files.$name){throw ('Release file mismatch: '+$name)}
    }
    [pscustomobject]@{Directory=$directoryPath; Version=$version; Root=(Split-Path (Split-Path $directoryPath -Parent) -Parent); Files=$files}
}
function Get-TamagoCom([string]$Architecture) {
    $view=if($Architecture -eq 'x64'){[Microsoft.Win32.RegistryView]::Registry64}else{[Microsoft.Win32.RegistryView]::Registry32}
    $base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,$view)
    try {
        $key=$base.OpenSubKey('Software\Classes\CLSID\{AEBDC380-DA2D-4D0D-A970-81824437D2A1}\InprocServer32')
        if(-not $key){return ''}
        try {return [string]$key.GetValue('')} finally {$key.Dispose()}
    } finally {$base.Dispose()}
}
function Read-TamagoProduct {
    $base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryView]::Registry64)
    try {
        $key=$base.OpenSubKey('Software\TamagoForWindows')
        if(-not $key){return ''}
        try {return [string]$key.GetValue('VersionDirectory')} finally {$key.Dispose()}
    } finally {$base.Dispose()}
}
function Set-TamagoProduct([string]$Directory) {
    $base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::LocalMachine,[Microsoft.Win32.RegistryView]::Registry64)
    try {
        if(-not $Directory){$base.DeleteSubKeyTree('Software\TamagoForWindows',$false);return}
        $key=$base.CreateSubKey('Software\TamagoForWindows')
        try {$key.SetValue('VersionDirectory',$Directory,[Microsoft.Win32.RegistryValueKind]::String)} finally {$key.Dispose()}
    } finally {$base.Dispose()}
}
# 通常Setupは開発版を上書きしない。明示した初回移行だけでこの照合を使う。
function Read-TamagoDevelopmentArchitecture([string]$Marker,[string]$InstallRoot,[string]$CurrentCom,[string]$Sid) {
    $record=Get-Content -Raw -LiteralPath $Marker -Encoding UTF8|ConvertFrom-Json
    if($record.version -cnotmatch '^[0-9a-f]{64}$' -or $record.user_sid -cne $Sid -or $record.removed_utc){throw 'Invalid development installation record or user.'}
    $folder=Join-Path $InstallRoot $record.version
    if([IO.Path]::GetFullPath([string]$record.folder).TrimEnd('\') -ine [IO.Path]::GetFullPath($folder).TrimEnd('\')){throw 'Development folder differs from its protected root.'}
    if($CurrentCom -ine (Join-Path $folder 'wnn_experimental_ime.dll')){throw 'Development COM path does not match its record.'}
    foreach($path in @($InstallRoot,$folder)){
        $item=Get-Item -LiteralPath $path
        if($item.Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Reparse development directory is not supported.'}
    }
    $manifest=Join-Path $folder 'experimental-package.json'
    if((Get-Item -LiteralPath $manifest).Length -gt 65536){throw 'Oversized development manifest.'}
    $files=Get-Content -Raw -LiteralPath $manifest -Encoding UTF8|ConvertFrom-Json
    $names=@('wnn_experimental_ime.dll','wnn_experimental_register.exe','libIME2-LICENSE.txt','libwnn-LICENSE.txt','wnn_backend.exe','wnn_learning_probe.exe','THIRD-PARTY.org','wnn_broker.exe','wnn_word_register.exe','wnn_settings.exe','wnn_word_motion.exe','wnn-word-motion-COPYING.txt','wnn-word-motion-sources.zip')
    if(@($files.PSObject.Properties).Count -ne $names.Count){throw 'Unexpected development package entries.'}
    foreach($name in $names){
        $path=Join-Path $folder $name
        if($files.$name -isnot [string] -or $files.$name -cnotmatch '^[0-9a-f]{64}$' -or ((Get-Item -LiteralPath $path).Attributes -band [IO.FileAttributes]::ReparsePoint) -or (Get-FileHash -LiteralPath $path).Hash -ine $files.$name){throw ('Development file mismatch: '+$name)}
    }
    # 開発版の版IDはJSONのbyte列ではなく、既存package validatorと同じ名前/hash列。
    $identity=($names|Sort-Object|ForEach-Object {$_+'='+$files.$_}) -join "`n"
    $sha=[Security.Cryptography.SHA256]::Create()
    try{$version=([BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($identity)))).Replace('-','').ToLowerInvariant()}finally{$sha.Dispose()}
    if($version -cne $record.version){throw 'Development package identity differs.'}
    [pscustomobject]@{Directory=$folder;Version=$record.version;Com=$CurrentCom;Files=$files}
}
function Get-TamagoDevelopment($Paths) {
    $state=Join-Path $env:ProgramData 'wnn-win-ime-dev\state'
    $sid=[Security.Principal.WindowsIdentity]::GetCurrent().User.Value
    $result=@{}
    foreach($arch in @('x64','x86')){
        $program=if($arch -eq 'x64'){[Environment]::GetFolderPath('ProgramFiles')}else{[Environment]::GetFolderPath('ProgramFilesX86')}
        $marker=if($arch -eq 'x64'){'experimental-install.json'}else{'experimental-install-x86.json'}
        $result[$arch]=Read-TamagoDevelopmentArchitecture (Join-Path $state $marker) (Join-Path $program 'WnnWinImeExperimental') $Paths[$arch] $sid
    }
    return $result
}
function Restore-TamagoDevelopment($Development) {
    foreach($arch in @('x64','x86')){
        $old=$Development[$arch];$tool=Join-Path $old.Directory 'wnn_experimental_register.exe'
        if((Get-FileHash -LiteralPath $tool).Hash -ine $old.Files.'wnn_experimental_register.exe'){throw 'Development recovery tool changed.'}
        & $tool --register-machine|ForEach-Object {Write-Host $_}
        if($LASTEXITCODE){throw ('Development recovery failed: '+$arch)}
        if((Get-TamagoCom $arch) -ine $old.Com){throw ('Development recovery readback failed: '+$arch)}
    }
}
function Get-TamagoOwnership($Payload,[bool]$AllowDevelopment=$false) {
    $previous=Read-TamagoProduct
    $paths=@{}; $foreign=$false
    if($previous) {
        $old=Get-TamagoPayload $previous
        if($old.Root -ine $Payload.Root){throw 'Installed product root differs.'}
    }
    foreach($arch in @('x64','x86')) {
        $path=Get-TamagoCom $arch; $paths[$arch]=$path
        if($path) {
            $allowed=Join-Path $Payload.Directory ($arch+'\wnn_experimental_ime.dll')
            $oldAllowed=if($previous){Join-Path $previous ($arch+'\wnn_experimental_ime.dll')}else{''}
            if($path -ine $allowed -and $path -ine $oldAllowed){$foreign=$true}
            # markerがない既存登録を、この製品の所有物とは扱わない。
            if(-not $previous){$foreign=$true}
        }
    }
    $development=$null
    if($foreign -and -not $previous -and $AllowDevelopment){
        $development=Get-TamagoDevelopment $paths
        $foreign=$false
    }
    [pscustomobject]@{Previous=$previous; Paths=$paths; Foreign=$foreign;Development=$development}
}
function Assert-TamagoMachine($Payload) {
    if([IntPtr]::Size -ne 8){throw 'Use 64-bit Windows PowerShell.'}
    $identity=[Security.Principal.WindowsIdentity]::GetCurrent()
    if(-not ([Security.Principal.WindowsPrincipal]::new($identity)).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)){throw 'Machine installation requires elevation.'}
    if([Diagnostics.Process]::GetCurrentProcess().SessionId -eq 0){throw 'Use the interactive Setup application.'}
    $expected=Join-Path ([Environment]::GetFolderPath('ProgramFiles')) 'TamagoForWindows'
    if($Payload.Root -ine $expected -or (Split-Path (Split-Path $Payload.Directory -Parent) -Leaf) -cne 'versions'){throw 'Refusing changes outside the product install directory.'}
    # Program Filesの制御を標準ユーザーに委譲した設置先は使わない。
    foreach($path in @($Payload.Root,(Split-Path $Payload.Directory -Parent),$Payload.Directory)) {
        $item=Get-Item -LiteralPath $path
        if($item.Attributes -band [IO.FileAttributes]::ReparsePoint){throw 'Reparse install directory is not supported.'}
    }
}
function Invoke-TamagoRegistration($Payload,[string]$Architecture,[string]$Operation) {
    $tool=Join-Path $Payload.Directory ($Architecture+'\wnn_experimental_register.exe')
    & $tool $Operation | ForEach-Object {Write-Host $_}
    if($LASTEXITCODE -ne 0){throw ('Registration failed: '+$Architecture+' '+$Operation)}
}
function Assert-TamagoRegistered($Payload) {
    foreach($arch in @('x64','x86')) {
        if((Get-TamagoCom $arch) -ine (Join-Path $Payload.Directory ($arch+'\wnn_experimental_ime.dll'))){throw ('COM readback mismatch: '+$arch)}
    }
}
function Remove-TamagoRuntime($Payload,[string]$TestRegistryPath='') {
    if($TestRegistryPath -and -not $TestRegistryPath.StartsWith('Software\wnn-win-ime-test\runtime-removal\',[StringComparison]::Ordinal)){throw 'Invalid private runtime removal key.'}
    $settingsPath=if($TestRegistryPath){$TestRegistryPath}else{'Software\wnn-win-ime'}
    $runPath=if($TestRegistryPath){$TestRegistryPath+'\Run'}else{'Software\Microsoft\Windows\CurrentVersion\Run'}
    $base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser,[Microsoft.Win32.RegistryView]::Registry64)
    $settings=$null;$run=$null
    try {
        $settings=$base.OpenSubKey($settingsPath,$true);$run=$base.OpenSubKey($runPath,$true)
        if(-not $settings){return}
        $binding=$settings.GetValue('BrokerRuntime',$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
        $exe=Join-Path $Payload.Directory 'x64\wnn_broker.exe'
        if($settings.GetValueNames() -notcontains 'BrokerRuntime' -or $settings.GetValueKind('BrokerRuntime') -ne [Microsoft.Win32.RegistryValueKind]::MultiString -or
            $binding.Count -ne 2 -or $binding[0] -cnotmatch '^[0-9a-f]{64}$' -or $binding[1] -ine $exe){return}
        $command='"'+$exe+'" --start'
        $ownStartup=$run -and $run.GetValueNames() -contains 'TamagoForWindowsBroker' -and $run.GetValueKind('TamagoForWindowsBroker') -eq [Microsoft.Win32.RegistryValueKind]::String -and $run.GetValue('TamagoForWindowsBroker') -ceq $command
        try {
            if($ownStartup){$run.DeleteValue('TamagoForWindowsBroker',$false)}
            $settings.DeleteValue('BrokerRuntime',$false)
        } catch {
            $settings.SetValue('BrokerRuntime',$binding,[Microsoft.Win32.RegistryValueKind]::MultiString)
            if($ownStartup){$run.SetValue('TamagoForWindowsBroker',$command,[Microsoft.Win32.RegistryValueKind]::String)}
            throw
        }
    }finally{if($settings){$settings.Dispose()};if($run){$run.Dispose()};$base.Dispose()}
}
function Invoke-TamagoDeployment([string]$RequestedAction,[string]$Directory,[switch]$MigrateDevelopment) {
    if($MigrateDevelopment -and $RequestedAction -eq 'Uninstall'){throw 'Development migration is only valid for install/check.'}
    $payload=Get-TamagoPayload $Directory
    $ownership=Get-TamagoOwnership $payload ([bool]$MigrateDevelopment)
    if($RequestedAction -eq 'CheckOnly') {
        [pscustomobject]@{CheckOnly=$true; Version=$payload.Version; FilesVerified=$true; ForeignRegistration=$ownership.Foreign; PreviousVersionDirectory=$ownership.Previous; DevelopmentMigration=[bool]$ownership.Development; SettingsChanged=$false; DictionariesOpened=$false}
        return
    }
    Assert-TamagoMachine $payload
    if($ownership.Foreign){throw 'Another Wnn development installation owns this IME. It was not changed.'}
    if($RequestedAction -eq 'Install') {
        try {
            Invoke-TamagoRegistration $payload 'x64' '--register-machine'
            Invoke-TamagoRegistration $payload 'x86' '--register-machine'
            Assert-TamagoRegistered $payload
            Set-TamagoProduct $payload.Directory
        } catch {
            $failure=$_
            try {
                if($ownership.Previous) {
                    $old=Get-TamagoPayload $ownership.Previous
                    Invoke-TamagoRegistration $old 'x64' '--register-machine'
                    Invoke-TamagoRegistration $old 'x86' '--register-machine'
                    Assert-TamagoRegistered $old
                    Set-TamagoProduct $old.Directory
                } elseif($ownership.Development) {
                    Restore-TamagoDevelopment $ownership.Development
                    Set-TamagoProduct ''
                } else {
                    # 新規導入の途中まで作られた登録を除去。ユーザー設定は作成していない。
                    try {Invoke-TamagoRegistration $payload 'x86' '--remove-com'} finally {Invoke-TamagoRegistration $payload 'x64' '--unregister'}
                }
            } catch {throw ('Installation failed and registration recovery needs review: '+$failure.Exception.Message+' / '+$_.Exception.Message)}
            throw $failure
        }
        'TAMAGO_MACHINE_INSTALL_OK (x64+x86; user configuration and default IME unchanged)'
    } else {
        if($ownership.Previous -ine $payload.Directory){throw 'Uninstall must use the current registered version.'}
        # 他製品のCOM参照を消さない。片方だけ残った自製品の登録は除去できる。
        foreach($arch in @('x64','x86')) {
            $path=$ownership.Paths[$arch]
            if($path -and $path -ine (Join-Path $payload.Directory ($arch+'\wnn_experimental_ime.dll'))){throw 'Uninstall registration belongs to another version.'}
        }
        try {
            Invoke-TamagoRegistration $payload 'x86' '--remove-com'
            Invoke-TamagoRegistration $payload 'x64' '--unregister'
            foreach($arch in @('x64','x86')) {if(Get-TamagoCom $arch){throw 'COM registration remains.'}}
            Remove-TamagoRuntime $payload
            Set-TamagoProduct ''
        } catch {
            $failure=$_
            try {
                Invoke-TamagoRegistration $payload 'x64' '--register-machine'
                Invoke-TamagoRegistration $payload 'x86' '--register-machine'
            } catch {throw ('Uninstall failed; registration recovery needs review: '+$failure.Exception.Message+' / '+$_.Exception.Message)}
            throw $failure
        }
        'TAMAGO_MACHINE_UNINSTALL_OK (user configuration and WSL dictionaries retained)'
    }
}
if($MyInvocation.InvocationName -ne '.') {
    $folder=Join-Path $env:USERPROFILE 'tmp\codex\tamago-setup'
    New-Item -ItemType Directory -Path $folder -Force | Out-Null
    $log=Join-Path $folder (([Guid]::NewGuid().ToString('N'))+'.log')
    Start-Transcript -LiteralPath $log | Out-Null
    if(-not $PayloadDirectory){$PayloadDirectory=$PSScriptRoot}
    try {Invoke-TamagoDeployment $Action $PayloadDirectory -MigrateDevelopment:$MigrateDevelopment} catch {Write-Error $_;exit 1} finally {Stop-Transcript | Out-Null}
}
