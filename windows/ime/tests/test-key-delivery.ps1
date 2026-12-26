# Test keyboard delivery without loading AutoInput or deploying a profile.
# Only the verified foreground textbox receives input. No text is logged.
# Prepare with prepare-host-helper.ps1. Run using pwsh -NoProfile -File.
param([string]$BuildDir = (Join-Path $PSScriptRoot '../build-debug'))
$ErrorActionPreference = 'Stop'
$elapsed = [Diagnostics.Stopwatch]::StartNew()
# A failed isolation check must not fall through to the installed profile.
# This script is run in its own pwsh process. No deployment is needed.
$env:AUTOIME_RIME_USER_DATA_DIR = Join-Path $env:TEMP ('autoime-host-user-delivery-' + [guid]::NewGuid().ToString('N'))
$env:AUTOIME_SETTINGS_FILE = Join-Path $env:AUTOIME_RIME_USER_DATA_DIR 'settings.ini'
$helper = Join-Path (Resolve-Path -LiteralPath $BuildDir).Path 'HostAccept.dll'
$driver = Join-Path $PSScriptRoot 'host-acceptance.ps1'
if (!(Test-Path -LiteralPath "$helper.sha256") -or !(Test-Path -LiteralPath $helper) -or
    (Compare-Object @(Get-Content -LiteralPath "$helper.sha256") @(
        (Get-FileHash -LiteralPath $driver).Hash, (Get-FileHash -LiteralPath $helper).Hash))) {
  throw 'Missing or stale HostAccept.dll. Run prepare-host-helper.ps1 first.'
}
Add-Type -LiteralPath $helper
if (![HostAccept]::HasHostDesktop()) {
  Write-Host 'DELIVERY_NOT_RUN desktop locked or foreground unavailable'
  exit 3
}
if (![HostAccept]::IsolateDeliveryThread()) {
  Write-Host 'DELIVERY_NOT_RUN could not isolate IME before window creation'
  exit 3
}
Add-Type -AssemblyName System.Windows.Forms
function Pump-DeliveryEvents([int]$milliseconds) {
  $clock = [Diagnostics.Stopwatch]::StartNew()
  do {
    [Windows.Forms.Application]::DoEvents()
    [Threading.Thread]::Sleep(5)
  } while ($clock.ElapsedMilliseconds -lt $milliseconds)
}
$form = [Windows.Forms.Form]::new()
$form.Text = 'AutoInput · 键盘投递检查'
$form.Width = 420
$form.Height = 100
$form.StartPosition = 'CenterScreen'
$editor = [Windows.Forms.TextBox]::new()
$editor.Multiline = $true
$editor.Dock = 'Fill'
$editor.ImeMode = 'Disable'
$form.Controls.Add($editor)
$events = @{ down=0; up=0; press=0 }
$editor.add_KeyDown({ $events.down++ })
$editor.add_KeyPress({ $events.press++ })
$editor.add_KeyUp({ $events.up++ })
$passed = 0
$unsafe = $false
try {
  $form.Show()
  $form.Activate()
  [void]$editor.Focus()
  Pump-DeliveryEvents 250
  $window = $form.Handle
  $edit = $editor.Handle
  foreach ($legacy in $false,$true,$false,$true) {
    if ([HostAccept]::AutoInputLoaded() -or $editor.ImeMode -ne 'Disable' -or
        ![HostAccept]::ProbeFocused($window, $edit) -or
        [HostAccept]::PendingKeys()) { $unsafe = $true; break }
    $control = [HostAccept]::QueueControl($window)
    if (!$control) { Write-Host 'FAIL private queue control'; break }
    $editor.Clear()
    $events.down = $events.up = $events.press = 0
    $before = [HostAccept]::InputTick()
    $sent = [HostAccept]::ProbePair($window, $edit, $legacy)
    if ($sent -eq -1) { $unsafe = $true; break }
    [Threading.Thread]::Sleep(40)
    $queued = [HostAccept]::PendingKeys()
    $changed = [HostAccept]::InputTick() -ne $before
    Pump-DeliveryEvents 160
    $focused = [HostAccept]::ProbeFocused($window, $edit)
    $ok = $focused -and ($legacy -or $sent -eq 2) -and $events.down -eq 1 -and
        $events.press -eq 1 -and $events.up -eq 1 -and $editor.Text -ieq 'b'
    $method = if ($legacy) { 'keybd_event' } else { 'SendInput' }
    $count = if ($legacy) { 'n/a' } else { $sent }
    Write-Host ("DELIVERY method=$method control=$control sent=$count inputTickChanged=$changed queued=$queued " +
        "down=$($events.down) press=$($events.press) up=$($events.up) focused=$focused ok=$ok")
    if (!$focused -or [HostAccept]::AutoInputLoaded()) { $unsafe = $true; break }
    if ($ok) { $passed++ }
  }
} finally {
  $form.Close()
  $form.Dispose()
}
$loaded = [HostAccept]::AutoInputLoaded()
if ($loaded) { $unsafe = $true }
Write-Host "DELIVERY_SUMMARY passed=$passed expected=4 unsafe=$unsafe autoInputLoaded=$loaded wall_ms=$($elapsed.ElapsedMilliseconds)"
if ($unsafe) { exit 3 }
if ($passed -ne 4 -or $elapsed.ElapsedMilliseconds -gt 10000) { exit 1 }
exit 0
