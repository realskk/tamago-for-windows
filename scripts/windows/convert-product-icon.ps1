[CmdletBinding()]
param([Parameter(Mandatory=$true)][string]$Source,[Parameter(Mandatory=$true)][string]$Destination)
$ErrorActionPreference='Stop'
if(Test-Path -LiteralPath $Destination){throw 'Use a new icon output filename.'}
Add-Type -AssemblyName System.Drawing
$image=[Drawing.Image]::FromFile([IO.Path]::GetFullPath($Source))
$images=@();$sizes=@(16,20,24,32,48,64,128,256)
try {
 if($image.Width -ne $image.Height){throw 'A square source image is required.'}
 foreach($size in $sizes){
  $bitmap=[Drawing.Bitmap]::new($size,$size,[Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $graphics=[Drawing.Graphics]::FromImage($bitmap);$memory=[IO.MemoryStream]::new()
  try {
   $graphics.Clear([Drawing.Color]::Transparent)
   $graphics.CompositingMode=[Drawing.Drawing2D.CompositingMode]::SourceCopy
   $graphics.CompositingQuality=[Drawing.Drawing2D.CompositingQuality]::HighQuality
   $graphics.InterpolationMode=[Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
   $graphics.PixelOffsetMode=[Drawing.Drawing2D.PixelOffsetMode]::HighQuality
   $graphics.DrawImage($image,[Drawing.Rectangle]::new(0,0,$size,$size))
   $bitmap.Save($memory,[Drawing.Imaging.ImageFormat]::Png)
   $images+=,@($memory.ToArray())
  }finally{$memory.Dispose();$graphics.Dispose();$bitmap.Dispose()}
 }
 $stream=[IO.File]::Open([IO.Path]::GetFullPath($Destination),[IO.FileMode]::CreateNew)
 $writer=[IO.BinaryWriter]::new($stream)
 try {
  $writer.Write([uint16]0);$writer.Write([uint16]1);$writer.Write([uint16]$sizes.Count)
  $offset=6+16*$sizes.Count
  for($i=0;$i -lt $sizes.Count;$i++){
   $dimension=if($sizes[$i] -eq 256){0}else{$sizes[$i]}
   $writer.Write([byte]$dimension);$writer.Write([byte]$dimension);$writer.Write([byte]0);$writer.Write([byte]0)
   $writer.Write([uint16]1);$writer.Write([uint16]32)
   $writer.Write([uint32]$images[$i].Count);$writer.Write([uint32]$offset);$offset+=$images[$i].Count
  }
  foreach($png in $images){$writer.Write([byte[]]$png)}
 }finally{$writer.Dispose()}
}finally{$image.Dispose()}
'PRODUCT_ICON_CONVERTED sizes=16,20,24,32,48,64,128,256 alpha=preserved'
