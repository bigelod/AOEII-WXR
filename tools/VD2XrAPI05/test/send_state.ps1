# Send HMD_STATE values to the relay on 127.0.0.1:7278 - the reverse channel a
# mod uses for haptics, presentation mode and the FOV it is rendering with.
#
#   powershell -ExecutionPolicy Bypass -File .\send_state.ps1
#   powershell -ExecutionPolicy Bypass -File .\send_state.ps1 -Haptics 0 -ModeVr 0
#   powershell -ExecutionPolicy Bypass -File .\send_state.ps1 -Port 7279
#
# Fields, in order:
#   L_HAPTICS R_HAPTICS MODE_VR MODE_3D HMD_FOVX HMD_FOVY
#
# Haptics are a duration in frames, and the runtime stores only values greater
# than zero - sending 0 does not clear a rumble. MODE_VR 0 stops the runtime's
# inbound stream on a real device; the relay just logs it.

param(
    [int]$Port = 7278,
    [double]$Haptics = 30,
    [int]$ModeVr = 1,
    [int]$Mode3d = 0,
    [double]$FovX = 90,
    [double]$FovY = 90,
    [int]$Count = 3,
    [int]$DelayMs = 400
)

$ErrorActionPreference = "Stop"

$message = "$Haptics $Haptics $ModeVr $Mode3d $FovX $FovY"
$client = New-Object System.Net.Sockets.UdpClient
$endpoint = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Loopback, $Port)
$bytes = [System.Text.Encoding]::ASCII.GetBytes($message)

for ($i = 0; $i -lt $Count; ++$i) {
    [void]$client.Send($bytes, $bytes.Length, $endpoint)
    Write-Host "sent -> 127.0.0.1:$Port  $message"
    Start-Sleep -Milliseconds $DelayMs
}

$client.Close()
Write-Host ""
Write-Host "The relay's once-per-second status line should show these modes and haptics."
