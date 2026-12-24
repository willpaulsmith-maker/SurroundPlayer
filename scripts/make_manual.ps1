# Builds docs/Surround_Player_Manual.pdf from docs/manual/manual.html with Edge (headless).
#   1. With -App (the packaged exe), fresh Settings screenshots first: the exe's --settings-snapshot
#      renders the dialog's sections (scratch settings in a temp SURROUND_DATA_DIR, never the real
#      ones) into docs/manual/images/settings-*.png. Skipped with a warning if it fails or hangs,
#      keeping the previous pictures. The other screenshots are taken by hand;
#      docs/manual/images/loudness-curves.png is drawn from the filter's own target curves.
#   2. Edge prints the page to PDF.
#   powershell -ExecutionPolicy Bypass -File scripts\make_manual.ps1 [-App build\SurroundPlayer-<ver>-windows-x64.exe]
param([string]$App = "")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$pdf = Join-Path $root "docs\Surround_Player_Manual.pdf"
$img = Join-Path $root "docs\manual\images"

if ($App) {
    $tmp = Join-Path $env:TEMP ("sp-manual-" + [guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Force "$tmp\data" | Out-Null
    $env:SURROUND_DATA_DIR = "$tmp\data"       # never the real settings
    $p = Start-Process $App -ArgumentList "--settings-snapshot", "$tmp\shots" -PassThru
    if (-not $p.WaitForExit(180000)) { $p.Kill(); Write-Warning "settings snapshot timed out: keeping the old screenshots" }
    elseif ($p.ExitCode -ne 0) {
        $why = if (Test-Path "$tmp\shots\error.txt") { Get-Content "$tmp\shots\error.txt" -Raw } else { "exit code $($p.ExitCode)" }
        Write-Warning "settings snapshot failed, keeping the old screenshots: $why"
    } else {
        foreach ($n in "settings-device", "settings-surround", "settings-upmix", "settings-vocals", "settings-loudness", "settings-sync", "chapters") {
            if (Test-Path "$tmp\shots\$n.png") { Copy-Item "$tmp\shots\$n.png" (Join-Path $img "$n.png") -Force; "screenshot: $n" }
        }
    }
    Remove-Item Env:\SURROUND_DATA_DIR
    Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
}

$edge = @("${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe", "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe") |
        Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $edge) { throw "Microsoft Edge not found" }
# the cover names the app's version (SurroundPlayer.csproj)
$html = Join-Path $root "docs\manual\manual.html"
$ver = ([xml](Get-Content (Join-Path $root "Windows\SurroundPlayer\SurroundPlayer.csproj"))).Project.PropertyGroup.Version | Where-Object { $_ } | Select-Object -First 1
if ($ver) {
    $text = [IO.File]::ReadAllText($html)
    $new = [regex]::Replace($text, 'User Manual (\S+) Version [0-9.]+', ('User Manual ${1} Version ' + $ver))
    if ($new -ne $text) { [IO.File]::WriteAllText($html, $new, (New-Object Text.UTF8Encoding $false)) }
}
$url = "file:///" + ($html -replace "\\", "/")
$profileDir = Join-Path $env:TEMP ("sp-manual-edge-" + [guid]::NewGuid().ToString("N"))
if (Test-Path $pdf) { Remove-Item $pdf -Force }
$p = Start-Process $edge -ArgumentList "--headless=new", "--disable-gpu", "--no-pdf-header-footer", "--user-data-dir=$profileDir",
                                       "--print-to-pdf=$pdf", $url -PassThru -Wait
Remove-Item -Recurse -Force $profileDir -ErrorAction SilentlyContinue
if (-not (Test-Path $pdf)) { throw "Edge didn't write the PDF" }
"manual: $pdf ($([math]::Round((Get-Item $pdf).Length / 1KB)) KB)"
