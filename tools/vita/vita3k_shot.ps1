# Screenshot of the running Vita3K window (what the test app shows right now), e.g. when the tester
# says "now". Usage: powershell -ExecutionPolicy Bypass -File tools\vita\vita3k_shot.ps1 -Out <file.png>
param([Parameter(Mandatory = $true)][string]$Out)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System; using System.Collections.Generic; using System.Runtime.InteropServices;
public class LV3KShot {
 public delegate bool EnumProc(IntPtr h, IntPtr l);
 [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint f);
 [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
 public struct RECT { public int L, T, R, B; }
 public static List<IntPtr> Find(uint pid) { var res = new List<IntPtr>(); EnumWindows((h,l)=>{ uint p; GetWindowThreadProcessId(h, out p); if (p==pid && IsWindowVisible(h)) res.Add(h); return true; }, IntPtr.Zero); return res; }
}
"@
[void][LV3KShot]::SetProcessDPIAware()
$proc = Get-Process Vita3K -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $proc) { "no Vita3K running"; exit 1 }
foreach ($h in [LV3KShot]::Find([uint32]$proc.Id)) {
  $r = New-Object LV3KShot+RECT; [void][LV3KShot]::GetClientRect($h, [ref]$r)
  if ($r.R -lt 10) { continue }
  $bmp = New-Object System.Drawing.Bitmap $r.R, $r.B
  $g = [System.Drawing.Graphics]::FromImage($bmp); $hdc = $g.GetHdc()
  [void][LV3KShot]::PrintWindow($h, $hdc, 3); $g.ReleaseHdc($hdc); $bmp.Save($Out); "screenshot: $Out"; exit 0
}
"no Vita3K window found"; exit 1
