# Boot test: runs the built game for a number of seconds, then prints whether it is still up and the log's new lines.
# usage: tools\run.ps1 [-Seconds 30] [-Keep] [-Shot]
param([int]$Seconds = 30, [switch]$Keep, [switch]$Shot, [int]$Tail = 40, [string]$Keys = "")
# -Keys "3:{ESC} 9:{ENTER}": key presses sent to the game window at those seconds (SendKeys syntax)
# POPSOT_TEST_DIR: a folder holding the build (b) and the run's files (run); else out\test under the project
$root = Split-Path $PSScriptRoot -Parent
$sp  = if ($env:POPSOT_TEST_DIR) { $env:POPSOT_TEST_DIR } else { "$root\out\test" }
$b   = "$sp\b"
$run = "$sp\run"
New-Item -ItemType Directory -Force $run | Out-Null
Remove-Item "$run\popsot*.log" -ErrorAction SilentlyContinue
$p = Start-Process "$b\POPSoT.exe" -WorkingDirectory $run -PassThru -ArgumentList @(
    '--game', "$root\assets", '--log', "$run\popsot.log", '--saves', "$run\saves",
    '--config', "$run\settings.toml", '--shader-cache', "$run\shaders", '--no-dialogs')
$sent = 0
if ($Keys) {
    $sh = New-Object -ComObject WScript.Shell
    foreach ($k in ($Keys -split ' ')) {
        $at, $key = $k -split ':', 2
        if ([int]$at -gt $sent) { Start-Sleep -Seconds ([int]$at - $sent); $sent = [int]$at }
        if (-not $p.HasExited) { [void]$sh.AppActivate($p.Id); Start-Sleep -Milliseconds 150; $sh.SendKeys($key) }
    }
}
if ($Seconds -gt $sent) { Start-Sleep -Seconds ($Seconds - $sent) }
$p.Refresh()
if ($p.HasExited) { "exited: 0x{0:X8}" -f $p.ExitCode } else { "still running after $Seconds s (window: '$($p.MainWindowTitle)')" }
if ($Shot -and -not $p.HasExited) {
    Add-Type -AssemblyName System.Drawing
    Add-Type @'
using System; using System.Runtime.InteropServices;
public static class W { [DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
  public struct RECT { public int L, T, R, B; } }
'@
    [void][W]::SetProcessDPIAware()
    $r = New-Object W+RECT
    [void][W]::GetWindowRect($p.MainWindowHandle, [ref]$r)
    $w = $r.R - $r.L; $h = $r.B - $r.T
    if ($w -gt 0 -and $h -gt 0) {
        $bmp = New-Object System.Drawing.Bitmap $w, $h
        $g = [System.Drawing.Graphics]::FromImage($bmp)
        $g.CopyFromScreen($r.L, $r.T, 0, 0, $bmp.Size)
        $bmp.Save("$run\shot.png"); "screenshot: $run\shot.png (${w}x${h})"
    }
}
if (-not $Keep -and -not $p.HasExited) { Stop-Process -Id $p.Id -Force }
Get-ChildItem $run -Filter 'popsot*.log' | ForEach-Object { Get-Content $_.FullName | Where-Object { $_ -notmatch '^\[\s*0\.0\d\d\]   ' } | Select-Object -Last $Tail }
Get-ChildItem "$run\CrashDumps" -ErrorAction SilentlyContinue | Sort-Object LastWriteTime | Select-Object -Last 1 | ForEach-Object { "latest dump: $($_.Name) $($_.LastWriteTime)" }
