[CmdletBinding()]
param(
 [ValidateSet('Enable','Disable','Check')][string]$Action='Check',
 [string]$Executable='', [string]$ExpectedBrokerSha256='', [string]$ExpectedBackendSha256='',
 [string]$TestRegistryPath=''
)
$ErrorActionPreference='Stop'
$testMode=-not [string]::IsNullOrEmpty($TestRegistryPath)
if($testMode -and -not $TestRegistryPath.StartsWith('Software\wnn-win-ime-test\broker-setup\',[StringComparison]::Ordinal)){throw 'Invalid test registry path.'}
if(-not $testMode) {
 $principal=[Security.Principal.WindowsPrincipal]::new([Security.Principal.WindowsIdentity]::GetCurrent())
 if($principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator) -or [Diagnostics.Process]::GetCurrentProcess().SessionId -eq 0){throw 'Use the ordinary desktop account without elevation.'}
}
$settingsPath=if($testMode){$TestRegistryPath}else{'Software\wnn-win-ime'}
$runPath=if($testMode){$TestRegistryPath+'\Run'}else{'Software\Microsoft\Windows\CurrentVersion\Run'}
$base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser,[Microsoft.Win32.RegistryView]::Registry64)
$settings=$null;$run=$null
function Read-Previous($key,$name) {
 if($key -and $key.GetValueNames() -contains $name){return @{value=$key.GetValue($name,$null,[Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames);kind=$key.GetValueKind($name)}}
 return $null
}
function Restore-Previous($key,$name,$previous) {
 if($null -eq $previous){$key.DeleteValue($name,$false)}else{$key.SetValue($name,$previous.value,$previous.kind)}
}
try {
 if($Action -eq 'Check') {
  $settings=$base.OpenSubKey($settingsPath);$run=$base.OpenSubKey($runPath)
  $binding=Read-Previous $settings 'BrokerRuntime';$startup=Read-Previous $run 'TamagoForWindowsBroker'
  [pscustomobject]@{Action='Check';Runtime=if($binding){$binding.value}else{$null};Startup=if($startup){$startup.value}else{$null};TestOnly=$testMode}
  return
 }
 $generation='';$command=''
 if($Action -eq 'Enable') {
  $Executable=[IO.Path]::GetFullPath($Executable)
  if([IO.Path]::GetFileName($Executable) -cne 'wnn_broker.exe' -or $Executable -notmatch '^[A-Za-z]:\\' -or $Executable.IndexOfAny([char[]]@('"',"`r","`n")) -ge 0){throw 'Invalid broker executable.'}
  $backend=Join-Path ([IO.Path]::GetDirectoryName($Executable)) 'wnn_backend.exe'
  foreach($pair in @(@($Executable,$ExpectedBrokerSha256),@($backend,$ExpectedBackendSha256))) {
   if($pair[1] -cnotmatch '^[0-9a-f]{64}$' -or (Get-FileHash -LiteralPath $pair[0] -Algorithm SHA256).Hash -ine $pair[1]){throw 'Broker payload hash mismatch.'}
  }
  $sha=[Security.Cryptography.SHA256]::Create()
  try{$generation=([BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($Executable.ToLowerInvariant()+"`n"+$ExpectedBrokerSha256+"`n"+$ExpectedBackendSha256)))).Replace('-','').ToLowerInvariant()}finally{$sha.Dispose()}
  $command='"'+$Executable+'" --start'
 }
 $settings=$base.CreateSubKey($settingsPath);$run=$base.CreateSubKey($runPath)
 $previousBinding=Read-Previous $settings 'BrokerRuntime';$previousRun=Read-Previous $run 'TamagoForWindowsBroker'
 try {
  if($Action -eq 'Enable') {
   # 版とパスを一つの値で更新し、読み手に途中の組合せを見せない。
   $settings.SetValue('BrokerRuntime',[string[]]@($generation,$Executable),[Microsoft.Win32.RegistryValueKind]::MultiString)
   $run.SetValue('TamagoForWindowsBroker',$command,[Microsoft.Win32.RegistryValueKind]::String)
   if(-not $testMode) {
    $child=Start-Process -FilePath $Executable -ArgumentList '--start' -PassThru -Wait
    if($child.ExitCode -ne 0){throw 'Broker startup failed.'}
   }
  }else {
   $run.DeleteValue('TamagoForWindowsBroker',$false)
   $settings.DeleteValue('BrokerRuntime',$false)
  }
 }catch {
  Restore-Previous $settings 'BrokerRuntime' $previousBinding
  Restore-Previous $run 'TamagoForWindowsBroker' $previousRun
  throw
 }
 [pscustomobject]@{Action=$Action;Generation=$generation;TestOnly=$testMode;Started=($Action -eq 'Enable' -and -not $testMode);LearningChanged=$false;DictionaryFilesOpened=$false}
}finally{if($settings){$settings.Dispose()};if($run){$run.Dispose()};$base.Dispose()}
