param([string]$App="$PSScriptRoot/../release/native/TomatoBuddy.exe")
$ErrorActionPreference='Stop'
$exe=[IO.Path]::GetFullPath($App)
foreach($scene in @('None','Plant','Dance','Eyes','Move','Calm','Flow')) {
 $process=Start-Process -FilePath $exe -ArgumentList "--test-rest=$scene" -WorkingDirectory (Split-Path $exe) -WindowStyle Hidden -PassThru
 try {
  if(-not $process.WaitForExit(42000)){throw "Timed out: $scene"}
  if($process.ExitCode -ne 0){throw "Failed: $scene, exit $($process.ExitCode)"}
  Write-Output "PASS native integration: $scene"
 } finally {if(-not $process.HasExited){Stop-Process -Id $process.Id};$process.Dispose()}
}
