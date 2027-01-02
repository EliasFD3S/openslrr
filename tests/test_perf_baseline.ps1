#Requires -Version 5.1
# Exercise the Windows benchmark launcher without a game or graphics device.
$ErrorActionPreference = 'Stop'
$path = Join-Path $PSScriptRoot '../scripts/perf_baseline.ps1'
$tokens = $errors = $null
$ast = [Management.Automation.Language.Parser]::ParseFile($path, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw ($errors | Out-String) }
# Only load the helpers. The main script mirrors the private game directory.
foreach ($item in $ast.FindAll({ param($node)
  $node -is [Management.Automation.Language.FunctionDefinitionAst]
}, $false)) {
  . ([scriptblock]::Create($item.Extent.Text))
}

$root = Join-Path ([IO.Path]::GetTempPath()) ('openslrr sample ' + [Guid]::NewGuid().ToString('N'))
$save = Join-Path $root 'save/game'
[IO.Directory]::CreateDirectory($save) | Out-Null
$raw = Join-Path $save 'options'
$file = Join-Path $save 'openslrr_options.json'
[IO.File]::WriteAllText($raw, '{"values":[-1,12,1,800,600,1.0]}')
Write-Preset $root 'low'
$video = ([IO.File]::ReadAllText($file) | ConvertFrom-Json).video
if ($video.msaa -ne 0 -or $video.ao_method -ne 0) { throw 'Missing low preset overrides' }
[IO.File]::WriteAllText($file, '{"version":1,"video":{"dynamic_reflections":true},"audio":{"audio_doppler":true}}')
Write-Preset $root 'low'
$settings = [IO.File]::ReadAllText($file) | ConvertFrom-Json
if ($settings.video.dynamic_reflections -isnot [bool] -or $settings.video.dynamic_reflections -or
    !$settings.audio.audio_doppler -or [IO.File]::ReadAllText($raw) -cne '{"values":[-1,12,1,1920,1080,1.0]}') {
  throw 'Repeated low preset changed unrelated settings or save types'
}

