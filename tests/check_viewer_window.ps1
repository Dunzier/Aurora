param(
    [Parameter(Mandatory = $true)][string]$Viewer,
    [Parameter(Mandatory = $true)][string]$ExpectedVersion,
    [string]$Scene,
    [Parameter(Mandatory = $true)][ValidateSet("solid", "lit-shadow", "ibl", "showcase")]
    [string]$Mode,
    [string]$Environment,
    [string]$WorkingDirectory
)

$ErrorActionPreference = "Stop"

# Client-area thresholds, mirrored in assets/fixtures/README.md.
$MinimumRed = 40
$RedDominance = 40
$ShadowDarkness = 40
$FloorBrightnessGain = 60
$BlueMinimum = 160
$BlueDominance = 80
$ChromeOverRough = 40
$ClearDistance = 60
$SkyMinimumLevel = 60
# The engine's linear clear colour (0.05, 0.07, 0.13) through ACES tone mapping,
# as presented in an sRGB swapchain. The bundled Showcase renders at exposure
# 0.9, which moves it a few levels per channel; the tolerance below still
# separates it from every sampled Skybox pixel.
$ClearColour = @(59, 77, 117)

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class AuroraWindowProbe {
    [DllImport("user32.dll")]
    public static extern bool SetWindowPos(IntPtr hWnd, IntPtr hWndInsertAfter, int X, int Y, int cx, int cy, uint uFlags);
    [DllImport("user32.dll")]
    public static extern bool PostMessage(IntPtr hWnd, uint Msg, IntPtr wParam, IntPtr lParam);
    [DllImport("user32.dll")]
    public static extern bool GetClientRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr hWnd, out RECT rect);
    [DllImport("user32.dll")]
    public static extern bool ClientToScreen(IntPtr hWnd, ref POINT point);
    [DllImport("user32.dll")]
    public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")]
    public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
}
public struct RECT { public int Left, Top, Right, Bottom; }
public struct POINT { public int X, Y; }
"@

# The acceptance scenes are generated fixtures lit by the synthesized key
# light, so the checks assert red dominance rather than an exact colour.
function Test-RedDominant($Pixel) {
    return $Pixel.R -ge $MinimumRed -and
        ($Pixel.R - $Pixel.G) -ge $RedDominance -and
        ($Pixel.R - $Pixel.B) -ge $RedDominance
}

# The IBL sky fixture is blue and much brighter than the engine's grey-blue
# clear colour, so both bounds together distinguish the Skybox from it.
function Test-BlueDominant($Pixel) {
    return $Pixel.B -ge $BlueMinimum -and ($Pixel.B - $Pixel.R) -ge $BlueDominance
}

# The ibl.glb sample grids are measured from the fixture's authored camera and
# documented in assets/fixtures/README.md. They stay inside the sphere
# silhouettes and the floor shadow across the client aspect ratios the checks
# present.
$ChromeSamples = @()
foreach ($y in 0.255, 0.27, 0.285, 0.30, 0.315, 0.33) {
    foreach ($x in 0.16, 0.175, 0.19, 0.205, 0.22, 0.235, 0.25) {
        $ChromeSamples += , @($x, $y)
    }
}
$RoughSamples = @()
foreach ($y in 0.24, 0.26, 0.28, 0.30, 0.32, 0.34) {
    foreach ($x in 0.44, 0.46, 0.48, 0.50, 0.52, 0.54, 0.56) {
        $RoughSamples += , @($x, $y)
    }
}
$ShadowSamples = @()
foreach ($y in 0.54, 0.56, 0.58) {
    foreach ($x in 0.68, 0.70, 0.72, 0.74) {
        $ShadowSamples += , @($x, $y)
    }
}

