$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$version = '1.0'
$known = '10C4', '1A86', '0403', '067B', '303A'

function Get-Devices {
  Get-CimInstance Win32_PnPEntity | Where-Object { $_.DeviceID -match '^(USB|FTDIBUS)\\' }
}

function Get-Boards {
  $list = @(foreach ($d in Get-Devices) {
    if ($d.Name -match '\((COM\d+)\)') {
      $port = $Matches[1]
      $vid = if ($d.DeviceID -match 'VID_([0-9A-F]{4})') { $Matches[1] }
      [pscustomobject]@{ Port = $port; Name = $d.Name; Known = $known -contains $vid }
    }
  })
  $first = @($list | Where-Object Known)
  if ($first.Count) { $first } else { $list }
}

function Install-Driver {
  $missing = Get-Devices | Where-Object { $_.DeviceID -match 'VID_(10C4|1A86)' -and $_.ConfigManagerErrorCode -eq 28 }
  if (-not $missing) { return }
  Write-Host 'Sürücü kuruluyor, çıkan pencerede Evet de.'
  $inf = Join-Path (Split-Path $root) 'surucu\*.inf'
  try {
    Start-Process pnputil -ArgumentList "/add-driver `"$inf`" /subdirs /install" -Verb RunAs -Wait -WindowStyle Hidden
  } catch {
    Write-Host 'Sürücü kurulmadı.'
  }
  Start-Sleep 3
}

function Find-Board {
  $shown = $false
  while ($true) {
    $boards = @(Get-Boards)
    if ($boards.Count -eq 1) { return $boards[0].Port }
    if ($boards.Count -gt 1) {
      for ($i = 0; $i -lt $boards.Count; $i++) { Write-Host "$($i + 1)) $($boards[$i].Name)" }
      $n = 0
      while (-not ([int]::TryParse((Read-Host 'Hangisi'), [ref]$n) -and $n -ge 1 -and $n -le $boards.Count)) { }
      return $boards[$n - 1].Port
    }
    if (-not $shown) {
      Write-Host 'Kart bekleniyor, USB kablosunu tak.'
      $shown = $true
    }
    Install-Driver
    Start-Sleep 1
  }
}

function Open-Port($name) {
  $p = New-Object IO.Ports.SerialPort $name, 115200
  $p.DtrEnable = $false
  $p.RtsEnable = $false
  $p.ReadBufferSize = 65536
  $p.WriteTimeout = 500
  $p.Open()
  $p
}

function Close-Port($p) {
  if (-not $p) { return }
  try { [GC]::SuppressFinalize($p.BaseStream) } catch { }
  try { $p.Close() } catch { }
}

function Get-Firmware($name) {
  $p = Open-Port $name
  try {
    $text = ''
    for ($i = 0; $i -lt 25; $i++) {
      if ($i % 5 -eq 0) { $p.Write("?`n") }
      Start-Sleep -Milliseconds 100
      $text += $p.ReadExisting()
      if ($text -match '(?m)^S,([\d.]+),\d+,') { return $Matches[1] }
    }
  } catch [TimeoutException] {
  } finally {
    Close-Port $p
  }
}

function Write-Firmware($name) {
  $log = Join-Path $env:TEMP 'nabiz_led.log'
  $err = Join-Path $env:TEMP 'nabiz_led_err.log'
  foreach ($baud in 460800, 115200, 115200) {
    Write-Host "Yükleniyor ($name)..."
    $list = "--chip esp32 --port $name --baud $baud write-flash 0x1000 bootloader.bin 0x8000 partitions.bin 0xe000 boot_app0.bin 0x10000 nabiz_led.bin"
    $run = Start-Process (Join-Path $root 'esptool.exe') -ArgumentList $list -WorkingDirectory $root -NoNewWindow -Wait -PassThru -RedirectStandardOutput $log -RedirectStandardError $err
    if ($run.ExitCode -eq 0) {
      Write-Host 'Yüklendi.'
      return $true
    }
    $text = (Get-Content $log, $err -Raw) -join "`n"
    if ($text -match 'chip is (ESP32-\w+|ESP8266\w*)') {
      Write-Host "Bu kart $($Matches[1]). Program klasik ESP32 için."
      return $false
    }
    if ($text -match 'PermissionError|Access is denied') {
      Write-Host "$name başka bir programda açık, onu kapat."
    } elseif ($text -match 'Could not open') {
      Write-Host 'Kart görünmüyor, USB kablosunu çıkarıp tak.'
    } else {
      Write-Host 'Karta yazılamadı. BOOT düğmesine basılı tut.'
    }
    Read-Host 'Enter' | Out-Null
  }
  $false
}

function Send-Text($res, $bytes, $type) {
  $res.ContentType = $type
  $res.Headers['Cache-Control'] = 'no-store'
  $res.ContentLength64 = $bytes.Length
  $res.OutputStream.Write($bytes, 0, $bytes.Length)
  $res.Close()
}

