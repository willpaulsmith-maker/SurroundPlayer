Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$A = [System.Windows.Automation.AutomationElement]; $T = [System.Windows.Automation.TreeScope]
$exe = Get-Item app\SurroundPlayer.exe; $d = "$PWD\u"; New-Item -ItemType Directory $d | Out-Null
[IO.File]::WriteAllText("$d\settings.json", '{"upmixMode":2,"upmixVideo":true,"ac3Enabled":true}')
$env:SURROUND_DATA_DIR = $d; $env:SURROUND_DEBUG = "$d\log.txt"; $env:SP_DUMP = "$d\out.bin"
function Show($when) {
  "==== $when"
  foreach ($b in $w.FindAll($T::Descendants, (New-Object System.Windows.Automation.PropertyCondition($A::ControlTypeProperty, [System.Windows.Automation.ControlType]::ComboBox)))) {
    try { $s = $b.GetCurrentPattern([System.Windows.Automation.SelectionPattern]::Pattern).Current.GetSelection(); "combo '$($b.Current.Name)' = '$(($s | ForEach-Object { $_.Current.Name }) -join ',')' enabled $($b.Current.IsEnabled)" } catch { "combo '$($b.Current.Name)' ?" } }
  foreach ($x in $w.FindAll($T::Descendants, (New-Object System.Windows.Automation.PropertyCondition($A::ControlTypeProperty, [System.Windows.Automation.ControlType]::Text)))) { if ($x.Current.Name -match 'upmix|comes back|Dialogue locked|Surround level') { "text '$($x.Current.Name)'" } }
  foreach ($x in $w.FindAll($T::Descendants, (New-Object System.Windows.Automation.PropertyCondition($A::ControlTypeProperty, [System.Windows.Automation.ControlType]::Slider)))) { if ($x.Current.Name -eq 'Surround level') { "slider 'Surround level' shown" } }
  "saved: $((Select-String -Path "$d\settings.json" -Pattern '"upmixMode"').Line.Trim())"
}
$p = Start-Process $exe.FullName -ArgumentList "`"$PWD\ci\m51_front.flac`" `"$PWD\ci\mix.flac`"" -PassThru; $null = $p.Handle
for ($i = 0; $i -lt 60; $i++) { Start-Sleep 1; if ((Test-Path "$d\log.txt") -and (Select-String -Path "$d\log.txt" -Pattern 'playing=True' -Quiet)) { break } }
$w = $A::RootElement.FindFirst($T::Children, (New-Object System.Windows.Automation.PropertyCondition($A::ProcessIdProperty, $p.Id)))
$btns = $w.FindAll($T::Descendants, (New-Object System.Windows.Automation.PropertyCondition($A::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button)))
$sb = $btns | Where-Object { $_.Current.Name -like 'Settings*' -or $_.Current.HelpText -like 'Settings*' -or $_.Current.AutomationId -like '*etting*' } | Select-Object -First 1
if (-not $sb) { $sb = $btns | Where-Object { $_.Current.BoundingRectangle.Y -lt $w.Current.BoundingRectangle.Y + 90 -and $_.Current.AutomationId -notin 'Close','Minimize','Maximize' } | Sort-Object { -$_.Current.BoundingRectangle.X } | Select-Object -First 1 }
$sb.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke(); Start-Sleep 3
Show '5.1 track'
Start-Sleep 24
Show 'stereo track, dialog still open'
Get-Content "$d\log.txt" | Select-String '^\[app\]' | ForEach-Object Line | Select-Object -Index 2,30
"alive $(-not $p.HasExited)"; if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
