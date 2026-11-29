# Verifies that an unavailable Vulkan loader is reported descriptively instead
# of failing process start. The Viewer is copied to a temporary directory with
# an invalid app-local vulkan-1.dll, which takes precedence over the loader
# installed on the host without touching it.
param(
    [Parameter(Mandatory = $true)][string]$Viewer
)

$ErrorActionPreference = "Stop"

$Viewer = (Resolve-Path $Viewer).Path
$directory = Join-Path $env:TEMP ("aurora-loader-probe-" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $directory | Out-Null
$stdoutPath = Join-Path $directory "stdout.txt"
$stderrPath = Join-Path $directory "stderr.txt"

try {
    $copy = Join-Path $directory "aurora-viewer.exe"
    Copy-Item -LiteralPath $Viewer -Destination $copy
    Set-Content -LiteralPath (Join-Path $directory "vulkan-1.dll") `
        -Value "this is not a dynamic library" -NoNewline

    $process = Start-Process -FilePath $copy -WorkingDirectory $directory `
        -RedirectStandardOutput $stdoutPath -RedirectStandardError $stderrPath `
        -PassThru -Wait
    $stdout = Get-Content $stdoutPath -Raw -ErrorAction SilentlyContinue
    $stderr = Get-Content $stderrPath -Raw -ErrorAction SilentlyContinue
    if ($process.ExitCode -ne 1) {
        throw "The Viewer exited with code $($process.ExitCode), expected 1"
    }
    $output = "$stdout$stderr"
    if ($output -notmatch "cannot load the Vulkan loader") {
        throw "The Viewer did not report the unavailable loader: $output"
    }
    Write-Output "The Viewer reported the unavailable Vulkan loader and exited 1"
}
finally {
    Remove-Item -Recurse -Force $directory -ErrorAction SilentlyContinue
}
