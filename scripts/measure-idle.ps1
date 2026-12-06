param(
    [string]$Executable = "build/WirelessBatteryHub.exe",
    [ValidateRange(1, 3600)][int]$Seconds = 30,
    [ValidateRange(1, 300)][int]$Warmup = 4
)

$ErrorActionPreference = "Stop"
$path = (Resolve-Path -LiteralPath $Executable).Path
$name = [IO.Path]::GetFileNameWithoutExtension($path)
if (Get-Process -Name $name -ErrorAction SilentlyContinue) { throw "Close the existing Wireless Battery Hub instance before measuring." }
$process = Start-Process -FilePath $path -ArgumentList "--background" -WindowStyle Hidden -PassThru
try {
    Start-Sleep -Seconds $Warmup
    $start = Get-Process -Id $process.Id
    $cpuAtStart = $start.TotalProcessorTime.TotalSeconds
    $watch = [Diagnostics.Stopwatch]::StartNew()
    Start-Sleep -Seconds $Seconds
    $finish = Get-Process -Id $process.Id
    $elapsed = $watch.Elapsed.TotalSeconds
    [pscustomobject]@{
        Windows = [Environment]::OSVersion.Version.ToString()
        SamplesSeconds = [Math]::Round($elapsed, 3)
        ExeBytes = (Get-Item -LiteralPath $path).Length
        CpuMilliseconds = [Math]::Round(1000 * ($finish.TotalProcessorTime.TotalSeconds - $cpuAtStart), 3)
        OneCoreCpuPercent = [Math]::Round(100 * ($finish.TotalProcessorTime.TotalSeconds - $cpuAtStart) / $elapsed, 4)
        WorkingSetMiB = [Math]::Round($finish.WorkingSet64 / 1MB, 2)
        PrivateBytesMiB = [Math]::Round($finish.PrivateMemorySize64 / 1MB, 2)
        Threads = $finish.Threads.Count
        Handles = $finish.HandleCount
    }
}
finally {
    if (!$process.HasExited) {
        Start-Process -FilePath $path -ArgumentList "--quit" -WindowStyle Hidden -Wait
        if (!$process.WaitForExit(5000)) { $process.Kill() }
    }
    $process.Dispose()
}
