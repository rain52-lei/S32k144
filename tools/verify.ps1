param()
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$pythonExe=if($env:BCM_PYTHON){$env:BCM_PYTHON}elseif(Test-Path "$root\build\venv\Scripts\python.exe"){"$root\build\venv\Scripts\python.exe"}else{'C:\Users\Administrator\AppData\Local\Programs\Python\Python39\python.exe'}
$env:PYTHONDONTWRITEBYTECODE='1'
$env:PYTHONIOENCODING='utf-8'
& (Join-Path $PSScriptRoot 'build.ps1') -Variant all
& (Join-Path $PSScriptRoot 'test.ps1')
& $pythonExe -B "$root\tests\test_host.py"
if($LASTEXITCODE -ne 0){throw 'Python host tests failed; install host/requirements.txt if needed'}
& $pythonExe -B "$root\tools\check_artifacts.py"
if($LASTEXITCODE -ne 0){throw 'Artifact checks failed'}
