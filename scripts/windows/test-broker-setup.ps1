param([string]$BuildDirectory)
$ErrorActionPreference='Stop'
$script=Join-Path $PSScriptRoot 'configure-broker.ps1'
$key='Software\wnn-win-ime-test\broker-setup\'+[Guid]::NewGuid().ToString('N')
$base=[Microsoft.Win32.RegistryKey]::OpenBaseKey([Microsoft.Win32.RegistryHive]::CurrentUser,[Microsoft.Win32.RegistryView]::Registry64)
$beforeRun=$base.OpenSubKey('Software\Microsoft\Windows\CurrentVersion\Run')
$before=if($beforeRun){$beforeRun.GetValue('TamagoForWindowsBroker')}else{$null}
if($beforeRun){$beforeRun.Dispose()}
try {
 $broker=Join-Path $BuildDirectory 'wnn_broker.exe';$backend=Join-Path $BuildDirectory 'wnn_backend.exe'
 $brokerHash=(Get-FileHash -LiteralPath $broker).Hash.ToLowerInvariant();$backendHash=(Get-FileHash -LiteralPath $backend).Hash.ToLowerInvariant()
 $enabled=& $script -Action Enable -Executable $broker -ExpectedBrokerSha256 $brokerHash -ExpectedBackendSha256 $backendHash -TestRegistryPath $key
 if(-not $enabled.TestOnly -or $enabled.Started){throw 'Test mode unexpectedly started a process.'}
 $check=& $script -Action Check -TestRegistryPath $key
 if($check.Runtime.Count -ne 2 -or $check.Runtime[0] -cnotmatch '^[0-9a-f]{64}$' -or $check.Runtime[1] -cne $broker -or $check.Startup -cne ('"'+$broker+'" --start')){throw 'Invalid setup record.'}
 $snapshot=$check.Runtime -join '|';$rejected=$false
 try{& $script -Action Enable -Executable $broker -ExpectedBrokerSha256 ('0'*64) -ExpectedBackendSha256 $backendHash -TestRegistryPath $key|Out-Null}catch{$rejected=$true}
 $check=& $script -Action Check -TestRegistryPath $key
 if(-not $rejected -or ($check.Runtime -join '|') -cne $snapshot){throw 'Invalid package changed setup.'}
 & $script -Action Disable -TestRegistryPath $key|Out-Null
 $check=& $script -Action Check -TestRegistryPath $key
 if($check.Runtime -or $check.Startup){throw 'Disable left setup values.'}
 $afterRun=$base.OpenSubKey('Software\Microsoft\Windows\CurrentVersion\Run')
 $after=if($afterRun){$afterRun.GetValue('TamagoForWindowsBroker')}else{$null}
 if($afterRun){$afterRun.Dispose()}
 if($before -cne $after){throw 'Real startup value was changed.'}
 'BROKER_SETUP_TEST_OK private_registry/hash_pin/enable/disable/real_startup_unchanged'
}finally{$base.DeleteSubKeyTree($key,$false);$base.Dispose()}
