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
"==================== engine on Windows"
$pd = '.build\win-release\pcdump.exe'
foreach ($m in 'ci\mix.flac','ci\film.ac3') { foreach ($a in '--pcm','--mc-pcm','--mc-pcm --upmix','--upmix','--dts --upmix','--no-passthrough','--dts --no-passthrough') {
  foreach ($v in '--vocal 0','--vocal 100','--vocal 100 --vocal-toggle-ms 7') {
    $p = Start-Process $pd -ArgumentList "$m o.raw $a $v" -NoNewWindow -PassThru -RedirectStandardOutput out.txt -RedirectStandardError err.txt; $null = $p.Handle
    if (-not $p.WaitForExit(90000)) { "HANG $m $a $v"; $p.Kill() } elseif ($p.ExitCode) { "CRASH 0x$('{0:X8}' -f $p.ExitCode) $m $a $v"; Get-Content err.txt | Select-Object -Last 3 } } } }
Dumps
$exe = Get-Item app\SurroundPlayer.exe
$n = 0
$env:SP_DUMP = "$PWD\app.spdif"
$cases = @(
  @{ file='mix.flac'; set='{"upmixMode":1,"upmixVideo":true}' },
  @{ file='mix.flac'; set='{"upmixMode":1,"loudEnabled":true,"loudFollowVolume":true,"vinylEnabled":true,"visualizerEnabled":true}' },
  @{ file='film.ac3'; set='{}' },
  @{ file='film.ac3'; set='{"ac3Passthrough":false,"loudEnabled":true}' },
  @{ file='mix.flac'; set='{"upmixMode":1,"multichannelPcm":true}' })
foreach ($k in $cases) {
  $n++; "==================== case $n $($k.file) $($k.set)"
  $d = "$PWD\data$n"; New-Item -ItemType Directory $d | Out-Null
  [IO.File]::WriteAllText("$d\settings.json", $k.set)
  $env:SURROUND_DATA_DIR = $d; $env:SURROUND_DEBUG = "$d\log.txt"
  $t0 = Get-Date
  $p = Start-Process $exe.FullName -ArgumentList "`"$PWD\ci\$($k.file)`"" -PassThru
  Start-Sleep 14
  if (-not $p.HasExited) {
    $p.Refresh()
    $cond = New-Object System.Windows.Automation.PropertyCondition($A::ProcessIdProperty, $p.Id)
    $w = $A::RootElement.FindFirst($T::Children, $cond)
    if (-not $w) { 'no window' } else {
      $btns = $w.FindAll($T::Descendants, (New-Object System.Windows.Automation.PropertyCondition($A::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button)))
      if ($n -eq 1) { foreach ($b in $btns) { "button '$($b.Current.Name)' id '$($b.Current.AutomationId)' help '$($b.Current.HelpText)' x $([int]$b.Current.BoundingRectangle.X)" } }
      $sb = $btns | Where-Object { $_.Current.Name -like 'Settings*' -or $_.Current.HelpText -like 'Settings*' -or $_.Current.AutomationId -like '*etting*' } | Select-Object -First 1
      if (-not $sb) { $sb = $btns | Where-Object { $_.Current.BoundingRectangle.Y -lt $w.Current.BoundingRectangle.Y + 90 -and $_.Current.AutomationId -notin 'Close','Minimize','Maximize' } | Sort-Object { -$_.Current.BoundingRectangle.X } | Select-Object -First 1; "guessing button id '$($sb.Current.AutomationId)'" }
      try {
        $sb.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke(); Start-Sleep 3
        $cb = Find $w 'Vocal enhancement' 'CheckBox'; $sl = Find $w 'Amount' 'Slider'
        "checkbox $([bool]$cb) slider $([bool]$sl)"
        if ($cb) {
          $tp = $cb.GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern)
          for ($i = 0; $i -lt 6; $i++) { if ($p.HasExited) { break }; $tp.Toggle(); Start-Sleep -Milliseconds 700; "toggle -> $($tp.Current.ToggleState)" }
          if ($tp.Current.ToggleState -ne 'On') { $tp.Toggle() }
        }
        if ($sl) {
          $rv = $sl.GetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern)
          foreach ($v in 0,5,25,50,75,100,30,0,100) { if ($p.HasExited) { break }; $rv.SetValue($v); Start-Sleep -Milliseconds 400; "amount $v" }
        }
        $rnd = New-Object Random 7
        $CT = [System.Windows.Automation.ControlType]
        for ($round = 0; $round -lt 60 -and -not $p.HasExited; $round++) {
          $els = @($w.FindAll($T::Descendants, (New-Object System.Windows.Automation.PropertyCondition($A::ControlTypeProperty, $(if ($round % 3) { $CT::Slider } else { $CT::CheckBox })))))
          if (-not $els.Count) { continue }
          $e = $els[$rnd.Next($els.Count)]; $nm = $e.Current.Name
          try {
            if ($round % 3) { $q = $e.GetCurrentPattern([System.Windows.Automation.RangeValuePattern]::Pattern); $x = $q.Current.Minimum + $rnd.NextDouble() * ($q.Current.Maximum - $q.Current.Minimum); "  $round slider '$nm' -> $([int]$x)"; $q.SetValue($x) }
            else { "  $round check '$nm'"; $e.GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern).Toggle() }
          } catch { "  ($($_.Exception.Message))" }
          Start-Sleep -Milliseconds 300
        }
      } catch { "UI error: $_" }
      Start-Sleep 5
    }
  }
  if ($p.HasExited) { "*** EXITED code 0x$('{0:X8}' -f $p.ExitCode)" } else { 'still running'; "responding $($p.Responding)"; Stop-Process -Id $p.Id -Force }
  Start-Sleep 4
  Dumps
  Get-WinEvent -FilterHashtable @{LogName='Application'; StartTime=$t0} -ErrorAction SilentlyContinue | Where-Object { $_.ProviderName -in 'Application Error','.NET Runtime','Windows Error Reporting' } | ForEach-Object { "EVENT $($_.ProviderName): $($_.Message)" }
  '-- settings'; Select-String -Path "$d\settings.json" -Pattern 'vocal' | ForEach-Object Line
  '-- log'; if (Test-Path "$d\log.txt") { $l = Get-Content "$d\log.txt"; $l | Select-Object -First 0; $l | Select-Object -Last 6 }
}