# Renders the window once into a bitmap and reports the client area inside it.
# PrintWindow covers the frame and title bar, so samples pass client-relative
# fractions and are offset through the client origin.
function New-WindowProbe([IntPtr]$Window) {
    $windowRect = New-Object RECT
    if (-not [AuroraWindowProbe]::GetWindowRect($Window, [ref]$windowRect)) {
        throw "GetWindowRect failed"
    }
    $clientRect = New-Object RECT
    if (-not [AuroraWindowProbe]::GetClientRect($Window, [ref]$clientRect)) {
        throw "GetClientRect failed"
    }
    $origin = New-Object POINT
    if (-not [AuroraWindowProbe]::ClientToScreen($Window, [ref]$origin)) {
        throw "ClientToScreen failed"
    }
    $width = $windowRect.Right - $windowRect.Left
    $height = $windowRect.Bottom - $windowRect.Top
    $clientWidth = $clientRect.Right - $clientRect.Left
    $clientHeight = $clientRect.Bottom - $clientRect.Top
    if ($width -le 0 -or $height -le 0 -or $clientWidth -le 0 -or $clientHeight -le 0) {
        throw "The window has no size"
    }

    $bitmap = New-Object System.Drawing.Bitmap($width, $height)
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    try {
        $dc = $graphics.GetHdc()
        try {
            if (-not [AuroraWindowProbe]::PrintWindow($Window, $dc, 2)) {
                throw "PrintWindow failed"
            }
        }
        finally { $graphics.ReleaseHdc($dc) }
    }
    finally { $graphics.Dispose() }

    return [pscustomobject]@{
        Bitmap = $bitmap
        OffsetX = $origin.X - $windowRect.Left
        OffsetY = $origin.Y - $windowRect.Top
        ClientWidth = $clientWidth
        ClientHeight = $clientHeight
    }
}

function Get-ClientPixel($Probe, [double]$xFraction, [double]$yFraction) {
    $x = $Probe.OffsetX + [int]($Probe.ClientWidth * $xFraction)
    $y = $Probe.OffsetY + [int]($Probe.ClientHeight * $yFraction)
    return $Probe.Bitmap.GetPixel($x, $y)
}

function Format-ClientSample($Probe, [double]$xFraction, [double]$yFraction, $Pixel) {
    $x = [int]($Probe.ClientWidth * $xFraction)
    $y = [int]($Probe.ClientHeight * $yFraction)
    return "client ${x},${y} was $($Pixel.R),$($Pixel.G),$($Pixel.B)"
}

# Asserts every sample is red-dominant and returns the brightest red among
# them, so the shadowed floor can be compared against the lit floor.
function Assert-RedDominantSamples($Probe, $Samples, [string]$Description) {
    $maxRed = 0
    foreach ($sample in $Samples) {
        $pixel = Get-ClientPixel $Probe $sample[0] $sample[1]
        if (-not (Test-RedDominant $pixel)) {
            throw ("Window pixel at " + (Format-ClientSample $Probe $sample[0] $sample[1] $pixel) +
                "; expected $Description")
        }
        $maxRed = [Math]::Max($maxRed, $pixel.R)
    }
    return $maxRed
}

function Assert-SolidScene([IntPtr]$Window) {
    $probe = New-WindowProbe $Window
    try {
        # Sample the centre and a small cross around it. The framing keeps the
        # quad over the middle of the view at every window size the check uses.
        $samples = @(@(0.5, 0.5), @(0.48, 0.5), @(0.52, 0.5), @(0.5, 0.48), @(0.5, 0.52))
        [void](Assert-RedDominantSamples $probe $samples "a red-dominant lit solid scene")
    }
    finally { $probe.Bitmap.Dispose() }
}

# lit-shadow.glb places the camera on the floor's centre line, so the lit
# floor fills the lower client area and the raised occluder's shadow sits above
# the centre. The fractions follow the fixture's authored camera and stay
# inside the shadow band across the aspect ratios the checks use.
function Assert-LitShadowScene([IntPtr]$Window) {
    $probe = New-WindowProbe $Window
    try {
        $litSamples = @(@(0.50, 0.65), @(0.50, 0.75), @(0.50, 0.85))
        $litRed = Assert-RedDominantSamples $probe $litSamples "a red-dominant lit floor"

        $shadowSamples = @(@(0.50, 0.42), @(0.48, 0.42), @(0.52, 0.42), @(0.50, 0.45))
        foreach ($sample in $shadowSamples) {
            $pixel = Get-ClientPixel $probe $sample[0] $sample[1]
            # The shadowed floor is much darker than the lit floor and never
            # blue-dominant, which keeps the blue clear colour from passing.
            if (($litRed - $pixel.R) -lt $ShadowDarkness -or $pixel.B -gt $pixel.R) {
                throw ("Window pixel at " + (Format-ClientSample $probe $sample[0] $sample[1] $pixel) +
                    "; expected the shadowed floor to be significantly darker than the lit " +
                    "floor (red ${litRed})")
            }
        }
    }
    finally { $probe.Bitmap.Dispose() }
}

