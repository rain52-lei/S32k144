param()
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$pythonExe=if($env:BCM_PYTHON){$env:BCM_PYTHON}else{'C:\Users\Administrator\AppData\Local\Programs\Python\Python39\python.exe'}
$venv=Join-Path $root 'build\venv'
$env:TMP=Join-Path $root 'build'
$env:TEMP=$env:TMP
$env:PIP_CACHE_DIR=Join-Path $root 'build\pip-cache'
$env:PYTHONDONTWRITEBYTECODE='1'
New-Item -ItemType Directory -Force -Path $env:TMP | Out-Null
& $pythonExe -B -m venv $venv
if($LASTEXITCODE -ne 0){throw 'Creating G: virtual environment failed'}
& "$venv\Scripts\python.exe" -B -m pip install -r "$root\host\requirements.txt"
if($LASTEXITCODE -ne 0){throw 'Installing host dependency failed'}
Write-Host "Host Python: $venv\Scripts\python.exe"
