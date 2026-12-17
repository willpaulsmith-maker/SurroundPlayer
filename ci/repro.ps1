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
$cases = @()
foreach ($f in 'film51.mkv','film51a.mp4','film20.mp4','mix.flac') { foreach ($mk in 'upmix','random','fast') { foreach ($du in "$PWD\app.spdif",'') {
  $cases += @{ file=$f; mk=$mk; du=$du; set='{"upmixMode":1,"upmixVideo":true,"vocalEnabled":true}' } } } }
foreach ($k in $cases) {
  $n++; "==================== case $n $($k.file) $($k.mk) $(if ($k.du) {'bitstream'} else {'sound card'})"
  $d = "$PWD\data$n"; New-Item -ItemType Directory $d | Out-Null
  [IO.File]::WriteAllText("$d\settings.json", $k.set)
  $env:SURROUND_DATA_DIR = $d; $env:SURROUND_DEBUG = "$d\log.txt"; $env:SP_MONKEY = $k.mk; $env:SP_DUMP = $k.du
  $p = Start-Process $exe.FullName -ArgumentList "`"$PWD\ci\$($k.file)`"" -PassThru; $null = $p.Handle
  $t = 0; $bad = 0
  while ($t -lt 30 -and -not $p.HasExited) { Start-Sleep 1; $t++; $p.Refresh(); if ($t -gt 12 -and -not $p.Responding) { $bad++ } }
  if ($p.HasExited) { "*** EXITED code 0x$('{0:X8}' -f $p.ExitCode)"; Start-Sleep 4 }
  elseif ($bad -gt 5) { "*** HUNG ($bad s not responding)"; if (Test-Path $cdb) { & $cdb -pv -p $p.Id -y "$PWD\.build\win-release" -c "~*kn 14;q" 2>&1 | Select-String 'playercore|^ *[.#]? *[0-9]+ +Id|ntdll!Nt|d3d11|dxgi' | Select-Object -First 70 | ForEach-Object Line }; Stop-Process -Id $p.Id -Force }
  else { "ok"; Stop-Process -Id $p.Id -Force }
  Dumps
  $l = Get-Content "$d\log.txt"; "steps: $(($l | Select-String ': done').Count)"; $l | Select-String UNHANDLED | Select-Object -First 3 | ForEach-Object Line
  if ($p.HasExited -or $bad) { $l | Select-Object -Last 4 }; ($l | Select-String '^\[app\]' | Select-Object -Last 1).Line
}
