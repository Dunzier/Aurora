param(
    [Parameter(Mandatory = $true)][string]$Viewer,
    [Parameter(Mandatory = $true)][string]$ExpectedVersion,
    [Parameter(Mandatory = $true)][string]$Scene,
    [ValidateSet("solid", "lit-shadow")][string]$Mode = "solid"
)

$ErrorActionPreference = "Stop"

# Client-area red-channel thresholds, mirrored in the fixture README.
$MinimumRed = 40
$RedDominance = 40
$ShadowDarkness = 40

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

# Asserts every sample is red-dominant and returns the brightest red among
# them, so the shadowed floor can be compared against the lit floor.
function Assert-RedDominantSamples($Probe, $Samples, [string]$Description) {
    $maxRed = 0
    foreach ($sample in $Samples) {
        $pixel = Get-ClientPixel $Probe $sample[0] $sample[1]
        if (-not (Test-RedDominant $pixel)) {
            $x = [int]($Probe.ClientWidth * $sample[0])
            $y = [int]($Probe.ClientHeight * $sample[1])
            throw ("Window pixel at client ${x},${y} was $($pixel.R),$($pixel.G),$($pixel.B); " +
                "expected $Description")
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
                $x = [int]($probe.ClientWidth * $sample[0])
                $y = [int]($probe.ClientHeight * $sample[1])
                throw ("Window pixel at client ${x},${y} was $($pixel.R),$($pixel.G),$($pixel.B); " +
                    "expected the shadowed floor to be significantly darker than the lit " +
                    "floor (red ${litRed})")
            }
        }
    }
    finally { $probe.Bitmap.Dispose() }
}

function Assert-Scene([IntPtr]$Window, [string]$SceneMode) {
    if ($SceneMode -eq "lit-shadow") {
        Assert-LitShadowScene $Window
    } else {
        Assert-SolidScene $Window
    }
}

$Viewer = (Resolve-Path $Viewer).Path
$Scene = (Resolve-Path $Scene).Path
$driverDir = Join-Path $env:TEMP ("aurora-viewer-acceptance-" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $driverDir | Out-Null

$stdoutPath = Join-Path $driverDir "stdout.txt"
$stderrPath = Join-Path $driverDir "stderr.txt"
$exitPath = Join-Path $driverDir "exit.txt"
$driverPath = Join-Path $driverDir "run.cmd"

# PowerShell's Start-Process does not reliably expose the exit code when the
# child's streams are redirected, so a cmd wrapper records it. The acceptance
# fixtures are direct-light scenes, so `--environment none` keeps the sampled
# pixels free of image-based light and the Skybox.
@"
@echo off
"$Viewer" "$Scene" --environment none > "$stdoutPath" 2> "$stderrPath"
echo %ERRORLEVEL% > "$exitPath"
"@ | Set-Content -Path $driverPath -Encoding ASCII

$driver = $null
$viewerPid = $null
try {
    $driver = Start-Process -FilePath "cmd.exe" -ArgumentList "/c `"$driverPath`"" -PassThru -WindowStyle Hidden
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
    Assert-Scene $hwnd $Mode

    # Moving a presented window must not disturb its surface.
    if (-not [AuroraWindowProbe]::SetWindowPos($hwnd, [IntPtr]::Zero, 40, 40, 0, 0,
            $SWP_NOSIZE -bor $SWP_NOZORDER -bor $SWP_NOACTIVATE)) {
        throw "SetWindowPos move failed"
    }
    Start-Sleep -Milliseconds 200
    Assert-Scene $hwnd $Mode

    # Minimize and restore repeatedly; the Viewer pauses while minimized and
    # recreates the swapchain after each restore. ShowWindow's return value
    # reports the previous visibility, so only the follow-up state is asserted.
    for ($cycle = 0; $cycle -lt 2; $cycle++) {
        [AuroraWindowProbe]::ShowWindow($hwnd, $SW_MINIMIZE) | Out-Null
        Start-Sleep -Milliseconds 400
        [AuroraWindowProbe]::ShowWindow($hwnd, $SW_RESTORE) | Out-Null
        Start-Sleep -Milliseconds 400
        Assert-Scene $hwnd $Mode
    }

    if (-not [AuroraWindowProbe]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)) {
        throw "PostMessage(WM_CLOSE) failed"
    }
    if (-not $driver.WaitForExit(5000)) { throw "The Viewer did not exit after WM_CLOSE" }

    $exitCode = (Get-Content $exitPath -Raw).Trim()
    if ($exitCode -ne "0") { throw "The Viewer exited with code $exitCode" }

    # The validation layer prints to stdout by default, so check both streams.
    $captured = (Get-Content $stdoutPath -Raw -ErrorAction SilentlyContinue) +
                (Get-Content $stderrPath -Raw -ErrorAction SilentlyContinue)
    if ($captured -match "Validation Error|VUID-") {
        throw "The Viewer produced validation errors: $($Matches[0])"
    }

    $stdout = Get-Content $stdoutPath -Raw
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

    Write-Output "Viewer opened '$expectedTitle', loaded the $Mode scene, resized, minimized, restored, closed, and exited 0"
}
catch {
    [Console]::Error.WriteLine($_.Exception.Message)
    [Console]::Error.WriteLine($_.ScriptStackTrace)
    if (Test-Path $stdoutPath) { Get-Content $stdoutPath }
    if (Test-Path $stderrPath) { Get-Content $stderrPath }
    exit 1
}
finally {
    if ($viewerPid) {
        Stop-Process -Id $viewerPid -Force -ErrorAction SilentlyContinue
    }
    if ($driver -and -not $driver.HasExited) { $driver.Kill() }
    Remove-Item -Recurse -Force $driverDir -ErrorAction SilentlyContinue
}
