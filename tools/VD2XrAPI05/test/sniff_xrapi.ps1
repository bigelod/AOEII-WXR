# Print XrAPI tracking packets from 127.0.0.1:7872.
#
#   powershell -ExecutionPolicy Bypass -File .\sniff_xrapi.ps1
#   powershell -ExecutionPolicy Bypass -File .\sniff_xrapi.ps1 -Port 7873
#
# Expected token counts:
#   0.4 = 32  (client0 + 29 values + 19 buttons + 1 flag token)
#   0.5 = 41  (client0 + 29 values + 19 buttons + 9 suffix values + 1 flag)
#
# The runtime's token 29 is HMD_SYNC and is an integer. Token 31 is the flag
# token in 0.4; in 0.5 tokens 31..39 are the suffix and token 40 is the flag.
#
# It prints the first few packets and then every -Every packets, so a 90 Hz
# stream does not flood the console.

param(
    [int]$Port = 7872,
    [int]$Every = 30,
    [int]$TimeoutMs = 2000
)

$ErrorActionPreference = "Stop"
$Invariant = [System.Globalization.CultureInfo]::InvariantCulture
$NumberPattern = '^-?\d+(\.\d+)?$'

function Get-Decimals([string]$token) {
    if ($token -notmatch '\.') { return 0 }
    return $token.Split('.')[1].Length
}

try {
    $client = New-Object System.Net.Sockets.UdpClient($Port)
} catch {
    Write-Host "Could not bind UDP $Port. Is the relay or XrAPIUDPTester already using it?"
    throw
}

$client.Client.ReceiveTimeout = $TimeoutMs
Write-Host "Listening on UDP $Port ... (Ctrl+C to stop)"

$received = 0
$lastCount = 0

while ($true) {
    $remote = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Any, 0)
    try {
        $bytes = $client.Receive([ref]$remote)
    } catch [System.Net.Sockets.SocketException] {
        if ($_.Exception.SocketErrorCode -eq [System.Net.Sockets.SocketError]::TimedOut) {
            if ($received -eq 0) {
                Write-Host "No packets for $TimeoutMs ms. Is the relay sending? Is the mod listening?"
            } else {
                Write-Host "No packets for $TimeoutMs ms (stream stopped?)"
            }
            continue
        }
        throw
    }

    $text = [System.Text.Encoding]::ASCII.GetString($bytes)
    $tokens = $text.Trim() -split '\s+'
    $received++

    if ($tokens.Count -lt 32) {
        Write-Host ("#{0} short packet ({1} tokens): {2}" -f $received, $tokens.Count, $text)
        continue
    }

    if (($received -le 5) -or (($received % $Every) -eq 0)) {
        $count = $tokens.Count
        $mode = if ($count -ge 41) { "0.5" } elseif ($count -eq 32) { "0.4" } else { "?" }

        $hmdX = [double]::Parse($tokens[23], $Invariant)
        $hmdY = [double]::Parse($tokens[24], $Invariant)
        $hmdZ = [double]::Parse($tokens[25], $Invariant)
        $sync = $tokens[29]

        $numeric = @($tokens[1..29])
        $flags = $tokens[31]
        if ($count -ge 41) {
            $numeric += @($tokens[31..39])
            $flags = $tokens[40]
        }
        $bad = @($numeric | Where-Object { $_ -notmatch $NumberPattern })

        $suffix = ""
        if ($count -ge 41) {
            $alt = [double]::Parse($tokens[31], $Invariant)
            $suffix = " altitude=$($alt.ToString('0.000', $Invariant))"
        }

        $precision = "pose={0} stick={1} ipd={2} fov={3} sync={4}" -f `
            (Get-Decimals $tokens[1]), `
            (Get-Decimals $tokens[5]), `
            (Get-Decimals $tokens[26]), `
            (Get-Decimals $tokens[27]), `
            (Get-Decimals $tokens[29])

        Write-Host ("#{0} tokens={1} (XrAPI {2}) hmd=({3}, {4}, {5}) sync={6}{7} flags={8} numeric={9} [{10}]" -f `
            $received, $count, $mode, `
            $hmdX.ToString('0.000', $Invariant), `
            $hmdY.ToString('0.000', $Invariant), `
            $hmdZ.ToString('0.000', $Invariant), `
            $sync, `
            $suffix, `
            $flags, `
            $(if ($bad.Count -eq 0) { "ok" } else { "BAD:" + ($bad -join ",") }), `
            $precision)
    }

    if ($tokens.Count -ne $lastCount) {
        $lastCount = $tokens.Count
        Write-Host "token count changed to $lastCount"
    }

    if ($received -eq 1) {
        Write-Host ""
        Write-Host "Raw first packet:"
        Write-Host $text
        Write-Host ""
    }
}
