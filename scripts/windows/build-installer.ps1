[CmdletBinding()]
param(
 [Parameter(Mandatory=$true)][string]$Compiler,
 [Parameter(Mandatory=$true)][string]$SourceArchive,
 [Parameter(Mandatory=$true)][string]$SourceArchiveSha256,
 [string]$X64BuildDirectory='',
 [string]$X86BuildDirectory='',
 [string]$OutputDirectory=(Join-Path $env:USERPROFILE ('tmp\codex\tamago-distribution-'+[Guid]::NewGuid().ToString('N')))
)
$ErrorActionPreference='Stop'
if(-not $X64BuildDirectory){$X64BuildDirectory=Join-Path $env:USERPROFILE 'tmp\codex\wnn-win-ime-build'}
if(-not $X86BuildDirectory){$X86BuildDirectory=Join-Path $env:USERPROFILE 'tmp\codex\wnn-win-ime-build-x86'}
$sourceRoot=[IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$productVersion=([IO.File]::ReadAllText((Join-Path $sourceRoot 'VERSION'))).Trim()
if($productVersion -cnotmatch '^\d+\.\d+\.\d+$'){throw 'Invalid product VERSION.'}
. (Join-Path $PSScriptRoot 'experimental-package.ps1')
if($SourceArchiveSha256 -cnotmatch '^[0-9a-f]{64}$' -or (Get-FileHash -LiteralPath $SourceArchive).Hash -ine $SourceArchiveSha256){throw 'Source archive hash mismatch.'}
$output=[IO.Path]::GetFullPath($OutputDirectory)
if(Test-Path -LiteralPath $output){throw 'Use a new output directory.'}
New-Item -ItemType Directory -Path $output -Force | Out-Null
$stage=Join-Path $output 'stage'
New-Item -ItemType Directory -Path $stage -Force | Out-Null
foreach($arch in @('x64','x86')) {
 $build=if($arch -eq 'x64'){$X64BuildDirectory}else{$X86BuildDirectory}
 $architecture=& (Join-Path $build 'wnn_experimental_register.exe') --architecture
 if($LASTEXITCODE -ne 0 -or $architecture -notlike ('WNN_REGISTRATION_ARCH='+$arch+' *')){throw 'Registration helper architecture mismatch.'}
 $package=Get-WnnExperimentalPackage -Directory $build
 $target=Join-Path $stage $arch
 $null=Copy-WnnExperimentalPackage -SourceDirectory $build -Destination $target -ExpectedVersion $package.Version
}
Copy-Item -LiteralPath (Join-Path $X64BuildDirectory 'wnn_settings.exe') -Destination $stage
foreach($binary in Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object {$_.Extension -in @('.exe','.dll')}) {
 if($binary.VersionInfo.ProductVersion -cne $productVersion){throw ('Binary product version mismatch: '+$binary.Name)}
}
foreach($name in @('deploy.ps1','FIRST-STEPS.txt')) {Copy-Item -LiteralPath (Join-Path $sourceRoot ('installer\'+$name)) -Destination $stage}
Copy-Item -LiteralPath $SourceArchive -Destination (Join-Path $stage 'sources.zip')
$files=[ordered]@{}
foreach($file in Get-ChildItem -LiteralPath $stage -File -Recurse | Sort-Object FullName) {
 $name=$file.FullName.Substring($stage.Length+1).Replace('\','/')
 $files[$name]=(Get-FileHash -LiteralPath $file.FullName).Hash.ToLowerInvariant()
}
$manifest=Join-Path $stage 'release-files.json'
[IO.File]::WriteAllText($manifest,(($files | ConvertTo-Json)+"`n"),[Text.UTF8Encoding]::new($false))
$version=(Get-FileHash -LiteralPath $manifest).Hash.ToLowerInvariant()
$versions=Join-Path $output 'versions'
New-Item -ItemType Directory -Path $versions -Force | Out-Null
$payload=Join-Path $versions $version
Move-Item -LiteralPath $stage -Destination $payload
$script=Join-Path $sourceRoot 'installer\tamago.iss'
foreach($sandbox in @($false,$true)) {
 $options=@('/Qp',('/DStageDir='+$payload),('/DBuildId='+$version),('/DOutputDir='+$output),('/DProductVersion='+$productVersion))
 if($sandbox){$options+='/DSandbox=1'}
 & $Compiler @options $script
 if($LASTEXITCODE){throw 'Inno Setup compilation failed.'}
}
$exe=Join-Path $output ('TamagoForWindows-Setup-'+$productVersion+'.exe')
$report=[ordered]@{version=$version; payload=$payload; setup=$exe; setup_sha256=(Get-FileHash -LiteralPath $exe).Hash.ToLowerInvariant(); source_archive_sha256=$SourceArchiveSha256; sandbox=(Join-Path $output 'TamagoForWindows-Sandbox.exe'); production_setup_executed=$false}
[IO.File]::WriteAllText((Join-Path $output 'distribution-release.json'),($report | ConvertTo-Json),[Text.UTF8Encoding]::new($false))
$report | ConvertTo-Json
