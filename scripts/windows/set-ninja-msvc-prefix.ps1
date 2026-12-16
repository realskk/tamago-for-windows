param([Parameter(Mandatory=$true)][string]$BuildRoot)
$ErrorActionPreference='Stop'
[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)
& (Join-Path $PSScriptRoot 'probe-msvc-prefix.ps1') -Compiler (Get-Command cl.exe -ErrorAction Stop).Source -Directory (Join-Path $BuildRoot 'CMakeFiles\wnn-dependency-prefix')
$rules=Join-Path $BuildRoot 'CMakeFiles\rules.ninja'
$prefixFile=Join-Path $BuildRoot 'CMakeFiles\wnn-dependency-prefix\prefix.bin'
$latin=[Text.Encoding]::GetEncoding(28591)
$prefix=$latin.GetString([IO.File]::ReadAllBytes($prefixFile))
if($prefix.Length -lt 1 -or $prefix.Length -gt 256 -or $prefix.Contains('$') -or $prefix.Contains("`r") -or $prefix.Contains("`n") -or $prefix.Contains([string][char]0)){throw 'Invalid raw MSVC dependency prefix'}
# Ninja自身に小さな同条件のコンパイルを行わせ、捕捉後のbyteと照合する。
$probeFolder=Split-Path -Parent $prefixFile
$compiler=(Get-Command cl.exe -ErrorAction Stop).Source
$cmake=(Get-Command cmake.exe -ErrorAction Stop).Source
$ninja=(Get-Command ninja.exe -ErrorAction Stop).Source
$rawPrefix=$latin.GetBytes($prefix)
try{$decoded=[Text.UTF8Encoding]::new($false,$true).GetString($rawPrefix)}catch{$decoded=[Text.Encoding]::Default.GetString($rawPrefix)}
$candidates=@([Text.Encoding]::UTF8.GetBytes($decoded),$rawPrefix)
$matched=$false
foreach($candidate in $candidates){
 $before="msvc_deps_prefix = "
 $after="`nrule compile`n  deps = msvc`n  command = `"$cmake`" -E env VSLANG=1033 `"$compiler`" /nologo /c /showIncludes /Foprobe-check.obj probe.c`nbuild probe-check.obj: compile probe.c`n"
 $bytes=[Text.Encoding]::UTF8.GetBytes($before)+$candidate+[Text.Encoding]::UTF8.GetBytes($after.Replace('$','$$'))
 [IO.File]::WriteAllBytes((Join-Path $probeFolder 'probe.ninja'),$bytes)
 foreach($name in @('probe-check.obj','.ninja_deps','.ninja_log')){$p=Join-Path $probeFolder $name;if(Test-Path $p){Remove-Item -LiteralPath $p}}
 $result=& $ninja -C $probeFolder -f probe.ninja 2>&1
 if($LASTEXITCODE){throw ('Ninja prefix probe failed: '+($result -join "`n"))}
 $deps=(& $ninja -C $probeFolder -f probe.ninja -t deps probe-check.obj) -join "`n"
 if($LASTEXITCODE){throw 'Could not inspect prefix probe dependencies'}
 if($deps.Contains('header.h')){$prefix=$latin.GetString($candidate);$matched=$true;break}
}
if(-not $matched){throw 'No MSVC prefix matched the actual Ninja compiler output'}
$text=$latin.GetString([IO.File]::ReadAllBytes($rules))
$pattern=[regex]::new('(?m)^msvc_deps_prefix = [^\r\n]*')
if(-not $pattern.IsMatch($text)){throw 'Ninja MSVC dependency rule missing'}
$changed=$pattern.Replace($text,[Text.RegularExpressions.MatchEvaluator]{param($match) 'msvc_deps_prefix = '+$prefix})
if($changed -cne $text){
 $staged=$rules+'.stage-'+[Guid]::NewGuid().ToString('N')
 $backup=$staged+'.backup'
 try{[IO.File]::WriteAllBytes($staged,$latin.GetBytes($changed));[IO.File]::Replace($staged,$rules,$backup)}
 finally{foreach($temporary in @($staged,$backup)){if(Test-Path $temporary){Remove-Item -LiteralPath $temporary}}}
}
'MSVC_RAW_DEPENDENCY_PREFIX_READY'
