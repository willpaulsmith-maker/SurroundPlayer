Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$A = [System.Windows.Automation.AutomationElement]; $T = [System.Windows.Automation.TreeScope]
function Find($root, $name, $type) {
  $c = New-Object System.Windows.Automation.PropertyCondition($A::NameProperty, $name)
  foreach ($e in $root.FindAll($T::Descendants, $c)) { if (-not $type -or $e.Current.ControlType.ProgrammaticName -like "*$type") { return $e } }
}

# page heap: any read or write outside an allocation stops at once; dumps for cdb
foreach ($x in 'pcdump.exe','SurroundPlayer.exe') {
  $k = "HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\$x"; New-Item $k -Force | Out-Null
  if ($x -eq 'pcdump.exe') { Set-ItemProperty $k GlobalFlag 0x02000000 -Type DWord; Set-ItemProperty $k PageHeapFlags 3 -Type DWord }
}
$ld = 'HKLM:\SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps'; New-Item $ld -Force | Out-Null
New-Item -ItemType Directory dumps | Out-Null
Set-ItemProperty $ld DumpFolder "$PWD\dumps" -Type ExpandString; Set-ItemProperty $ld DumpType 2 -Type DWord
$cdb = "${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\x64\cdb.exe"; "cdb: $(Test-Path $cdb)"
function Dumps { foreach ($f in Get-ChildItem dumps) { "*** DUMP $($f.Name)"; if (Test-Path $cdb) { & $cdb -z $f.FullName -y "$PWD\.build\win-release" -c ".ecxr;kn 40;q" 2>&1 | Select-String -Pattern '^[0-9a-f]{2} |code|rip=|ExceptionCode' | Select-Object -First 45 | ForEach-Object Line }; Remove-Item $f.FullName } }
$exe = Get-Item app\SurroundPlayer.exe
$n = 0
python -m pip install -q numpy imageio-ffmpeg 2>&1 | Select-Object -Last 1
$out = '{"multichannelPcm":true,"upmixMode":1'
$dd  = '{"upmixMode":1,"ac3Enabled":true'
foreach ($c in @('m51_front.flac',$out,0),@('m51_centre.flac',$out,0),@('m51_front.flac',$dd,1),@('film_voice.ac3',$dd,1)) {
  foreach ($v in 'off','on','live') {
    $n++; $d = "$PWD\v$n"; New-Item -ItemType Directory $d | Out-Null
    [IO.File]::WriteAllText("$d\settings.json", $c[1] + $(if ($v -eq 'on') {',"vocalEnabled":true,"vocalAmountPct":100}'} else {',"ac3Passthrough":' + $(if ($v -eq 'off') {'false'} else {'true'}) + '}'}))
    $env:SURROUND_DATA_DIR = $d; $env:SURROUND_DEBUG = "$d\log.txt"; $env:SP_DUMP = "$d\out.bin"; $env:SP_MONKEY = $(if ($v -eq 'live') {'vocalon'} else {''})
    $p = Start-Process $exe.FullName -ArgumentList "`"$PWD\ci\$($c[0])`"" -PassThru; $null = $p.Handle; Start-Sleep 30
    if ($p.HasExited) { "*** EXITED" } else { Stop-Process -Id $p.Id -Force }; Start-Sleep 1
    Set-Variable "d$v" $d
  }
  "==================== $($c[0]) $(if ($c[2]) {'Dolby Digital'} else {'multichannel PCM'})"
  "on from the start:"; python ci\level.py "$doff\out.bin" "$don\out.bin" $c[2]
  if ($c[0] -notlike '*.ac3') { "switched on while playing (4 s):"; python ci\level.py "$doff\out.bin" "$dlive\out.bin" $c[2] }
  foreach ($x in $don,$dlive) { (Get-Content "$x\log.txt" | Select-String '^\[app\]' | Where-Object { $_ -match 'pos=1' } | Select-Object -Last 1).Line }
}
