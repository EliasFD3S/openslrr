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

# A failed final capture can leave both a CSV and the completion message.
$probe = Join-Path $root 'drive sample.cmake'
[IO.File]::WriteAllText($probe, @'
if(NOT MODE STREQUAL "interrupted")
  message(STATUS "[bench] drive done")
endif()
if(MODE STREQUAL "failed")
  message(FATAL_ERROR "capture failed")
endif()
'@)
$cmake = (Get-Command cmake -CommandType Application | Select-Object -First 1).Path
$PSDefaultParameterValues['Start-Process:WindowStyle'] = 'Hidden'
foreach ($mode in 'complete', 'failed', 'interrupted') {
  $reason = $null
  try {
    Invoke-BenchmarkHost $cmake @("-DMODE=$mode", '-P', $probe) 0 'probe' "$root/$mode.out" "$root/$mode.err"
  } catch { $reason = $_.Exception.Message }
  if ($mode -eq 'complete' -and $reason) { throw $reason }
  if ($mode -eq 'failed' -and $reason -notlike 'probe failed (exit 1)*') { throw "Expected exit 1. Got $reason" }
  if ($mode -eq 'interrupted' -and $reason -notlike 'probe failed (exit 0)*') { throw "Expected unfinished drive. Got $reason" }
}
Write-Host "PASS Windows benchmark presets, paths with spaces and incomplete runs in $root"
