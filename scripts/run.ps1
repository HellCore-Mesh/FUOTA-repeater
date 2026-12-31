# Windows launcher for scripts/builder.py (used by the VS Code tasks).
# Installs Python 3 automatically if it is missing (winget, or the python.org installer).
$ErrorActionPreference = 'Stop'
Set-Location (Join-Path $PSScriptRoot '..')

function Find-Python {
  $cands = @(
    @('py', '-3'),
    @('python'),
    @('python3'),
    @("$env:LOCALAPPDATA\Programs\Python\Python313\python.exe"),
    @("$env:LOCALAPPDATA\Programs\Python\Python312\python.exe"),
    @("$env:ProgramFiles\Python313\python.exe"),
    @("$env:ProgramFiles\Python312\python.exe")
  )
  foreach ($c in $cands) {
    try {
      $exe = $c[0]; $pre = @(); if ($c.Count -gt 1) { $pre = $c[1..($c.Count - 1)] }
      $v = & $exe @pre -c "import sys; print(1 if sys.version_info >= (3, 8) else 0)" 2>$null
      if ($LASTEXITCODE -eq 0 -and "$v".Trim() -eq '1') { return , $c }
    } catch { }
  }
  return $null
}

function Refresh-Path {
  $env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User')
}

$py = Find-Python
if (-not $py) {
  Write-Host '==> Python 3 is missing, installing it ...'
  $done = $false
  if (Get-Command winget -ErrorAction SilentlyContinue) {
    winget install -e --id Python.Python.3.12 --scope user --accept-source-agreements --accept-package-agreements
    $done = ($LASTEXITCODE -eq 0)
  }
  if (-not $done) {
    $url = 'https://www.python.org/ftp/python/3.12.7/python-3.12.7-amd64.exe'
    $tmp = Join-Path $env:TEMP 'python-installer.exe'
    Write-Host "==> Downloading $url"
    Invoke-WebRequest -Uri $url -OutFile $tmp -UseBasicParsing
    Start-Process -Wait -FilePath $tmp -ArgumentList '/quiet', 'InstallAllUsers=0', 'PrependPath=1', 'Include_launcher=1'
  }
  Refresh-Path
  $py = Find-Python
  if (-not $py) { Write-Host 'ERROR: Python install failed - install Python 3.12 from python.org, then restart VS Code.'; exit 1 }
}

# PlatformIO fetches some MeshCore dependencies (Adafruit nRF52 core, CustomLFS) with git
if (($args.Count -gt 0) -and ($args[0] -in @('setup', 'build', 'test')) -and -not (Get-Command git -ErrorAction SilentlyContinue)) {
  Write-Host '==> Git is missing, installing it ...'
  if (Get-Command winget -ErrorAction SilentlyContinue) {
    winget install -e --id Git.Git --scope user --accept-source-agreements --accept-package-agreements
    if ($LASTEXITCODE -ne 0) { winget install -e --id Git.Git --accept-source-agreements --accept-package-agreements }
  }
  Refresh-Path
  if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
    Write-Host 'ERROR: Git install failed - install it from https://git-scm.com/download/win, then restart VS Code.'; exit 1
  }
}

$exe = $py[0]; $pre = @(); if ($py.Count -gt 1) { $pre = $py[1..($py.Count - 1)] }
if ((Get-Location).Path.Length -gt 60) {
  Write-Host "Note: long project path. If the build fails with 'path too long', move the folder to e.g. C:\mcfuota"
}
& $exe @pre 'scripts\builder.py' @args
exit $LASTEXITCODE