function Send-Event($text) {
  $bytes = [Text.Encoding]::UTF8.GetBytes($text + "`n`n")
  foreach ($c in @($clients)) {
    try {
      $c.OutputStream.Write($bytes, 0, $bytes.Length)
      $c.OutputStream.Flush()
    } catch {
      $clients.Remove($c)
      try { $c.Abort() } catch { }
    }
  }
}

function Show-Pulse($line) {
  $v = $line -split ','
  $text = if ($v[5] -eq '0') { 'Parmağını sensöre koy' } elseif ($v[4] -eq '0') { 'Ölçülüyor...' } else { "Nabız: $($v[4])" }
  Write-Host -NoNewline ("`r" + $text.PadRight(30))
}

function Start-Page {
  foreach ($n in 8321..8340) {
    $h = New-Object Net.HttpListener
    $h.Prefixes.Add("http://localhost:$n/")
    try {
      $h.Start()
      $script:url = "http://localhost:$n"
      return $h
    } catch { }
  }
  throw 'Boş port yok.'
}

function Invoke-Request($ctx) {
  $req = $ctx.Request
  $res = $ctx.Response
  if ($req.Url.AbsolutePath -eq '/stream') {
    $res.ContentType = 'text/event-stream'
    $res.Headers['Cache-Control'] = 'no-store'
    $res.SendChunked = $true
    $clients.Add($res)
    Send-Event "event: link`ndata: $(if ($port) { $name })"
    if ($port) { $port.Write("?`n") }
  } elseif ($req.Url.AbsolutePath -eq '/cmd' -and $req.HttpMethod -eq 'POST') {
    $origin = $req.Headers['Origin']
    $body = (New-Object IO.StreamReader $req.InputStream).ReadToEnd()
    $ok = $port -and (-not $origin -or $origin -eq $url) -and $body -match '^[a-z]{2,8} [0-9a-f]{1,6}$'
    if ($ok) { $port.Write("$body`n") } else { $res.StatusCode = 400 }
    $res.Close()
  } elseif ($req.Url.AbsolutePath -eq '/') {
    Send-Text $res ([IO.File]::ReadAllBytes((Join-Path $root 'index.html'))) 'text/html; charset=utf-8'
  } else {
    $res.StatusCode = 404
    $res.Close()
  }
}

Get-ChildItem (Split-Path $root) -Recurse -File | Unblock-File

$name = Find-Board
$current = $null
while ($true) {
  try {
    $current = Get-Firmware $name
    break
  } catch [UnauthorizedAccessException] {
    Write-Host "$name başka bir programda açık, onu kapat."
    Read-Host 'Enter' | Out-Null
  }
}
if ($current -ne $version) {
  if (-not (Write-Firmware $name)) { exit 1 }
  Start-Sleep 1
}

$clients = New-Object Collections.ArrayList
$port = $null
$rest = ''
$retry = [DateTime]::MinValue
$show = [DateTime]::MinValue
$http = Start-Page
$next = $http.GetContextAsync()
Write-Host "Açık: $url"
Write-Host 'Bitince bu pencereyi kapat.'
Start-Process $url

while ($true) {
  while ($next.IsCompleted) {
    $ctx = $next.Result
    $next = $http.GetContextAsync()
    try { Invoke-Request $ctx } catch { try { $ctx.Response.Abort() } catch { } }
  }

  if ($port) {
    try {
      $rest += $port.ReadExisting()
      if (-not $port.IsOpen) { throw 'closed' }
      $end = $rest.LastIndexOf("`n")
      if ($end -ge 0) {
        $lines = $rest.Substring(0, $end) -split "`r?`n" | Where-Object { $_ -match '^[SPL],' }
        $rest = $rest.Substring($end + 1)
        if ($lines) { Send-Event (($lines | ForEach-Object { "data: $_" }) -join "`n") }
        $last = $lines | Where-Object { $_ -match '^P(,-?\d+){7}$' } | Select-Object -Last 1
        if ($last -and [DateTime]::Now -gt $show) {
          Show-Pulse $last
          $show = [DateTime]::Now.AddMilliseconds(250)
        }
      }
    } catch {
      Close-Port $port
      $port = $null
      $rest = ''
      Write-Host ("`r" + 'Kart çıktı.'.PadRight(30))
      Send-Event "event: link`ndata: "
    }
  } elseif ([DateTime]::Now -gt $retry) {
    try {
      if ([IO.Ports.SerialPort]::GetPortNames() -notcontains $name) {
        $found = @(Get-Boards)
        if ($found.Count) { $name = $found[0].Port }
      }
      $port = Open-Port $name
      $port.Write("?`n")
      Write-Host "Bağlandı: $name"
      Send-Event "event: link`ndata: $name"
    } catch {
      Close-Port $port
      $port = $null
    }
    $retry = [DateTime]::Now.AddSeconds(1.5)
  }
  Start-Sleep -Milliseconds 15
}
