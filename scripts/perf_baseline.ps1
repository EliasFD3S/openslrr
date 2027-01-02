<#
.SYNOPSIS
  Runs the Valo City benchmark drive over a matrix of scenes, CPU profiles and
  graphics presets, and summarises the --perf-log CSVs (#358).

.DESCRIPTION
  Each run uses a private copy of the game root (the benchmark rewrites
  save/game/options on exit). CPU profiles restrict the process affinity,
  which the job pool honours (src/platform/job_system.cpp:logical_processors),
  to approximate weaker CPUs on a hybrid Intel desktop:
    all   every logical processor
    p4    4 performance cores with Hyper-Threading (logical CPUs 0-7)
    e4    4 efficiency cores, no Hyper-Threading (logical CPUs 16-19 on an
          8P+8E part such as the i7-13700K)
  Graphics presets:
    saved the options already in the source root
    low   1920x1080, no MSAA, no AO, low shadows, no dynamic reflections or
          volumetric clouds
  Single-setting variants of saved, for the GPU pass costs (#362):
    msaa4  MSAA 4x            noao    AO off
    hard   shadow smoothing 0 norefl  dynamic reflections off
    skylow sky quality low (#612)
  The renderer is Vulkan since #714; builds before it ran Direct3D 11, so the
  same command compares the two. -Shots also saves a window capture every
  10 s of each run under <Out>\shots-<run>, to compare builds' images.
  Only complete 60-frame drive windows enter the averages.
  -Weather picks the starting weather of builds since #612.
  -Traffic sets the city traffic density (0 none, 1 the options' maximum).

.EXAMPLE
  powershell -File scripts\perf_baseline.ps1 -SourceRoot game -Out assets\validation\perf-baseline\run1
#>
param(
  [Parameter(Mandatory)] [string] $SourceRoot,
  [Parameter(Mandatory)] [string] $Out,
  [string] $Exe = "build\Release\slrr_host.exe",
  [string[]] $Scenes = @("day", "night"),
  [string[]] $Cpus = @("all", "p4", "e4"),
  [string[]] $Presets = @("saved", "low"),
  [int] $DriveSeconds = 40,
  # A --record-path recording to replay instead of the straight
  # full-throttle drive; the drive then lasts the recording.
  [string] $ReplayPath = "",
  [int] $Seed = 3,
  # Starting weather (#612): clear, few, scattered, broken, overcast, mist or
  # fog; empty keeps the build's default (and works with builds before #612).
  [string] $Weather = "",
  # City traffic density (java.util.Config.trafficDensity, --bench-traffic);
  # negative keeps the saved options' value (0 in the stock save: no traffic).
  [double] $Traffic = -1,
  [switch] $Shots
)
$ErrorActionPreference = "Stop"
# powershell -File passes "day,night" as one string: split it here.
$Scenes = @($Scenes | ForEach-Object { $_ -split "," })
$Cpus = @($Cpus | ForEach-Object { $_ -split "," })
$Presets = @($Presets | ForEach-Object { $_ -split "," })
$hours = @{ day = 13; night = 22 }
$masks = @{ all = 0; p4 = 0xFF; e4 = 0xF0000 }
$exe = (Resolve-Path -LiteralPath $Exe).Path
New-Item -ItemType Directory -Force $Out | Out-Null
$out = (Resolve-Path -LiteralPath $Out).Path
$work = Join-Path (Split-Path $exe) "perf-roots"

# Host graphics settings may be absent before the first options change.
# Only override the requested keys in this preset's disposable game copy.
function Set-Options([string] $root, [hashtable] $set) {
  $file = Join-Path $root "save\game\openslrr_options.json"
  if ([IO.File]::Exists($file)) {
    $options = [IO.File]::ReadAllText($file) | ConvertFrom-Json
  } else {
    [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($file)) | Out-Null
    $options = [pscustomobject]@{ version = 1 }
  }
  if ($null -eq $options.video) {
    $options | Add-Member -NotePropertyName video -NotePropertyValue ([pscustomobject]@{}) -Force
  }
  foreach ($key in $set.Keys) {
    $value = $set[$key]
    if ($options.video.$key -is [bool]) { $value = [bool]$value }
    $options.video | Add-Member -NotePropertyName $key -NotePropertyValue $value -Force
  }
  [IO.File]::WriteAllText($file, ($options | ConvertTo-Json -Depth 8))
}

function Write-Preset([string] $root, [string] $preset) {
  if ($preset -eq "saved") { return }
  $variants = @{ msaa4 = @{ msaa = 2 }; noao = @{ ao_method = 0 }; hard = @{ shadow_smoothing = 0 };
                 norefl = @{ dynamic_reflections = 0 }; skylow = @{ sky_quality = 0 } }
  if ($variants.ContainsKey($preset)) { Set-Options $root $variants[$preset]; return }
  if ($preset -ne "low") { throw "unknown preset $preset" }
  $raw = Join-Path $root "save\game\options"
  # values[3] and values[4] are the resolution. Edit the text, not the parsed
  # JSON: in a values list 1.0 is a float and 1 an int, and a JSON round trip
  # would turn one into the other.
  $text = [IO.File]::ReadAllText($raw)
  $resolution = '("values":\s*\[\s*-?\d+,\s*-?\d+,\s*-?\d+,\s*)\d+(,\s*)\d+'
  if ($text -notmatch $resolution) { throw "resolution not found in $raw" }
  [IO.File]::WriteAllText($raw, ($text -replace $resolution, '${1}1920${2}1080'))
  Set-Options $root @{ msaa = 0; ao_method = 0; shadow_quality = 0; shadow_smoothing = 0;
                       dynamic_reflections = 0; volumetric_clouds = 0 }
}

function Invoke-BenchmarkHost([string] $exe, [string[]] $parameters, [IntPtr] $mask,
                              [string] $name, [string] $stdout, [string] $stderr) {
  # Children inherit the affinity, so the pool sees it from the start.
  $me = [Diagnostics.Process]::GetCurrentProcess()
  $fullMask = $me.ProcessorAffinity
  try {
    if ($mask -ne [IntPtr]::Zero) { $me.ProcessorAffinity = $mask }
    # Start-Process joins the array with spaces. Quote each argument so
    # the host receives the complete game, replay, CSV and capture paths.
    $p = Start-Process -FilePath $exe -WorkingDirectory (Split-Path $exe) -PassThru `
      -RedirectStandardOutput $stdout -RedirectStandardError $stderr `
      -ArgumentList ($parameters | ForEach-Object { '"{0}"' -f $_ })
    # Retain the exit code of a short-lived process in Windows PowerShell.
    $null = $p.Handle
  } finally {
    if ($mask -ne [IntPtr]::Zero) { $me.ProcessorAffinity = $fullMask }
  }
  if (-not $p.WaitForExit(600000)) { $p.Kill(); throw "$name timed out" }
  $p.WaitForExit()  # Drain redirected output.
  if ($p.ExitCode -ne 0 -or !(Select-String -LiteralPath $stdout -SimpleMatch "[bench] drive done" -Quiet)) {
    throw "$name failed (exit $($p.ExitCode)). See $stderr and $stdout"
  }
}

function Read-DriveSamples([string] $csv, [int] $expectedSeconds = 0) {
  $samples = @(Import-Csv -LiteralPath $csv)
  if (!$samples.Count) { throw "No performance samples in $csv" }
  $labelled = $samples[0].PSObject.Properties.Name -contains 'phase'
  if ($labelled) {
    $samples = @($samples | Where-Object { $_.phase -eq 'drive' })
    if ($expectedSeconds -gt 0 -and $samples.Count -ne $expectedSeconds) {
      throw "Expected $expectedSeconds drive windows in $csv, found $($samples.Count)"
    }
  } else {
    # Older hosts reset the second counter at the drive but lack phase labels.
    # They can omit the last window, so only report the samples they wrote.
    Write-Warning "Legacy profile in $csv. Using the last sequence of complete drive windows."
    $first = $samples.Count - 1
    while ($first -gt 0 -and $samples[$first].second -ne '1') { --$first }
    $samples = @($samples[$first..($samples.Count - 1)])
  }
  if (!$samples.Count) { throw "No complete drive windows in $csv" }
  for ($i = 0; $i -lt $samples.Count; ++$i) {
    if ([int]$samples[$i].second -ne ($i + 1) -or [int]$samples[$i].frames -ne 60) {
      throw "Invalid fixed-step drive window in $csv at second $($i + 1)"
    }
  }
  return $samples
}

function Get-DriveFps([object[]] $samples) {
  # Equal frame counts can take very different amounts of wall time.
  $frames = 0
  $elapsedMs = 0.0
  foreach ($sample in $samples) {
    $count = [int]$sample.frames
    $ms = [double]::Parse($sample.frame_avg_ms, [Globalization.CultureInfo]::InvariantCulture)
    if (!($ms -gt 0) -or [double]::IsInfinity($ms)) { throw "Invalid frame time at second $($sample.second)" }
    $frames += $count
    $elapsedMs += $count * $ms
  }
  return [math]::Round(1000.0 * $frames / $elapsedMs, 2)
}

$drive = if ($ReplayPath) { @("--replay-path", (Resolve-Path -LiteralPath $ReplayPath).Path) } else { @("--bench-drive", "$DriveSeconds") }
$expectedSeconds = if ($ReplayPath) { 0 } else { $DriveSeconds }
if ($Weather) { $drive += @("--weather", $Weather) }
if ($Traffic -ge 0) { $drive += @("--bench-traffic", $Traffic.ToString([Globalization.CultureInfo]::InvariantCulture)) }
$rows = @()
foreach ($preset in $Presets) {
  $root = Join-Path $work $preset
  robocopy (Resolve-Path -LiteralPath $SourceRoot).Path $root /MIR /NFL /NDL /NJH /NJS /NP /R:1 /W:1 | Out-Null
  if ($LASTEXITCODE -ge 8) { throw "Cannot prepare benchmark game in $root (robocopy $LASTEXITCODE)" }
  Write-Preset $root $preset
  foreach ($scene in $Scenes) {
    foreach ($cpu in $Cpus) {
      $name = "$scene-$cpu-$preset"
      $extra = @()
      if ($Shots) {
        $shotDir = Join-Path $out "shots-$name"
        New-Item -ItemType Directory -Force $shotDir | Out-Null
        $extra += @("--bench-shots", $shotDir)
      }
      $csv = Join-Path $out "$name.csv"
      $stdout = Join-Path $out "$name.out.txt"
      $stderr = Join-Path $out "$name.err.txt"
      Remove-Item -LiteralPath $csv -ErrorAction SilentlyContinue
      $parameters = @("--game", "--window", "--root", $root, "--no-vsync",
        "--spawn-car", "cars/racers/Baiern.rpk:0x6", "--bench-map", "ValoCity",
        "--bench-time", "$($hours[$scene])", "--seed", "$Seed",
        "--perf-log", $csv) + $extra + $drive
      Invoke-BenchmarkHost $exe $parameters $masks[$cpu] $name $stdout $stderr
      $data = @(Read-DriveSamples $csv $expectedSeconds)
      $speed = (Select-String -LiteralPath $stdout -Pattern "\[bench\] t=\S+ speed=(\S+)" |
        Select-Object -Last 1).Matches.Groups[1].Value
      $avg = [ordered]@{ run = $name; end_kmh = $speed; fps = Get-DriveFps $data }
      foreach ($c in @("frame_avg_ms", "frame_p95_ms", "frame_max_ms", "scripts_ms", "physics_ms",
                     "flush_ms", "collect_ms", "collect_batches_ms", "collect_instances_ms", "shadows_ms",
                     "refl_ms", "world_ms", "worker_submit_ms", "present_ms", "render_thread_ms",
                     "gpu_ms", "draws") + @($data[0].PSObject.Properties.Name | Where-Object { $_ -like "gpu_*_ms" })) {
        # Windows PowerShell 5.1: Measure-Object takes no script block, and
        # the CSV fields are strings.
        $sum = 0.0; foreach ($r in $data) { $sum += [double]::Parse($r.$c, [Globalization.CultureInfo]::InvariantCulture) }
        $avg[$c] = if ($data.Count) { [math]::Round($sum / $data.Count, 2) } else { $null }
      }
      $rows += [pscustomobject]$avg
      Write-Host ("{0,-25} {1,6} fps  frame {2,6} ms  flush {3,6}  gpu {4,6}" -f $name, $avg.fps, $avg.frame_avg_ms, $avg.flush_ms, $avg.gpu_ms)
    }
  }
}
$rows | Export-Csv (Join-Path $out "summary.csv") -NoTypeInformation -Encoding utf8
$rows | Format-Table -AutoSize | Out-String -Width 400 | Set-Content (Join-Path $out "summary.txt") -Encoding utf8
