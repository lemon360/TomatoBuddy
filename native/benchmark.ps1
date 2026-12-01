param([int]$WarmupSeconds=5,[int]$SampleSeconds=10,[string]$Filter="",[string]$Output="$PSScriptRoot/../release/native/benchmark.json")
$ErrorActionPreference='Stop'
$projectRoot=[IO.Path]::GetFullPath("$PSScriptRoot/..")
$native="$projectRoot/release/native/TomatoBuddy.exe"
$cases=@(
 @{Name='WPF original window idle';Path="$projectRoot/release/v1.3.2/TomatoBuddy.exe";Arguments=@()},
 @{Name='WPF optimized window idle';Path="$projectRoot/release/wpf-optimized/TomatoBuddy.exe";Arguments=@()},
 @{Name='WPF optimized tray idle';Path="$projectRoot/release/wpf-optimized/TomatoBuddy.exe";Arguments=@('--tray')},
 @{Name='Native window idle';Path=$native;Arguments=@('--benchmark','--visible')},
 @{Name='Native tray counting';Path=$native;Arguments=@('--benchmark','--tray','--start')},
 @{Name='Native warm tray counting';Path=$native;Arguments=@('--benchmark','--visible','--warm-tray','--start')},
 @{Name='Native dance break';Path=$native;Arguments=@('--benchmark','--tray','--rest=Dance')}
)
if (Get-Process TomatoBuddy -ErrorAction SilentlyContinue) { throw 'Close TomatoBuddy before comparing versions.' }
$results=@()
foreach($case in $cases) {
 if($Filter -and $case.Name -notmatch $Filter){continue}
 $startOptions=@{FilePath=$case.Path;WorkingDirectory=(Split-Path $case.Path);WindowStyle='Hidden';PassThru=$true}
 if($case.Arguments.Count){$startOptions.ArgumentList=$case.Arguments}
 $process=Start-Process @startOptions
 try {
  Start-Sleep -Seconds $WarmupSeconds
  $process.Refresh()
  if($process.HasExited){throw "Exited early: $($case.Name)"}
  $cpu=$process.TotalProcessorTime.TotalMilliseconds
  $watch=[Diagnostics.Stopwatch]::StartNew()
  $working=@();$committed=@()
  for($i=0;$i -lt $SampleSeconds;$i++){Start-Sleep -Seconds 1;$process.Refresh();$working+=$process.WorkingSet64;$committed+=$process.PrivateMemorySize64}
  $used=$process.TotalProcessorTime.TotalMilliseconds-$cpu
  $record=[pscustomobject]@{Case=$case.Name;WarmupSeconds=$WarmupSeconds;SampleSeconds=$watch.Elapsed.TotalSeconds;WorkingSetMiB=[Math]::Round(($working|Measure-Object -Average).Average/1MB,2);PrivateCommitMiB=[Math]::Round(($committed|Measure-Object -Average).Average/1MB,2);CpuSingleCorePercent=[Math]::Round($used/$watch.Elapsed.TotalMilliseconds*100,3);CpuWholeMachinePercent=[Math]::Round($used/$watch.Elapsed.TotalMilliseconds*100/[Environment]::ProcessorCount,3);LogicalProcessors=[Environment]::ProcessorCount}
  $results+=$record;$record|ConvertTo-Json -Compress|Write-Output
 } finally {if(-not $process.HasExited){Stop-Process -Id $process.Id};$process.Dispose()}
}
$results|ConvertTo-Json|Set-Content -LiteralPath $Output -Encoding utf8