# ibl.glb shows the same scene with and without the ibl-sky.hdr Environment.
# The corner shows the Skybox only when an Environment is attached; the floor
# gains indirect light, the red dielectric sphere's shadow stays darker than
# the lit floor, and the chrome sphere's sun reflection outshines the rough
# metal's blurred one. The sky run compares its floor against the direct-light
# run's floor.
function Assert-IblScene([IntPtr]$Window, [bool]$WithEnvironment, $ReferenceFloor) {
    $probe = New-WindowProbe $Window
    try {
        $corner = Get-ClientPixel $probe 0.05 0.05
        $cornerBlue = Test-BlueDominant $corner
        if ($WithEnvironment -and -not $cornerBlue) {
            throw ("The skybox corner at " +
                (Format-ClientSample $probe 0.05 0.05 $corner) +
                "; expected a blue-dominant Skybox corner with the Environment")
        }
        if (-not $WithEnvironment -and $cornerBlue) {
            throw ("The skybox corner at " +
                (Format-ClientSample $probe 0.05 0.05 $corner) +
                "; expected the clear colour, not a Skybox, without an Environment")
        }

        $floor = Get-ClientPixel $probe 0.50 0.82
        if ($WithEnvironment) {
            if ($null -eq $ReferenceFloor) {
                throw "The Environment run has no direct-light floor sample to compare with"
            }
            $floorLevel = [int]$floor.R + [int]$floor.G + [int]$floor.B
            $referenceLevel = [int]$ReferenceFloor.R + [int]$ReferenceFloor.G + [int]$ReferenceFloor.B
            if (($floorLevel - $referenceLevel) -lt $FloorBrightnessGain) {
                throw ("The floor at " + (Format-ClientSample $probe 0.50 0.82 $floor) +
                    "; expected it to be significantly brighter than the direct-light floor " +
                    "($($ReferenceFloor.R),$($ReferenceFloor.G),$($ReferenceFloor.B))")
            }
        }

        foreach ($sample in $ShadowSamples) {
            $pixel = Get-ClientPixel $probe $sample[0] $sample[1]
            if (($floor.R - $pixel.R) -lt $ShadowDarkness) {
                throw ("Window pixel at " + (Format-ClientSample $probe $sample[0] $sample[1] $pixel) +
                    "; expected the shadowed floor to be significantly darker than the lit " +
                    "floor (red $($floor.R))")
            }
        }

        $chromeRed = 0
        foreach ($sample in $ChromeSamples) {
            $pixel = Get-ClientPixel $probe $sample[0] $sample[1]
            $chromeRed = [Math]::Max($chromeRed, $pixel.R)
        }
        $roughRed = 0
        foreach ($sample in $RoughSamples) {
            $pixel = Get-ClientPixel $probe $sample[0] $sample[1]
            $roughRed = [Math]::Max($roughRed, $pixel.R)
        }
        if (($chromeRed - $roughRed) -lt $ChromeOverRough) {
            throw ("The chrome sphere's brightest sample (red $chromeRed) did not materially " +
                "exceed the rough metal's (red $roughRed)")
        }

        return $floor
    }
    finally { $probe.Bitmap.Dispose() }
}

