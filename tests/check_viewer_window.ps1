param(
    [Parameter(Mandatory = $true)][string]$Viewer,
    [Parameter(Mandatory = $true)][string]$ExpectedVersion
)

$ErrorActionPreference = "Stop"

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
}
public struct RECT { public int Left, Top, Right, Bottom; }
"@

$Viewer = (Resolve-Path $Viewer).Path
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
"$Viewer" > "$stdoutPath" 2> "$stderrPath"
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

    $SWP_NOMOVE = 0x2; $SWP_NOZORDER = 0x4; $SWP_NOACTIVATE = 0x10
    if (-not [AuroraWindowProbe]::SetWindowPos($hwnd, [IntPtr]::Zero, 0, 0, 900, 600,
            $SWP_NOMOVE -bor $SWP_NOZORDER -bor $SWP_NOACTIVATE)) {
        throw "SetWindowPos failed"
    }

    Start-Sleep -Milliseconds 300
    $rect = New-Object RECT
    if (-not [AuroraWindowProbe]::GetClientRect($hwnd, [ref]$rect)) { throw "GetClientRect failed" }
    $expectedResize = "window resized to $($rect.Right)x$($rect.Bottom)"

    if (-not [AuroraWindowProbe]::PostMessage($hwnd, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)) {
        throw "PostMessage(WM_CLOSE) failed"
    }
    if (-not $driver.WaitForExit(5000)) { throw "The Viewer did not exit after WM_CLOSE" }

    $exitCode = (Get-Content $exitPath -Raw).Trim()
    if ($exitCode -ne "0") { throw "The Viewer exited with code $exitCode" }

    $stdout = Get-Content $stdoutPath -Raw
    if ($stdout -notmatch [regex]::Escape("Aurora $ExpectedVersion")) {
        throw "The Viewer did not log 'Aurora $ExpectedVersion'"
    }
    if ($stdout -notmatch [regex]::Escape($expectedResize)) {
        throw "The Viewer did not log '$expectedResize'"
    }
    $deviceMatch = [regex]::Match($stdout, 'Vulkan device: (.+?) \(')
    if (-not $deviceMatch.Success) {
        throw "The Viewer did not log the selected device"
    }
    $expectedTitle = "$titlePrefix - $($deviceMatch.Groups[1].Value)"
    if ($observedTitle -ne $expectedTitle) {
        throw "The window title was '$observedTitle', expected '$expectedTitle'"
    }

    Write-Output "Viewer opened '$expectedTitle', resized, closed, and exited 0"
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
