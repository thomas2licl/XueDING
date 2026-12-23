# 串口抓日志工具（2026-12-22）：打开 COM 口读 N 秒，原样落到文件。
#
#   不碰 DTR / RTS，所以打开串口不会复位板子；要看开机日志，先另行复位
#   （esptool.py --chip esp32s3 -p COM9 --before default_reset --after hard_reset run），
#   复位时串口不能被本脚本占着。复位后 USB 重新枚举，头 1~2 秒的日志会丢
#   （口子没回来时本脚本最多等 10 秒再开，2026-12-23）。
#
# 用法（Git Bash 里，在工程根目录）：
#   powershell -NoProfile -ExecutionPolicy Bypass -File tools\serial_capture.ps1 -Seconds 30 -Out build\cap.txt
# 参数：-Port 串口号（默认 COM9，本板）；-Seconds 抓多少秒；-Out 输出文件（相对路径按当前目录算）。
# 注意：按字节读、用带状态的 UTF-8 解码器转字符（多字节汉字跨两次读也不会碎成乱码），
#       按 UTF-8 落盘，中文正常显示；读之前先核 App version 行（PROJECT_MEMORY #77）。
param(
    [string]$Port = "COM9",
    [int]$Seconds = 30,
    [string]$Out = "build\cap.txt"
)

$sp = New-Object System.IO.Ports.SerialPort $Port, 115200, ([System.IO.Ports.Parity]::None), 8, ([System.IO.Ports.StopBits]::One)
$sp.DtrEnable = $false
$sp.RtsEnable = $false
$sp.ReadTimeout = 200
$sp.ReadBufferSize = 1048576   # 截图固件连吐近 30 秒数据（一帧实测约 28 秒）时不丢字节（默认缓冲太小）
$dec = ([System.Text.Encoding]::UTF8).GetDecoder()
$buf = New-Object byte[] 4096
$chars = New-Object char[] 8192
$sb = New-Object System.Text.StringBuilder
$total = 0
$opened = $false
for ($i = 0; $i -lt 40 -and -not $opened; $i++) {
    try { $sp.Open(); $opened = $true } catch { Start-Sleep -Milliseconds 250 }
}
if (-not $opened) { Write-Error ("cannot open {0} (waited 10 s)" -f $Port); exit 1 }
$sw = [System.Diagnostics.Stopwatch]::StartNew()
try {
    while ($sw.Elapsed.TotalSeconds -lt $Seconds) {
        try {
            $n = $sp.Read($buf, 0, $buf.Length)
            if ($n -gt 0) {
                $k = $dec.GetChars($buf, 0, $n, $chars, 0)
                if ($k -gt 0) { [void]$sb.Append($chars, 0, $k); $total += $k }
            }
        } catch {}
    }
} finally {
    if ($sp.IsOpen) { $sp.Close() }
}
if ([System.IO.Path]::IsPathRooted($Out)) { $full = $Out } else { $full = Join-Path (Get-Location).Path $Out }
$dir = Split-Path -Parent $full
if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir | Out-Null }
[System.IO.File]::WriteAllText($full, $sb.ToString(), (New-Object System.Text.UTF8Encoding $false))
Write-Output ("captured {0} chars in {1} s -> {2}" -f $total, $Seconds, $Out)

