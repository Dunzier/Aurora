param(
    [Parameter(Mandatory = $true)][string]$Viewer,
    [Parameter(Mandatory = $true)][string]$ExpectedVersion,
    [Parameter(Mandatory = $true)][string]$Scene
)

$ErrorActionPreference = "Stop"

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
    public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdc, uint flags);
    [DllImport("user32.dll")]
    public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
}
public struct RECT { public int Left, Top, Right, Bottom; }
"@

# The acceptance scene is the generated solid-colour fixture: an unlit quad
# with linear base colour (1, 0, 0). Both an SRGB and a linear swapchain present
# that as RGB(255, 0, 0), so the centre pixel proves the scene pipeline drew.
function Assert-SolidScene([IntPtr]$Window) {
    $expectedRed = 255
    $expectedGreen = 0
    $expectedBlue = 0
    $tolerance = 8

    $windowRect = New-Object RECT
    if (-not [AuroraWindowProbe]::GetWindowRect($Window, [ref]$windowRect)) {
        throw "GetWindowRect failed"
    }
    $width = $windowRect.Right - $windowRect.Left
    $height = $windowRect.Bottom - $windowRect.Top
    if ($width -le 0 -or $height -le 0) { throw "The window has no size" }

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

    try {
        # Sample the centre and a small cross around it. The framing keeps the
        # quad over the middle of the view at every window size the check uses.
        $samples = @(@(0.5, 0.5), @(0.48, 0.5), @(0.52, 0.5), @(0.5, 0.48), @(0.5, 0.52))
        foreach ($sample in $samples) {
            $x = [int]($width * $sample[0])
            $y = [int]($height * $sample[1])
            $pixel = $bitmap.GetPixel($x, $y)
            if ([Math]::Abs($pixel.R - $expectedRed) -gt $tolerance -or
                    [Math]::Abs($pixel.G - $expectedGreen) -gt $tolerance -or
                    [Math]::Abs($pixel.B - $expectedBlue) -gt $tolerance) {
                throw ("Window pixel at ${x},${y} was $($pixel.R),$($pixel.G),$($pixel.B); " +
                    "expected the solid scene colour $expectedRed,$expectedGreen,$expectedBlue")
            }
        }
    }
    finally { $bitmap.Dispose() }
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
# child's streams are redirected, so a cmd wrapper records it.
@"
@echo off
"$Viewer" "$Scene" > "$stdoutPath" 2> "$stderrPath"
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
    Assert-SolidScene $hwnd

    # Moving a presented window must not disturb its surface.
    if (-not [AuroraWindowProbe]::SetWindowPos($hwnd, [IntPtr]::Zero, 40, 40, 0, 0,
            $SWP_NOSIZE -bor $SWP_NOZORDER -bor $SWP_NOACTIVATE)) {
        throw "SetWindowPos move failed"
    }
    Start-Sleep -Milliseconds 200
    Assert-SolidScene $hwnd

    # Minimize and restore repeatedly; the Viewer pauses while minimized and
    # recreates the swapchain after each restore. ShowWindow's return value
    # reports the previous visibility, so only the follow-up state is asserted.
    for ($cycle = 0; $cycle -lt 2; $cycle++) {
        [AuroraWindowProbe]::ShowWindow($hwnd, $SW_MINIMIZE) | Out-Null
        Start-Sleep -Milliseconds 400
        [AuroraWindowProbe]::ShowWindow($hwnd, $SW_RESTORE) | Out-Null
        Start-Sleep -Milliseconds 400
        Assert-SolidScene $hwnd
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

    Write-Output "Viewer opened '$expectedTitle', loaded the solid scene, resized, minimized, restored, closed, and exited 0"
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
