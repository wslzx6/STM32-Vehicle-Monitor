# 用法示例  .\Sync-Time.ps1 COM3
# 先关闭占用同一串口的串口助手。时间取自本机，使用 24 小时制。
param(
    [Parameter(Mandatory = $true)]
    [ValidatePattern('^COM[0-9]+$')]
    [string]$Port
)

$ErrorActionPreference = 'Stop'
$serial = [System.IO.Ports.SerialPort]::new($Port, 115200, 'None', 8, 'One')
$serial.ReadTimeout = 2000
$serial.WriteTimeout = 1000
$serial.NewLine = "`r`n"

try {
    $serial.Open()
    $serial.DiscardInBuffer()

    $format = 'yyyy/MM/dd HH:mm:ss'
    $culture = [Globalization.CultureInfo]::InvariantCulture
    $stamp = [DateTime]::Now.ToString($format, $culture)
    $serial.WriteLine("TIME $stamp")
    $reply = $serial.ReadLine().Trim()
    if ($reply -ne 'OK') {
        throw "校时未得到 OK，串口返回 $reply"
    }

    # 再向板子读一次 RTC，确认实际时间与电脑相差不超过 2 秒。
    $serial.WriteLine('TIME?')
    $reply = $serial.ReadLine().Trim()
    if ($reply -notmatch '^TIME (.+)$') {
        throw "查询时间失败，串口返回 $reply"
    }
    $rtc = [DateTime]::ParseExact($Matches[1], $format, $culture)
    if ([Math]::Abs(($rtc - [DateTime]::Now).TotalSeconds) -gt 2) {
        throw "RTC 读回时间与电脑相差超过 2 秒，串口返回 $reply"
    }
    Write-Output "校时成功，$Port 返回 $reply"
}
finally {
    $serial.Dispose()
}
