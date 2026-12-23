param(
    [Parameter(Mandatory=$true)][string]$Baseline,
    [Parameter(Mandatory=$true)][string]$Candidate,
    [ValidateRange(3,30)][int]$Runs = 9
)
$ErrorActionPreference = 'Stop'
$versions = [ordered]@{baseline=(Resolve-Path -LiteralPath $Baseline).Path; candidate=(Resolve-Path -LiteralPath $Candidate).Path}
function Invoke-SelfTest([string]$executable, [string]$argument) {
    $start = New-Object Diagnostics.ProcessStartInfo
    $start.FileName = $executable
    $start.Arguments = $argument
    $start.WorkingDirectory = Split-Path -Parent $executable
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $process = [Diagnostics.Process]::Start($start)
    try {
        $null = $process.Handle
        $peak = $null
        while (!$process.WaitForExit(10)) {
            if ($clock.ElapsedMilliseconds -gt 12000) { $process.Kill(); throw "Self-test timed out: $executable" }
            try {
                $process.Refresh()
                $sample = $process.PeakWorkingSet64
                if ($sample -gt 0 -and (!$peak -or $sample -gt $peak)) { $peak = $sample }
            } catch {}
        }
        $clock.Stop()
        if ($process.ExitCode -ne 0) { throw "Self-test failed: $executable" }
        $cpu = $null
        try { $cpu = $process.TotalProcessorTime.TotalMilliseconds } catch {}
        if ($peak) { $peak = [math]::Round($peak/1MB,2) }
        [pscustomobject]@{WallMs=$clock.Elapsed.TotalMilliseconds; CpuMs=$cpu; PeakMiB=$peak}
    } finally { $process.Dispose() }
}
function Median($sample) {
    $data = @($sample | Where-Object { $null -ne $_ } | Sort-Object)
    if ($data.Count) { [math]::Round($data[[math]::Floor($data.Count/2)],2) }
}
$cases = [ordered]@{'TheBigRadVIoAudio.exe'='--self-test-spatial'; 'TheBigRadVIoMetadata.exe'='--self-test'}
foreach ($name in $cases.Keys) {
    $samples = @{baseline=@(); candidate=@()}
    for ($run = -1; $run -lt $Runs; ++$run) {
        $order = if ($run % 2 -eq 0) { @('baseline','candidate') } else { @('candidate','baseline') }
        foreach ($key in $order) {
            $binary = Join-Path $versions[$key] $name
            $sample = Invoke-SelfTest $binary $cases[$name]
            if ($run -ge 0) { $samples[$key] += $sample }
        }
    }
    foreach ($key in $versions.Keys) {
        [pscustomobject]@{
            Binary=$name; Build=$key; Runs=$Runs
            WallMedianMs=(Median $samples[$key].WallMs)
            CpuMedianMs=(Median $samples[$key].CpuMs)
            PeakWorkingSetMedianMiB=(Median $samples[$key].PeakMiB)
            BinaryBytes=(Get-Item -LiteralPath (Join-Path $versions[$key] $name)).Length
        }
    }
}
