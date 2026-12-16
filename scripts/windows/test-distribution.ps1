[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$VersionDirectory)
$ErrorActionPreference='Stop'
. (Join-Path $VersionDirectory 'deploy.ps1')
function Require([bool]$Value,[string]$Message){if(-not $Value){throw $Message}}
$source=Get-TamagoPayload $VersionDirectory
$realCom64=Get-TamagoCom 'x64';$realCom32=Get-TamagoCom 'x86';$realProduct=Read-TamagoProduct
$base=Join-Path $env:USERPROFILE ('tmp\codex\tamago-deployment-test-'+[Guid]::NewGuid().ToString('N'))
$versions=Join-Path $base 'versions';New-Item -ItemType Directory -Path $versions -Force | Out-Null
$new=Join-Path $versions $source.Version
Copy-Item -LiteralPath $source.Directory -Destination $new -Recurse
$oldStage=Join-Path $versions 'old-stage';Copy-Item -LiteralPath $source.Directory -Destination $oldStage -Recurse
Add-Content -LiteralPath (Join-Path $oldStage 'FIRST-STEPS.txt') -Value 'Previous release fixture.' -Encoding UTF8
$oldFiles=Get-Content -Raw -LiteralPath (Join-Path $oldStage 'release-files.json') | ConvertFrom-Json
$oldFiles.'FIRST-STEPS.txt'=(Get-FileHash -LiteralPath (Join-Path $oldStage 'FIRST-STEPS.txt')).Hash.ToLowerInvariant()
$oldManifest=Join-Path $oldStage 'release-files.json';[IO.File]::WriteAllText($oldManifest,($oldFiles | ConvertTo-Json),[Text.UTF8Encoding]::new($false))
$old=Join-Path $versions ((Get-FileHash -LiteralPath $oldManifest).Hash.ToLowerInvariant());Move-Item -LiteralPath $oldStage -Destination $old
$null=Get-TamagoPayload $old
# 通信窓口の削除は私有HKCUだけで検証し、利用者の入力/学習値は保持する。
$runtimeKey='Software\wnn-win-ime-test\runtime-removal\'+[Guid]::NewGuid().ToString('N')
$runtimeBase=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser,[Microsoft.Win32.RegistryView]::Registry64)
try {
 $settings=$runtimeBase.CreateSubKey($runtimeKey);$run=$runtimeBase.CreateSubKey($runtimeKey+'\Run')
 $exe=Join-Path $new 'x64\wnn_broker.exe';$binding=[string[]]@(('a'*64),$exe)
 $settings.SetValue('BrokerRuntime',$binding,[Microsoft.Win32.RegistryValueKind]::MultiString)
 $settings.SetValue('LearningEnabled',1,[Microsoft.Win32.RegistryValueKind]::DWord)
 $run.SetValue('TamagoForWindowsBroker',('"'+$exe+'" --start'),[Microsoft.Win32.RegistryValueKind]::String)
 Remove-TamagoRuntime (Get-TamagoPayload $new) -TestRegistryPath $runtimeKey
 Require ($null -eq $settings.GetValue('BrokerRuntime') -and $null -eq $run.GetValue('TamagoForWindowsBroker') -and $settings.GetValue('LearningEnabled') -eq 1) 'Runtime removal changed learning or retained owned startup.'
 $foreign=[string[]]@(('b'*64),'C:\Other\wnn_broker.exe')
 $settings.SetValue('BrokerRuntime',$foreign,[Microsoft.Win32.RegistryValueKind]::MultiString)
 $run.SetValue('TamagoForWindowsBroker','foreign-command',[Microsoft.Win32.RegistryValueKind]::String)
 Remove-TamagoRuntime (Get-TamagoPayload $new) -TestRegistryPath $runtimeKey
 Require ($settings.GetValue('BrokerRuntime')[1] -ceq $foreign[1] -and $run.GetValue('TamagoForWindowsBroker') -ceq 'foreign-command') 'Runtime removal touched foreign binding.'
}finally{if($settings){$settings.Dispose()};if($run){$run.Dispose()};$runtimeBase.DeleteSubKeyTree($runtimeKey,$false);$runtimeBase.Dispose()}
'RUNTIME_REMOVAL_PRIVATE_REGISTRY_OWNERSHIP_AND_LEARNING_PRESERVATION_OK'
# 本物の照会関数を保持し、変更系の試験は私有の状態でのみ実行する。
$readRealCom=${function:Get-TamagoCom};$readRealProduct=${function:Read-TamagoProduct}
$global:TamagoMockProduct='';$global:TamagoMockCom=@{x64='';x86=''};$global:TamagoMockCalls=@();$global:TamagoMockFail=''
function Read-TamagoProduct {return $global:TamagoMockProduct}
function Set-TamagoProduct([string]$Directory){$global:TamagoMockProduct=$Directory}
function Get-TamagoCom([string]$Architecture){return $global:TamagoMockCom[$Architecture]}
function Assert-TamagoMachine($Payload) {}
function Remove-TamagoRuntime($Payload) {}
function Invoke-TamagoRegistration($Payload,[string]$Architecture,[string]$Operation) {
 $call=$Payload.Directory+'|'+$Architecture+'|'+$Operation;$global:TamagoMockCalls+=$call
 if($global:TamagoMockFail -eq $call){$global:TamagoMockFail='';throw 'Simulated native registration failure'}
 if($Operation -eq '--register-machine'){$global:TamagoMockCom[$Architecture]=Join-Path $Payload.Directory ($Architecture+'\wnn_experimental_ime.dll')}
 elseif($Operation -eq '--remove-com' -or $Operation -eq '--unregister'){$global:TamagoMockCom[$Architecture]=''}
 else {throw 'User activation must not run during machine installation.'}
}
function Set-Fixture([string]$Directory) {
 $global:TamagoMockProduct=$Directory;$global:TamagoMockCalls=@();$global:TamagoMockFail=''
 foreach($arch in @('x64','x86')){$global:TamagoMockCom[$arch]=if($Directory){Join-Path $Directory ($arch+'\wnn_experimental_ime.dll')}else{''}}
}
function Must-Fail([scriptblock]$Work,[string]$Message){$failed=$false;try{& $Work | Out-Null}catch{$failed=$true};Require $failed $Message}
try {
 Set-Fixture ''
 $check=Invoke-TamagoDeployment 'CheckOnly' $new
 Require ($check.FilesVerified -and -not $check.ForeignRegistration -and -not $global:TamagoMockCalls.Count) 'CheckOnly modified registration.'
 Invoke-TamagoDeployment 'Install' $new | Out-Null
 Require ($global:TamagoMockProduct -eq $new -and $global:TamagoMockCalls.Count -eq 2) 'Fresh dual installation failed.'
 Set-Fixture '';$global:TamagoMockFail=$new+'|x86|--register-machine'
 Must-Fail {Invoke-TamagoDeployment 'Install' $new} 'Fresh failure was ignored.'
 Require (-not $global:TamagoMockProduct -and -not $global:TamagoMockCom.x64 -and -not $global:TamagoMockCom.x86) 'Partial fresh registration was not removed.'
 Set-Fixture $old;$global:TamagoMockFail=$new+'|x86|--register-machine'
 Must-Fail {Invoke-TamagoDeployment 'Install' $new} 'Upgrade failure was ignored.'
 Require ($global:TamagoMockProduct -eq $old -and $global:TamagoMockCalls.Count -eq 4) 'Previous registration was not restored.'
 Assert-TamagoRegistered (Get-TamagoPayload $old)
 Set-Fixture $old
 Invoke-TamagoDeployment 'Install' $new | Out-Null
 Assert-TamagoRegistered (Get-TamagoPayload $new)
 Require ($global:TamagoMockProduct -eq $new) 'Upgrade marker incorrect.'
 Set-Fixture $new;$global:TamagoMockFail=$new+'|x64|--unregister'
 Must-Fail {Invoke-TamagoDeployment 'Uninstall' $new} 'Uninstall failure was ignored.'
 Assert-TamagoRegistered (Get-TamagoPayload $new)
 Require ($global:TamagoMockProduct -eq $new) 'Failed uninstall discarded the marker.'
 Set-Fixture $new
 Invoke-TamagoDeployment 'Uninstall' $new | Out-Null
 Require (-not $global:TamagoMockProduct -and -not $global:TamagoMockCom.x64 -and -not $global:TamagoMockCom.x86) 'Uninstall left COM registration.'
 Set-Fixture '';$global:TamagoMockCom.x64='C:\Program Files\WnnWinImeExperimental\foreign\wnn_experimental_ime.dll'
 Must-Fail {Invoke-TamagoDeployment 'Install' $new} 'Foreign development IME was accepted.'
 Require ($global:TamagoMockCalls.Count -eq 0) 'Foreign registration was modified.'
 # 初回移行は検証済みsnapshotを明示した場合だけ許可。実登録/実markerは変更しない。
 function Get-TamagoDevelopment($Paths) {
  if($global:TamagoMockBadDevelopment){throw 'Invalid development fixture'}
  return @{x64=[pscustomobject]@{Com=$Paths.x64};x86=[pscustomobject]@{Com=$Paths.x86}}
 }
 function Restore-TamagoDevelopment($Development) {
  $global:TamagoMockCalls+='restore-development'
  foreach($arch in @('x64','x86')){$global:TamagoMockCom[$arch]=$Development[$arch].Com}
 }
 function Set-DevelopmentFixture {
  Set-Fixture ''
  $global:TamagoMockCom=@{x64='C:\ProtectedDev64\wnn_experimental_ime.dll';x86='C:\ProtectedDev32\wnn_experimental_ime.dll'}
 }
 Set-DevelopmentFixture
 Must-Fail {Invoke-TamagoDeployment 'Install' $new} 'Implicit developer migration was accepted.'
 Require ($global:TamagoMockCalls.Count -eq 0) 'Implicit migration changed COM.'
 $preview=Invoke-TamagoDeployment 'CheckOnly' $new -MigrateDevelopment
 Require ($preview.DevelopmentMigration -and -not $preview.ForeignRegistration -and $global:TamagoMockCalls.Count -eq 0) 'Migration preflight made changes or failed to identify ownership.'
 $global:TamagoMockBadDevelopment=$true
 Must-Fail {Invoke-TamagoDeployment 'Install' $new -MigrateDevelopment} 'Invalid development record was accepted.'
 Require ($global:TamagoMockCalls.Count -eq 0) 'Invalid development record changed COM.'
 $global:TamagoMockBadDevelopment=$false
 Set-DevelopmentFixture
 $global:TamagoMockFail=$new+'|x86|--register-machine'
 Must-Fail {Invoke-TamagoDeployment 'Install' $new -MigrateDevelopment} 'Partial developer migration failure was ignored.'
 Require ($global:TamagoMockCom.x64 -ceq 'C:\ProtectedDev64\wnn_experimental_ime.dll' -and $global:TamagoMockCom.x86 -ceq 'C:\ProtectedDev32\wnn_experimental_ime.dll' -and -not $global:TamagoMockProduct -and $global:TamagoMockCalls -contains 'restore-development') 'Failed developer migration did not restore both old registrations.'
 Set-DevelopmentFixture
 Invoke-TamagoDeployment 'Install' $new -MigrateDevelopment|Out-Null
 Assert-TamagoRegistered (Get-TamagoPayload $new)
 Require ($global:TamagoMockProduct -eq $new) 'Developer migration did not create the normal product ownership record.'
 Must-Fail {Invoke-TamagoDeployment 'Uninstall' $new -MigrateDevelopment} 'Migration flag was allowed for uninstall.'
 'DEVELOPMENT_MIGRATION_OPT_IN_PREFLIGHT_REFUSAL_PARTIAL_ROLLBACK_INSTALL_OK (mocked)'
 Set-Fixture $old
 Must-Fail {Invoke-TamagoDeployment 'Uninstall' $new} 'Wrong version uninstaller was accepted.'
 Require ($global:TamagoMockCalls.Count -eq 0) 'Wrong version uninstaller modified registration.'
 $file=Join-Path $new 'x86\wnn_experimental_ime.dll';$original=[IO.File]::ReadAllBytes($file)
 [IO.File]::WriteAllBytes($file,[byte[]]@(1,2,3))
 Must-Fail {Get-TamagoPayload $new} 'Tampered DLL was accepted.'
 [IO.File]::WriteAllBytes($file,$original)
 $null=Get-TamagoPayload $new
 Require ((& $readRealCom 'x64') -ceq $realCom64 -and (& $readRealCom 'x86') -ceq $realCom32 -and (& $readRealProduct) -ceq $realProduct) 'Real installation changed.'
 'DISTRIBUTION_TEST_OK fresh/upgrade/uninstall/rollback/foreign/tamper/check-only'
 'MACHINE_WRITES_AND_NATIVE_REGISTRATION_MOCKED; REAL_COM_UNCHANGED; NO_DICTIONARY_OPERATIONS'
} finally {
 Remove-Variable TamagoMockProduct,TamagoMockCom,TamagoMockCalls,TamagoMockFail -Scope Global -ErrorAction SilentlyContinue
}
