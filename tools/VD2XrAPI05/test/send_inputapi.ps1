# Send the InputAPI test messages to the relay on 127.0.0.1:7728.
#
#   powershell -ExecutionPolicy Bypass -File .\send_inputapi.ps1
#   powershell -ExecutionPolicy Bypass -File .\send_inputapi.ps1 -Port 7729
#
# Run the relay in 0.5 mode with -verbose to see the raw datagrams. Try once
# without -forward-input (nothing reaches Windows) and once with it (the
# mapped keys/mouse arrive with a 50 ms hold).

param(
    [int]$Port = 7728,
    [int]$DelayMs = 500
)

$ErrorActionPreference = "Stop"
$Messages = @(
    "K,50,38",                       # SHIFT_L + A
    "M,1,0,0,0,0",                   # tolerant: left true
    "M,true,false,false,false,false",# explicit true
    "M,1,0",                         # missing trailing -> false
    "K,999",                         # out of Byte range -> KEY_NONE
    "K,abc"                          # non-numeric -> KEY_NONE
)

$client = New-Object System.Net.Sockets.UdpClient
$endpoint = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Loopback, $Port)

foreach ($message in $Messages) {
    $bytes = [System.Text.Encoding]::ASCII.GetBytes($message)
    [void]$client.Send($bytes, $bytes.Length, $endpoint)
    Write-Host "sent -> 127.0.0.1:$Port  $message"
    Start-Sleep -Milliseconds $DelayMs
}

$client.Close()
Write-Host ""
Write-Host "Done. In the relay, M,1 must be L=1 in tolerant mode and L=0 with -strict-parse."
