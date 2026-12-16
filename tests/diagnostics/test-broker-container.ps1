[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$BuildDirectory,[string]$ClientBuildDirectory='')
$ErrorActionPreference='Stop'
$folder=Join-Path $env:USERPROFILE ('tmp\codex\wnn-broker-container-'+[Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $folder |Out-Null
$launcher=Join-Path $BuildDirectory 'wnn_broker_container_launcher.exe'
$server=Join-Path $BuildDirectory 'wnn_broker_test.exe'
$client=if($ClientBuildDirectory){Join-Path $ClientBuildDirectory 'wnn_broker_test.exe'}else{$server}
& $launcher $folder $server $client
if($LASTEXITCODE){throw ('AppContainer integration failed: '+$LASTEXITCODE)}
'BROKER_CONTAINER_TEST_OK (synthetic only; no registration, settings or dictionary changes)'
