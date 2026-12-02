# AOEII-WXR - capture the game window to a PNG (PC testing aid).
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\pc_shot.ps1 -Out C:\tmp\shot.png
#
# PrintWindow with PW_RENDERFULLCONTENT so a D3D9 back buffer is captured, not a
# blank window. Prints the client size and the pixel at (2,2), which is where the
# red sync pixel would show if our flat/table split were wrong.

param(
  [string]$Out = "$env:TEMP\aoe2_shot.png"
)

Add-Type -AssemblyName System.Drawing
if (-not ("WxrShot" -as [type])) {
Add-Type -TypeDefinition @"
using System;using System.Runtime.InteropServices;using System.Text;
public class WxrShot {
 [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
 [DllImport("user32.dll")] public static extern int GetWindowThreadProcessId(IntPtr h, out int pid);
 [DllImport("user32.dll", CharSet=CharSet.Ansi)] public static extern int GetClassNameA(IntPtr h, StringBuilder s, int n);
 [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
 [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
 [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
 public delegate bool EnumProc(IntPtr h, IntPtr p);
 [StructLayout(LayoutKind.Sequential)] public struct RECT { public int l,t,r,b; }
}
"@
}

$proc = Get-Process empires2,age2_x1 -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $proc) { "no game process"; exit 1 }

$script:hwnd = [IntPtr]::Zero
[WxrShot]::EnumWindows({
  param($w, $l)
  $q = 0
  [void][WxrShot]::GetWindowThreadProcessId($w, [ref]$q)
  if ($q -eq $proc.Id) {
    $c = New-Object System.Text.StringBuilder 64
    [void][WxrShot]::GetClassNameA($w, $c, 64)
    $name = $c.ToString()
    if ($name -eq 'Age of Empires II' -or $name -eq 'Age of Empires II Expansion') {
      $script:hwnd = $w
      return $false
    }
  }
  return $true
}, [IntPtr]::Zero) | Out-Null

if ($script:hwnd -eq [IntPtr]::Zero) { "game window not found"; exit 1 }

$r = New-Object WxrShot+RECT
[void][WxrShot]::GetClientRect($script:hwnd, [ref]$r)
$w = [Math]::Max($r.r, 1)
$h = [Math]::Max($r.b, 1)
$bmp = New-Object System.Drawing.Bitmap $w, $h
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc()
[void][WxrShot]::PrintWindow($script:hwnd, $hdc, 2)
$g.ReleaseHdc($hdc)
$g.Dispose()
$c2 = $bmp.GetPixel(2, 2)
$cm = $bmp.GetPixel([int]($w / 2), [int]($h / 2))
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
"client=${w}x${h} p(2,2)=$($c2.R),$($c2.G),$($c2.B) centre=$($cm.R),$($cm.G),$($cm.B) -> $Out"
