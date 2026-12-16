[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$BuildDirectory)
$ErrorActionPreference='Stop'
# Only the build directory's package metadata is written; no installation occurs.
$files=@('wnn_experimental_ime.dll','wnn_experimental_register.exe','libIME2-LICENSE.txt','libwnn-LICENSE.txt','wnn_backend.exe','wnn_learning_probe.exe','THIRD-PARTY.org','wnn_broker.exe','wnn_word_register.exe','wnn_settings.exe','wnn_word_motion.exe','wnn-word-motion-COPYING.txt','wnn-word-motion-sources.zip')
$manifest=[ordered]@{}
foreach($name in $files){$manifest[$name]=(Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $BuildDirectory $name)).Hash.ToLowerInvariant()}
[IO.File]::WriteAllText((Join-Path $BuildDirectory 'experimental-package.json'),(($manifest|ConvertTo-Json)+"`n"),[Text.UTF8Encoding]::new($false))
. (Join-Path $PSScriptRoot 'experimental-package.ps1')
Get-WnnExperimentalPackage -Directory $BuildDirectory | Select-Object Version
