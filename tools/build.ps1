param([ValidateSet('boot','app_a','app_b','all')][string]$Variant='all')
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$env:TMP=Join-Path $root 'build'
$env:TEMP=$env:TMP
$env:PYTHONDONTWRITEBYTECODE='1'
$pythonExe=if($env:BCM_PYTHON){$env:BCM_PYTHON}else{'C:\Users\Administrator\AppData\Local\Programs\Python\Python39\python.exe'}
& $pythonExe -B (Join-Path $PSScriptRoot 'configure.py')
if($LASTEXITCODE -ne 0){throw 'Configuration failed'}
& $pythonExe -B (Join-Path $PSScriptRoot 'build.py') --variant $Variant
if($LASTEXITCODE -ne 0){throw 'ARM build failed'}
if($Variant -eq 'all'){
  & $pythonExe -B (Join-Path $PSScriptRoot 'package.py')
  if($LASTEXITCODE -ne 0){throw 'Packaging failed'}
}
