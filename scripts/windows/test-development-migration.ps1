[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$DeploymentScript)
$ErrorActionPreference='Stop'
. $DeploymentScript
$root=Join-Path $env:USERPROFILE ('tmp\codex\development-migration-test-'+[Guid]::NewGuid().ToString('N'))
$stage=Join-Path $root 'stage';New-Item -ItemType Directory -Path $stage -Force|Out-Null
$names=@('wnn_experimental_ime.dll','wnn_experimental_register.exe','libIME2-LICENSE.txt','libwnn-LICENSE.txt','wnn_backend.exe','wnn_learning_probe.exe','THIRD-PARTY.org','wnn_broker.exe','wnn_word_register.exe','wnn_settings.exe','wnn_word_motion.exe','wnn-word-motion-COPYING.txt','wnn-word-motion-sources.zip')
$files=[ordered]@{}
foreach($name in $names){$path=Join-Path $stage $name;[IO.File]::WriteAllText($path,'synthetic-only');$files[$name]=(Get-FileHash $path).Hash.ToLowerInvariant()}
$manifest=Join-Path $stage 'experimental-package.json';[IO.File]::WriteAllText($manifest,($files|ConvertTo-Json),[Text.UTF8Encoding]::new($false))
$identity=($names|Sort-Object|ForEach-Object {$_+'='+$files[$_]}) -join "`n"
$sha=[Security.Cryptography.SHA256]::Create();try{$version=([BitConverter]::ToString($sha.ComputeHash([Text.Encoding]::UTF8.GetBytes($identity)))).Replace('-','').ToLowerInvariant()}finally{$sha.Dispose()}
$folder=Join-Path $root $version;Move-Item $stage $folder
$marker=Join-Path $root 'marker.json';$sid='S-1-5-21-100-200-300-400'
$record=@{version=$version;folder=$folder;user_sid=$sid};$text=$record|ConvertTo-Json
[IO.File]::WriteAllText($marker,$text)
$com=Join-Path $folder 'wnn_experimental_ime.dll'
function Reject([scriptblock]$Code){$failed=$false;try{& $Code|Out-Null}catch{$failed=$true};if(-not $failed){throw 'Unsafe migration fixture was accepted.'}}
$checked=Read-TamagoDevelopmentArchitecture $marker $root $com $sid
if($checked.Directory -ine $folder){throw 'Valid package not recognized.'}
Reject {Read-TamagoDevelopmentArchitecture $marker $root $com 'S-1-5-18'}
Reject {Read-TamagoDevelopmentArchitecture $marker $root 'C:\Foreign\wnn_experimental_ime.dll' $sid}
$record.folder=$stage;[IO.File]::WriteAllText($marker,($record|ConvertTo-Json));Reject {Read-TamagoDevelopmentArchitecture $marker $root $com $sid}
[IO.File]::WriteAllText($marker,$text)
$file=Join-Path $folder 'wnn_experimental_register.exe';$bytes=[IO.File]::ReadAllBytes($file)
[IO.File]::AppendAllText($file,'tampered');Reject {Read-TamagoDevelopmentArchitecture $marker $root $com $sid};[IO.File]::WriteAllBytes($file,$bytes)
$record.folder=$folder;$record.removed_utc='removed';[IO.File]::WriteAllText($marker,($record|ConvertTo-Json));Reject {Read-TamagoDevelopmentArchitecture $marker $root $com $sid}
[IO.File]::WriteAllText($marker,$text)
$null=Read-TamagoDevelopmentArchitecture $marker $root $com $sid
'DEVELOPMENT_MIGRATION_VALIDATION_OK valid/user/com/folder/tamper/removed synthetic_only no_registration_changes'
