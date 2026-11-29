# Builds docs/Surround_Player_Manual.pdf from docs/manual/manual.html with Edge (headless).
# The screenshots in docs/manual/images are taken by hand; docs/manual/images/loudness-curves.png
# is drawn from the filter's own target curves.
#   powershell -ExecutionPolicy Bypass -File scripts\make_manual.ps1
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$pdf = Join-Path $root "docs\Surround_Player_Manual.pdf"
$edge = @("${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe", "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe") |
        Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $edge) { throw "Microsoft Edge not found" }
$url = "file:///" + ((Join-Path $root "docs\manual\manual.html") -replace "\\", "/")
$profileDir = Join-Path $env:TEMP ("sp-manual-edge-" + [guid]::NewGuid().ToString("N"))
if (Test-Path $pdf) { Remove-Item $pdf -Force }
$p = Start-Process $edge -ArgumentList "--headless=new", "--disable-gpu", "--no-pdf-header-footer", "--user-data-dir=$profileDir",
                                       "--print-to-pdf=$pdf", $url -PassThru -Wait
Remove-Item -Recurse -Force $profileDir -ErrorAction SilentlyContinue
if (-not (Test-Path $pdf)) { throw "Edge didn't write the PDF" }
"manual: $pdf ($([math]::Round((Get-Item $pdf).Length / 1KB)) KB)"
