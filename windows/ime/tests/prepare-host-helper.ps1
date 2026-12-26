# Compile the embedded HostAccept helper only during explicit test preparation.
param([string]$BuildDir = (Join-Path $PSScriptRoot '../build-debug'))
$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot 'host-acceptance.ps1'
$helper = Join-Path (Resolve-Path -LiteralPath $BuildDir).Path 'HostAccept.dll'
$match = [regex]::Match([IO.File]::ReadAllText($source), '(?s)Add-Type @"\r?\n(.*?)\r?\n"@')
if (-not $match.Success) { throw 'Missing HostAccept definition' }
$assembly = Join-Path $BuildDir ('HostAccept-' + [guid]::NewGuid().ToString('N') + '.dll')
Add-Type -TypeDefinition $match.Groups[1].Value -OutputAssembly $assembly
Move-Item -LiteralPath $assembly -Destination $helper -Force
@((Get-FileHash -LiteralPath $source).Hash, (Get-FileHash -LiteralPath $helper).Hash) |
  Set-Content -LiteralPath "$helper.sha256" -Encoding ascii
