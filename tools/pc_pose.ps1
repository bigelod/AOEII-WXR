# AOEII-WXR - hold ONE static head pose at the runtime port (127.0.0.1:7872).
#
# PC testing aid. The runtime is not present on the desktop, so without packets
# our composite would use its no-pose fallback; this sends a single, steady
# pose so the table can be looked at without a sweep moving it.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\pc_pose.ps1 `
#       -PitchDeg -38 -EyeZ 0.15 -Seconds 900
#
# Positive pitch rotates the same way as the runtime's own packet (about +X).
# Run it in the background; Ctrl-C / Stop-Process ends it.

param(
  [double]$PitchDeg = 0,
  [double]$YawDeg = 0,
  [double]$RollDeg = 0,
  [double]$EyeX = 0,
  [double]$EyeY = 0,
  [double]$EyeZ = 0,
  [double]$Hz = 20,
  [int]$Seconds = 3600
)

$udp = New-Object System.Net.Sockets.UdpClient
$ep = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Loopback, 7872)
$ci = [System.Globalization.CultureInfo]::InvariantCulture

# q = yaw * pitch * roll, expanded: no array arithmetic (PowerShell has none).
$hy = $YawDeg * [Math]::PI / 360.0
$hp = $PitchDeg * [Math]::PI / 360.0
$hr = $RollDeg * [Math]::PI / 360.0
$sy = [Math]::Sin($hy); $cy = [Math]::Cos($hy)
$sp = [Math]::Sin($hp); $cp = [Math]::Cos($hp)
$sr = [Math]::Sin($hr); $cr = [Math]::Cos($hr)

# yaw * pitch
$a1x = $cy * $sp; $a1y = $sy * $cp; $a1z = -$sy * $sp; $a1w = $cy * $cp
# (yaw*pitch) * roll
$qx = $a1w * 0 + $a1x * $cr + $a1y * $sr - $a1z * 0
$qy = $a1w * 0 - $a1x * $sr + $a1y * 0 + $a1z * $cr
$qz = $a1w * $sr + $a1x * 0 - $a1y * $cr + $a1z * 0
$qw = $a1w * $cr - $a1x * 0 - $a1y * 0 - $a1z * $sr

# L q/p | R q/p | HMD q/p | ipd fovx fovy frameId
$vals = @(0, 0, 0, 1, 0, 0, -0.2, -0.35, -0.45,
          0, 0, 0, 1, 0, 0, 0.2, -0.35, -0.45,
          $qx, $qy, $qz, $qw, $EyeX, $EyeY, $EyeZ,
          0.064, 90, 90, 1)
$body = ($vals | ForEach-Object { ([double]$_).ToString($ci) }) -join " "
$msg = "client0 " + $body + " " + ("F" * 19) + " META"
$bytes = [System.Text.Encoding]::ASCII.GetBytes($msg)

$sleep = [int](1000.0 / $Hz)
$t0 = Get-Date
$id = 1
while (((Get-Date) - $t0).TotalSeconds -lt $Seconds) {
  [void]$udp.Send($bytes, $bytes.Length, $ep)
  $id++
  Start-Sleep -Milliseconds $sleep
}
$udp.Close()
