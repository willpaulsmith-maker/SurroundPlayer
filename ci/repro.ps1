Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$A = [System.Windows.Automation.AutomationElement]; $T = [System.Windows.Automation.TreeScope]
function Find($root, $name, $type) {
  $c = New-Object System.Windows.Automation.PropertyCondition($A::NameProperty, $name)
  foreach ($e in $root.FindAll($T::Descendants, $c)) { if (-not $type -or $e.Current.ControlType.ProgrammaticName -like "*$type") { return $e } }
}
$exe = Get-ChildItem app -Filter *.exe -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $exe) {
  New-Item -ItemType Directory app | Out-Null
  curl.exe -sSL -o app\SurroundPlayer.exe https://github.com/willpaulsmith-maker/SurroundPlayer/raw/releases/Windows/SurroundPlayer-1.9.0-windows-x64.exe
  $exe = Get-Item app\SurroundPlayer.exe
}
$n = 0
$cases = @(
  @{ file='mix.flac'; set='{"ac3Enabled":false}' },
  @{ file='mix.flac'; set='{"ac3Enabled":false,"vocalEnabled":true,"vocalAmountPct":100}' },
  @{ file='mix.flac'; set='{"ac3Enabled":false,"vocalEnabled":true,"vocalAmountPct":100,"loudEnabled":true,"loudFollowVolume":true,"vinylEnabled":true,"visualizerEnabled":true}' },
  @{ file='film.ac3'; set='{"vocalEnabled":true,"vocalAmountPct":100}' })
foreach ($k in $cases) {
  $n++; "==================== case $n $($k.file) $($k.set)"
  $d = "$PWD\data$n"; New-Item -ItemType Directory $d | Out-Null
  [IO.File]::WriteAllText("$d\settings.json", $k.set)
  $env:SURROUND_DATA_DIR = $d; $env:SURROUND_DEBUG = "$d\log.txt"
  $t0 = Get-Date
  $p = Start-Process $exe.FullName -ArgumentList "`"$PWD\ci\$($k.file)`"" -PassThru
  Start-Sleep 25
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
      } catch { "UI error: $_" }
      Start-Sleep 5
    }
  }
  if ($p.HasExited) { "*** EXITED code 0x$('{0:X8}' -f $p.ExitCode)" } else { 'still running'; "responding $($p.Responding)"; Stop-Process -Id $p.Id -Force }
  Start-Sleep 2
  Get-WinEvent -FilterHashtable @{LogName='Application'; StartTime=$t0} -ErrorAction SilentlyContinue | Where-Object { $_.ProviderName -in 'Application Error','.NET Runtime','Windows Error Reporting' } | ForEach-Object { "EVENT $($_.ProviderName): $($_.Message)" }
  '-- settings'; Select-String -Path "$d\settings.json" -Pattern 'vocal' | ForEach-Object Line
  '-- log'; if (Test-Path "$d\log.txt") { $l = Get-Content "$d\log.txt"; $l | Select-Object -First 45; '...'; $l | Select-Object -Last 25 }
}
