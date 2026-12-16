param([Parameter(Mandatory=$true)][string]$Compiler,[Parameter(Mandatory=$true)][string]$Directory)
$ErrorActionPreference='Stop'
[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)
$folder=[IO.Path]::GetFullPath($Directory)
New-Item -ItemType Directory -Path $folder -Force|Out-Null
$source=Join-Path $folder 'probe.c';$header=Join-Path $folder 'header.h'
[IO.File]::WriteAllText($source,"#include `"header.h`"`nint source_value;`n",[Text.Encoding]::ASCII)
[IO.File]::WriteAllText($header,"int header_value;`n",[Text.Encoding]::ASCII)
$info=[Diagnostics.ProcessStartInfo]::new()
$info.FileName=(Get-Command cmake.exe -ErrorAction Stop).Source;$info.Arguments='-E env VSLANG=1033 "'+$Compiler+'" /nologo /c /showIncludes /Fo"'+(Join-Path $folder 'probe.obj')+'" "'+$source+'"'
$info.UseShellExecute=$false;$info.CreateNoWindow=$true
$info.RedirectStandardOutput=$true;$info.RedirectStandardError=$true
$process=[Diagnostics.Process]::new();$process.StartInfo=$info
$output=[IO.MemoryStream]::new();$errorOutput=[IO.MemoryStream]::new()
try{
 if(-not $process.Start()){throw 'Could not start MSVC dependency probe'}
 # StreamReaderで文字へ変換せず、実コンパイラのbyteをそのまま使う。
 $copyOutput=$process.StandardOutput.BaseStream.CopyToAsync($output)
 $copyError=$process.StandardError.BaseStream.CopyToAsync($errorOutput)
 if(-not $process.WaitForExit(10000)){$process.Kill();throw 'MSVC dependency probe timed out'}
 [Threading.Tasks.Task]::WaitAll([Threading.Tasks.Task[]]@($copyOutput,$copyError))
 if($process.ExitCode){throw 'MSVC dependency probe failed'}
 $latin=[Text.Encoding]::GetEncoding(28591)
 $found=$false
 foreach($data in @($output.ToArray(),$errorOutput.ToArray())){
  $raw=$latin.GetString($data)
  foreach($encoding in @([Text.Encoding]::Default,[Text.Encoding]::UTF8)){
   $needle=$latin.GetString($encoding.GetBytes($header))
   $position=$raw.IndexOf($needle,[StringComparison]::OrdinalIgnoreCase)
   if($position -lt 0){continue}
   $begin=$raw.LastIndexOf("`n",$position)+1
   $prefix=$raw.Substring($begin,$position-$begin)
   if($prefix.Length -lt 1 -or $prefix.Length -gt 256 -or $prefix.Contains("`r") -or $prefix.Contains([string][char]0)){continue}
   [IO.File]::WriteAllBytes((Join-Path $folder 'prefix.bin'),$latin.GetBytes($prefix))
   $found=$true;break
  }
  if($found){break}
 }
 if(-not $found){throw 'Could not identify the raw MSVC include prefix'}
}finally{$process.Dispose();$output.Dispose();$errorOutput.Dispose()}
