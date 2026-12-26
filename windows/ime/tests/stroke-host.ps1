# Dot-sourced by host-acceptance.ps1. Never send input after focus changes.
function Test-StrokeHost([IntPtr]$window, [IntPtr]$focus, [uint32]$hostPid, [scriptblock]$readText) {
  $module = @(Get-Process -Id $hostPid -Module | Where-Object FileName -EQ $installed)
  $same = $module.Count -eq 1 -and (Get-FileHash -LiteralPath $module[0].FileName).Hash -eq $buildHash
  Check $same 'stroke host loaded the exact verified TSF DLL'
  if (!$same) { return }
  function Assert-StrokeTarget {
    if ([HostAccept]::GetForegroundWindow() -ne $window -or [HostAccept]::Gui($window).focus -ne $focus -or
        ($NativeHost -eq 'Notepad' -and !(Test-NotepadTarget $window $leaf -WithoutActivating))) {
      throw 'Stroke test lost its isolated editing target'
    }
  }
  function Get-StrokePopup {
    $popup = [HostAccept]::VisibleCandidate($hostPid)
    if ($popup -ne [IntPtr]::Zero -and [HostAccept]::GetProp($popup, 'AutoInputStrokeExpanded') -ne [IntPtr]::Zero) {
      return $popup
    }
    return [IntPtr]::Zero
  }
  function Open-StrokeMenu {
    Assert-StrokeTarget
    $menu = Use-NativeMenu $window $focus 5 240
    if (!$menu.clicked -or !$menu.foreground -or !$menu.focus -or $menu.labels[4] -ne '笔画查字…') {
      throw 'Missing native stroke command or editor focus lost'
    }
    Pump 60
    Assert-StrokeTarget
    return Get-StrokePopup
  }
  function Send-StrokeKey([byte]$vk) {
    Assert-StrokeTarget
    if ((Get-StrokePopup) -ne $picker) { throw 'Picker no longer visible' }
    Tap $vk -DelayMs 8
    Pump 30
    Assert-StrokeTarget
  }
  function Click-StrokeButton([int]$column, [int]$y) {
    Assert-StrokeTarget
    $r = [HostAccept+Rect]::new()
    if ((Get-StrokePopup) -ne $picker -or ![HostAccept]::ScreenBounds($picker, [ref]$r)) {
      throw 'Picker is not at the verified target'
    }
    $point = [HostAccept+StrokePoint]::new()
    $point.x = $r.left + [int](($r.right - $r.left) * ($column + 0.5) / 5)
    $point.y = $r.top + [int](($r.bottom - $r.top) * $y / 100)
    if ([HostAccept]::StrokeWindowFromPoint($point) -ne $picker -or ![HostAccept]::SetCursorPos($point.x, $point.y)) {
      throw 'Picker is obscured'
    }
    [HostAccept]::mouse_event(2,0,0,0,[UIntPtr]::Zero)
    [HostAccept]::mouse_event(4,0,0,0,[UIntPtr]::Zero)
    Pump 65
    Assert-StrokeTarget
  }

  if ($ProgrammerCase -eq 'StrokeReadOnly') {
    if ($NativeHost -ne 'WinForms') { throw 'StrokeReadOnly requires WinForms' }
    $box.ReadOnly = $true
    try {
      Pump 60
      $panel = Open-StrokeMenu
      Check ($box.ReadOnly -and $panel -eq [IntPtr]::Zero -and (& $readText) -ceq '') 'read-only control rejects the menu command'
    } finally { $box.ReadOnly = $false }
    return
  }

  $picker = Open-StrokeMenu
  Check ($picker -ne [IntPtr]::Zero) 'independent stroke command opens and retains editor focus'
  if ($picker -eq [IntPtr]::Zero) { return }
  if ($ProgrammerCase -eq 'StrokeMouse') {
    foreach ($column in 1,4,1,4,0) { Click-StrokeButton $column 47 }
  } else {
    if ($ProgrammerCase -eq 'StrokeKeys') {
      foreach ($ch in 'hshz'.ToCharArray()) { Send-StrokeKey (Get-TestVk $ch) }
      Send-StrokeKey 0x22
      Save-TestEmojiImage $picker "$NativeHost-stroke-hshz-page2.png"
      Send-StrokeKey 0x21
      Send-StrokeKey 0x08
      Send-StrokeKey 0x2E
    }
    foreach ($ch in 'szszh'.ToCharArray()) { Send-StrokeKey (Get-TestVk $ch) }
  }
  Pump 100
  Assert-StrokeTarget
  Check ((& $readText) -ceq '' -and (Get-StrokePopup) -eq $picker) 'unconfirmed strokes never enter the document'
  Save-TestEmojiImage $picker "$NativeHost-$ProgrammerCase-szszh.png"
  if ($ProgrammerCase -eq 'StrokeCancel') {
    Send-StrokeKey 0x1B
    Check ((& $readText) -ceq '' -and (Get-StrokePopup) -eq [IntPtr]::Zero) 'Escape cancels without writing'
    $picker = Open-StrokeMenu
    Send-StrokeKey 0x53
    $other = [System.Windows.Forms.Form]::new()
    try {
      $other.Text = 'AutoInput focus-loss check'
      $other.Show()
      $other.Activate()
      Pump 200
      Check ([HostAccept]::GetForegroundWindow() -eq $other.Handle -and (Get-StrokePopup) -eq [IntPtr]::Zero) 'focus loss closes the old picker'
    } finally { $other.Close(); $other.Dispose() }
    Pump 100
    Check ((& $readText) -ceq '') 'focus loss leaves document unchanged'
    return
  }
  if ($ProgrammerCase -eq 'StrokeMouse') {
    Click-StrokeButton 2 70
  } else {
    Send-StrokeKey 0x27
    Send-StrokeKey 0x27
    Send-StrokeKey 0x0D
  }
  Pump 120
  Assert-StrokeTarget
  $text = & $readText
  Check ($text -ceq '凹' -and (Get-StrokePopup) -eq [IntPtr]::Zero) "$NativeHost $ProgrammerCase exactly one U+51F9 in original editor"
}
