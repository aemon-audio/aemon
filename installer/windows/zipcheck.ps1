# zipcheck.ps1 -zip <Aemon-Suite-VST3.zip> | -latest [-repo aemon-audio/aemon]
# Opens a release zip and checks that every plugin this repository builds is in it, each with its Windows binary.
# The expected names come from the plugins' own CMakeLists (PRODUCT_NAME), so a new plugin is expected without editing this file.
# 0.4.0 shipped without the Rack: run this on every release zip, before and after publishing (-latest reads the public download).
param([string]$zip = "", [switch]$latest, [string]$repo = "aemon-audio/aemon")
$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..\..")).Path
$expected = @(Get-ChildItem "$root\plugins\*\CMakeLists.txt" | ForEach-Object {
  $m = Select-String -Path $_ -Pattern 'PRODUCT_NAME\s+"([^"]+)"' | Select-Object -First 1
  if ($m) { $m.Matches[0].Groups[1].Value } } | Sort-Object -Unique)
if ($expected.Count -eq 0) { throw "no PRODUCT_NAME found under $root\plugins" }

$tmp = $null
if ($latest) {
  $tmp = Join-Path ([IO.Path]::GetTempPath()) ("aemon-zipcheck-" + [guid]::NewGuid().ToString("N")); New-Item -ItemType Directory $tmp | Out-Null
  $zip = Join-Path $tmp "Aemon-Suite-VST3.zip"
  Invoke-WebRequest "https://github.com/$repo/releases/latest/download/Aemon-Suite-VST3.zip" -OutFile $zip -UseBasicParsing
}
if (-not $zip -or -not (Test-Path $zip)) { throw "give -zip <file> or -latest" }

Add-Type -AssemblyName System.IO.Compression.FileSystem
$z = [IO.Compression.ZipFile]::OpenRead((Resolve-Path $zip).Path)
try { $entries = @($z.Entries | ForEach-Object { $_.FullName -replace '\\', '/' }) } finally { $z.Dispose() }
if ($tmp) { Remove-Item $tmp -Recurse -Force }

$found = @($entries | ForEach-Object { if ($_ -match '^([^/]+)\.vst3/') { $matches[1] } } | Sort-Object -Unique)
$bad = 0
foreach ($n in $expected) {
  $bin = "$n.vst3/Contents/x86_64-win/$n.vst3"
  $ok = $entries -contains $bin
  "{0,-5} {1}" -f $(if ($ok) { "OK" } else { "MISS" }), $(if ($ok) { $n } else { "$n (no $bin)" })
  if (-not $ok) { $bad++ }
}
foreach ($n in $found) { if ($expected -notcontains $n) { "EXTRA $n (not built by this repository)"; $bad++ } }
"{0} of {1} plugins in {2}" -f ($expected.Count - @($expected | Where-Object { $entries -notcontains "$_.vst3/Contents/x86_64-win/$_.vst3" }).Count), $expected.Count, (Split-Path $zip -Leaf)
if ($bad) { exit 1 }