function Assert-ShowcaseScene([IntPtr]$Window) {
    $probe = New-WindowProbe $Window
    try {
        $corner = Get-ClientPixel $probe 0.05 0.05
        # A lit Skybox pixel is bright; the level bound rejects an unpainted or
        # black window while the distance bound rejects the clear colour.
        if (([int]$corner.R + $corner.G + $corner.B) -lt $SkyMinimumLevel) {
            throw ("The showcase corner at " + (Format-ClientSample $probe 0.05 0.05 $corner) +
                "; expected a lit Skybox pixel")
        }
        $distance = [Math]::Abs($corner.R - $ClearColour[0]) +
            [Math]::Abs($corner.G - $ClearColour[1]) + [Math]::Abs($corner.B - $ClearColour[2])
        if ($distance -lt $ClearDistance) {
            throw ("The showcase corner at " + (Format-ClientSample $probe 0.05 0.05 $corner) +
                "; expected the Skybox rather than the clear colour")
        }
    }
    finally { $probe.Bitmap.Dispose() }
}

function Assert-Scene([IntPtr]$Window, [string]$SceneMode, $ReferenceFloor) {
    if ($SceneMode -eq "lit-shadow") {
        Assert-LitShadowScene $Window
    }
    elseif ($SceneMode -eq "ibl-none") {
        return Assert-IblScene $Window $false $null
    }
    elseif ($SceneMode -eq "ibl-sky") {
        return Assert-IblScene $Window $true $ReferenceFloor
    }
    elseif ($SceneMode -eq "showcase") {
        Assert-ShowcaseScene $Window
    }
    else {
        Assert-SolidScene $Window
    }
}

# Acceptance checks poll for observable state: DWM composition and FIFO
# presentation finish after render_scene returns, so retry the pixel assertions
# for a bounded time before failing.
function Wait-Scene([IntPtr]$Window, [string]$SceneMode, $ReferenceFloor) {
    $deadline = [DateTime]::UtcNow.AddSeconds(3)
    $lastMessage = ""
    while ([DateTime]::UtcNow -lt $deadline) {
        try {
            return Assert-Scene $Window $SceneMode $ReferenceFloor
        }
        catch {
            $lastMessage = $_.Exception.Message
            Start-Sleep -Milliseconds 100
        }
    }
    throw $lastMessage
}