# The number of wall-clock windows before a fixed drive varies with the host.
$csv = Join-Path $root 'drive.csv'
$header = 'second,frames,frame_avg_ms,phase'
foreach ($warmup in 0, 1, 4) {
  $lines = @($header)
  for ($i = 1; $i -le $warmup; ++$i) { $lines += "$i,60,99,session" }
  $lines += '1,60,7,drive'
  [IO.File]::WriteAllLines($csv, [string[]]$lines)
  $drive = @(Read-DriveSamples $csv 1)
  if ($drive.Count -ne 1 -or $drive[0].frame_avg_ms -ne '7') { throw "Wrong drive at warmup $warmup" }
}
[IO.File]::AppendAllText($csv, "2,60,9,drive`n")
$drive = @(Read-DriveSamples $csv)
if ($drive.Count -ne 2 -or $drive[1].frame_avg_ms -ne '9') { throw 'Missing final replay window' }
# 120 frames in 960 ms, including both the 7 ms and the 9 ms window.
if ((Get-DriveFps $drive) -ne 125) { throw 'Wrong drive throughput' }
$mixed = @('second,frames,frame_avg_ms,fps', '1,60,5.005,199.80', '2,60,20.005,49.99') | ConvertFrom-Csv
if ((Get-DriveFps $mixed) -ne 79.97) { throw 'Drive FPS must use frame times before summary rounding' }
$stock = @(Get-DriveArguments '' '' 40)
if (($stock -join ' ') -ne '--spawn-car cars/racers/Baiern.rpk:0x6 --bench-drive 40') {
  throw 'The default bench must still spawn the stock car'
}
$full = @(Get-DriveArguments '' $csv 0)
if ($full -contains '--bench-drive' -or $full -contains '--bench-realtime') {
  throw 'A full replay keeps its duration and fixed clock'
}
$timed = @(Get-DriveArguments 'save\carrer\Test 1\' $csv 25 -Realtime)
if (($timed -join '|') -ne "--bench-career|save/carrer/Test 1|--replay-path|$csv|--bench-drive|25|--bench-realtime") {
  throw 'Wrong timed career arguments'
}
[IO.File]::WriteAllLines($csv, [string[]]@($header, '1,100,10,drive', '2,50,20,drive'))
$drive = @(Read-DriveSamples $csv 3 -Realtime)
if ($drive.Count -ne 2 -or (Get-DriveFps $drive) -ne 75) { throw 'Realtime windows must be weighted by frames' }
if ([math]::Round((Get-FrameMean $drive 'frame_avg_ms'), 2) -ne 13.33) { throw 'Wrong realtime average' }
foreach ($career in 'C:\live', '..\save\carrer\live', 'save/carrer/..') {
  $failed = $false
  try { Get-DriveArguments $career '' 5 | Out-Null } catch { $failed = $true }
  if (!$failed) { throw "Not a relative game career: $career" }
}
foreach ($last in '1,0,99,drive', '2,42,22,drive') {
  [IO.File]::WriteAllLines($csv, [string[]]@($header, $last))
  $failed = $false
  try { Read-DriveSamples $csv -Realtime | Out-Null } catch { $failed = $true }
  if (!$failed) { throw "Invalid realtime drive accepted for $last" }
}
foreach ($last in '1,60,99,session', '1,59,7,drive', '2,60,7,drive') {
  [IO.File]::WriteAllLines($csv, [string[]]@($header, $last))
  $failed = $false
  try { Read-DriveSamples $csv 1 | Out-Null } catch { $failed = $true }
  if (!$failed) { throw "Invalid drive accepted for $last" }
}
[IO.File]::WriteAllLines($csv, [string[]]@('second,frames,frame_avg_ms', '1,20,99', '1,60,7', '2,60,9'))
$legacy = @(Read-DriveSamples $csv 3)
if ($legacy.Count -ne 2 -or $legacy[0].frame_avg_ms -ne '7') { throw 'Wrong legacy drive windows' }

# A failed final capture can leave both a CSV and the completion message.
$probe = Join-Path $root 'drive sample.cmake'
[IO.File]::WriteAllText($probe, @'
if(NOT "$ENV{SLRR_FRAME_TRACE}" MATCHES "sample-host.csv$" OR NOT "$ENV{BGFX_VK_FRAME_LOG}" MATCHES "sample-vk.csv$")
  message(FATAL_ERROR "missing per-run trace paths")
endif()
if(NOT MODE STREQUAL "interrupted")
  message(STATUS "[bench] drive done")
endif()
if(MODE STREQUAL "failed")
  message(FATAL_ERROR "capture failed")
endif()
'@)
$cmake = (Get-Command cmake -CommandType Application | Select-Object -First 1).Path
$PSDefaultParameterValues['Start-Process:WindowStyle'] = 'Hidden'
$hostTrace = $env:SLRR_FRAME_TRACE
$vkTrace = $env:BGFX_VK_FRAME_LOG
foreach ($mode in 'complete', 'failed', 'interrupted') {
  $reason = $null
  try {
    Invoke-BenchmarkHost $cmake @("-DMODE=$mode", '-P', $probe) 0 'probe' "$root/$mode.out" "$root/$mode.err" "$root/sample"
  } catch { $reason = $_.Exception.Message }
  if ($hostTrace -ne $env:SLRR_FRAME_TRACE -or $vkTrace -ne $env:BGFX_VK_FRAME_LOG) {
    throw "Leaked trace settings after $mode"
  }
  if ($mode -eq 'complete' -and $reason) { throw $reason }
  if ($mode -eq 'failed' -and $reason -notlike 'probe failed (exit 1)*') { throw "Expected exit 1. Got $reason" }
  if ($mode -eq 'interrupted' -and $reason -notlike 'probe failed (exit 0)*') { throw "Expected unfinished drive. Got $reason" }
}
Write-Host "PASS Windows benchmark presets, drive windows, paths with spaces and incomplete runs in $root"
