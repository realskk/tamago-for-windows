[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$BuildRoot,[Parameter(Mandatory=$true)][string]$Ninja)
$ErrorActionPreference='Stop'
$source=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$checks=@(
 @{object='CMakeFiles/wnn_experimental_ime.dir/src/experimental/service.cpp.obj';headers=@('session_client.h','confirmed_learning.h','model.h')},
 @{object='CMakeFiles/wnn_backend.dir/src/experimental/backend.c.obj';headers=@('runtime_catalog.h','session_wire.h','dictionary_policy.h')}
)
foreach($check in $checks){
 $deps=(& $Ninja -C $BuildRoot -t deps $check.object) -join "`n"
 if($LASTEXITCODE){throw 'Could not inspect Ninja dependencies'}
 foreach($header in $check.headers){
  if(-not $deps.Contains($header)){throw ('Missing MSVC header dependency: '+$header+'. Run build.ps1 -Fresh.')}
 }
}
function Test-HeaderRebuild([string]$Relative,[string[]]$Objects){
 $baseline=((& $Ninja -C $BuildRoot -n @Objects) -join "`n").Replace('\','/')
 if($LASTEXITCODE){throw 'Dependency baseline dry run failed'}
 foreach($obj in $Objects){if($baseline.Contains($obj)){throw ('Object was already dirty before touching header: '+$obj)}}
 $header=Join-Path $source $Relative
 $old=[IO.File]::GetLastWriteTimeUtc($header)
 $stamp=[DateTime]::UtcNow.AddSeconds(2)
 foreach($obj in $Objects){$time=[IO.File]::GetLastWriteTimeUtc((Join-Path $BuildRoot $obj)).AddSeconds(2);if($time -gt $stamp){$stamp=$time}}
 try{
  [IO.File]::SetLastWriteTimeUtc($header,$stamp)
  $plan=(& $Ninja -C $BuildRoot -n @Objects) -join "`n"
  if($LASTEXITCODE){throw 'Header dependency dry run failed'}
  $plan=$plan.Replace('\','/')
  foreach($obj in $Objects){if(-not $plan.Contains($obj)){throw ('Header change did not schedule rebuild: '+$obj)}}
 }finally{[IO.File]::SetLastWriteTimeUtc($header,$old)}
 $restored=((& $Ninja -C $BuildRoot -n @Objects) -join "`n").Replace('\','/')
 if($LASTEXITCODE){throw 'Dependency restore dry run failed'}
 foreach($obj in $Objects){if($restored.Contains($obj)){throw ('Object stayed dirty after restoring header timestamp: '+$obj)}}
}
Test-HeaderRebuild 'src\experimental\session_client.h' @(
 'CMakeFiles/wnn_experimental_ime.dir/src/experimental/service.cpp.obj',
 'CMakeFiles/wnn_session_client_test.dir/src/experimental/session_client_test.cpp.obj',
 'CMakeFiles/wnn_broker.dir/src/broker.cpp.obj')
Test-HeaderRebuild 'experiments\libwnn\dictionary_policy.h' @(
 'CMakeFiles/wnn_backend.dir/src/experimental/backend.c.obj',
 'CMakeFiles/wnn_backend.dir/experiments/libwnn/session_wire.c.obj')
'BUILD_HEADER_DEPENDENCY_REBUILD_OK (DLL/client/broker/backend; timestamps restored)'