# Runs the Viewer once with the given arguments, drives its window through the
# resize, move, minimize, and close lifecycle, and asserts `$SceneMode` at each
# stable point. Returns the first captured IBL samples, or $null for other
# modes.
function Invoke-ViewerRun {
    param(
        [string[]]$ViewerArguments,
        [string]$SceneMode,
        $ReferenceFloor,
        [string]$RunDirectory
    )

    $driverDir = Join-Path $env:TEMP ("aurora-viewer-acceptance-" + [guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Path $driverDir | Out-Null

    $stdoutPath = Join-Path $driverDir "stdout.txt"
    $stderrPath = Join-Path $driverDir "stderr.txt"
    $exitPath = Join-Path $driverDir "exit.txt"
    $driverPath = Join-Path $driverDir "run.cmd"

    $quotedArguments = ($ViewerArguments | ForEach-Object { '"' + $_ + '"' }) -join ' '
    $command = if ($quotedArguments) { "`"$Viewer`" $quotedArguments" } else { "`"$Viewer`"" }
    @"
@echo off
$command > "$stdoutPath" 2> "$stderrPath"
echo %ERRORLEVEL% > "$exitPath"
"@ | Set-Content -Path $driverPath -Encoding ASCII

    $driver = $null
    $viewerPid = $null
    $samples = $null
    try {
        $driver = Start-Process -FilePath "cmd.exe" -ArgumentList "/c `"$driverPath`"" -PassThru -WindowStyle Hidden -WorkingDirectory $RunDirectory
        $titlePrefix = "Aurora $ExpectedVersion"
        $observedTitle = $null

        for ($i = 0; $i -lt 100; $i++) {
            Start-Sleep -Milliseconds 100
            $child = Get-CimInstance Win32_Process -Filter "ParentProcessId=$($driver.Id) AND Name='aurora-viewer.exe'" -ErrorAction SilentlyContinue
            if ($child) {
                $viewerPid = $child.ProcessId
                break
            }
            if ($driver.HasExited) { break }
        }
        if (-not $viewerPid) { throw "The Viewer process did not start" }

        $viewerProcess = Get-Process -Id $viewerPid -ErrorAction SilentlyContinue
        if (-not $viewerProcess) { throw "The Viewer exited before a window appeared" }

        $hwnd = [IntPtr]::Zero
        for ($i = 0; $i -lt 100; $i++) {
            Start-Sleep -Milliseconds 100
            $viewerProcess.Refresh()
            if ($viewerProcess.HasExited) { break }
            if ($viewerProcess.MainWindowHandle -ne [IntPtr]::Zero -and
                    $viewerProcess.MainWindowTitle.StartsWith("$titlePrefix - ")) {
                $hwnd = $viewerProcess.MainWindowHandle
                $observedTitle = $viewerProcess.MainWindowTitle
                break
            }
        }
        if ($hwnd -eq [IntPtr]::Zero) {
            throw "The Viewer window '$titlePrefix - <device>' did not appear"
        }

        $SWP_NOSIZE = 0x1; $SWP_NOMOVE = 0x2; $SWP_NOZORDER = 0x4; $SWP_NOACTIVATE = 0x10
        $SW_MINIMIZE = 6; $SW_RESTORE = 9
        if (-not [AuroraWindowProbe]::SetWindowPos($hwnd, [IntPtr]::Zero, 0, 0, 900, 600,
                $SWP_NOMOVE -bor $SWP_NOZORDER -bor $SWP_NOACTIVATE)) {
            throw "SetWindowPos failed"
        }

        Start-Sleep -Milliseconds 300
        $rect = New-Object RECT
        if (-not [AuroraWindowProbe]::GetClientRect($hwnd, [ref]$rect)) { throw "GetClientRect failed" }
        $expectedResize = "window resized to $($rect.Right)x$($rect.Bottom)"
        $samples = Wait-Scene $hwnd $SceneMode $ReferenceFloor

        # Moving a presented window must not disturb its surface.
        if (-not [AuroraWindowProbe]::SetWindowPos($hwnd, [IntPtr]::Zero, 40, 40, 0, 0,
                $SWP_NOSIZE -bor $SWP_NOZORDER -bor $SWP_NOACTIVATE)) {
            throw "SetWindowPos move failed"
        }
        Start-Sleep -Milliseconds 200
        [void](Wait-Scene $hwnd $SceneMode $ReferenceFloor)

        # Minimize and restore repeatedly; the Viewer pauses while minimized and
        # recreates the swapchain after each restore. ShowWindow's return value
        # reports the previous visibility, so only the follow-up state is asserted.
        for ($cycle = 0; $cycle -lt 2; $cycle++) {
            [AuroraWindowProbe]::ShowWindow($hwnd, $SW_MINIMIZE) | Out-Null
            Start-Sleep -Milliseconds 400
            [AuroraWindowProbe]::ShowWindow($hwnd, $SW_RESTORE) | Out-Null
            Start-Sleep -Milliseconds 400
            [void](Wait-Scene $hwnd $SceneMode $ReferenceFloor)
        }

        if (-not [AuroraWindowProbe]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)) {
            throw "PostMessage(WM_CLOSE) failed"
        }
        if (-not $driver.WaitForExit(5000)) { throw "The Viewer did not exit after WM_CLOSE" }

        $exitText = Get-Content $exitPath -Raw -ErrorAction SilentlyContinue
        if ($null -eq $exitText) { throw "The Viewer did not write its exit code" }
        $exitCode = $exitText.Trim()
        if ($exitCode -ne "0") { throw "The Viewer exited with code $exitCode" }

        # The validation layer prints to stdout by default, so check both streams.
        $captured = (Get-Content $stdoutPath -Raw -ErrorAction SilentlyContinue) +
                    (Get-Content $stderrPath -Raw -ErrorAction SilentlyContinue)
        if ($captured -match "Validation Error|VUID-") {
            throw "The Viewer produced validation errors: $($Matches[0])"
        }

        $stdout = Get-Content $stdoutPath -Raw -ErrorAction SilentlyContinue
        if ($null -eq $stdout) { throw "The Viewer produced no stdout output" }
        if ($stdout -notmatch [regex]::Escape("Aurora $ExpectedVersion")) {
            throw "The Viewer did not log 'Aurora $ExpectedVersion'"
        }
        if ($stdout -notmatch [regex]::Escape($expectedResize)) {
            throw "The Viewer did not log '$expectedResize'"
        }
        if ($stdout -notmatch [regex]::Escape("window resized to 0x0")) {
            throw "The Viewer did not log the minimize resize"
        }
        $deviceMatch = [regex]::Match($stdout, 'Vulkan device: (.+?) \(')
        if (-not $deviceMatch.Success) {
            throw "The Viewer did not log the selected device"
        }
        $expectedTitle = "$titlePrefix - $($deviceMatch.Groups[1].Value)"
        if ($observedTitle -ne $expectedTitle) {
            throw "The window title was '$observedTitle', expected '$expectedTitle'"
        }

        # Write through the console rather than the pipeline so the function's
        # only returned value is the captured IBL samples.
        [Console]::Out.WriteLine("Viewer opened '$expectedTitle', loaded the $SceneMode scene, resized, minimized, restored, closed, and exited 0")
        return $samples
    }
    catch {
        [Console]::Error.WriteLine($_.Exception.Message)
        [Console]::Error.WriteLine($_.ScriptStackTrace)
        if (Test-Path $stdoutPath) { Get-Content $stdoutPath }
        if (Test-Path $stderrPath) { Get-Content $stderrPath }
        throw
    }
    finally {
        if ($viewerPid) {
            Stop-Process -Id $viewerPid -Force -ErrorAction SilentlyContinue
        }
        if ($driver -and -not $driver.HasExited) { $driver.Kill() }
        Remove-Item -Recurse -Force $driverDir -ErrorAction SilentlyContinue
    }
}

$Viewer = (Resolve-Path $Viewer).Path
if ($Scene) { $Scene = (Resolve-Path $Scene).Path }
if ($Environment) { $Environment = (Resolve-Path $Environment).Path }
if ($WorkingDirectory) { $WorkingDirectory = (Resolve-Path $WorkingDirectory).Path }
if ($Mode -eq "showcase") {
    if (-not $WorkingDirectory) { throw "The showcase check needs -WorkingDirectory" }
}
elseif (-not $Scene) {
    throw "The $Mode check needs -Scene"
}
if ($Mode -eq "ibl" -and -not $Environment) {
    throw "The ibl check needs -Environment"
}

$runDirectory = if ($WorkingDirectory) { $WorkingDirectory } else { Split-Path $Scene -Parent }

try {
    if ($Mode -eq "ibl") {
        # The direct-light run establishes the floor reference the Environment
        # run must brighten. Both disable orbit so the sampled pixels are
        # deterministic.
        $direct = Invoke-ViewerRun -ViewerArguments @($Scene, "--environment", "none",
            "--no-orbit") -SceneMode "ibl-none" -RunDirectory $runDirectory
        if ($null -eq $direct) { throw "The direct-light IBL run captured no floor sample" }
        [void](Invoke-ViewerRun -ViewerArguments @($Scene, "--environment", $Environment,
            "--no-orbit") -SceneMode "ibl-sky" -ReferenceFloor $direct -RunDirectory $runDirectory)
        Write-Output "The IBL fixture passed with and without the Environment"
    }
    elseif ($Mode -eq "showcase") {
        # The no-argument launch keeps the auto-orbit enabled.
        [void](Invoke-ViewerRun -ViewerArguments @() -SceneMode "showcase" -RunDirectory $runDirectory)
        Write-Output "The bundled showcase passed with no arguments"
    }
    else {
        # The solid acceptance runs at one sample, the pre-MSAA path; the other
        # modes run the default 4x, so both counts are validated end to end.
        # Orbit is disabled so the sampled pixels are deterministic.
        $viewerArguments = @($Scene, "--environment", "none", "--no-orbit")
        if ($Mode -eq "solid") {
            $viewerArguments += @("--msaa", "1")
        }
        [void](Invoke-ViewerRun -ViewerArguments $viewerArguments `
            -SceneMode $Mode -RunDirectory $runDirectory)
    }
}
catch {
    exit 1
}
