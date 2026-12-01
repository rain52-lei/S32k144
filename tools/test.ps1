param()
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$out=Join-Path $root 'build\host'
New-Item -ItemType Directory -Force -Path $out | Out-Null
$env:TMP=$out
$env:TEMP=$out
$compiler=if($env:HOST_GCC){$env:HOST_GCC}else{'G:\S32D\S32DS\build_tools\msys32\mingw32\bin\gcc.exe'}
$env:PATH=(Split-Path $compiler -Parent)+';'+$env:PATH
$sources=@('bcm','boot_manager','diagnostic','isotp') | ForEach-Object {Join-Path $root "src\$_.c"}
& $compiler '-std=c99' '-Wall' '-Wextra' '-Werror' '-pedantic' '-O2' '-static' "-I$root\include" @sources "$root\examples\stm32\bcm_link.c" "$root\tests\test_core.c" '-o' "$out\test_core.exe"
if($LASTEXITCODE -ne 0){throw 'Host compilation failed'}
& "$out\test_core.exe"
if($LASTEXITCODE -ne 0){throw 'Core tests failed'}
& $compiler '-std=c99' '-Wall' '-Wextra' '-Werror' '-pedantic' '-O2' '-static' "-I$root\tests\fake_sdk" "-I$root\include" "$root\src\bcm.c" "$root\src\platform_nvm.c" "$root\tests\test_nvm.c" '-o' "$out\test_nvm.exe"
if($LASTEXITCODE -ne 0){throw 'EEPROM test compilation failed'}
& "$out\test_nvm.exe"
if($LASTEXITCODE -ne 0){throw 'EEPROM state machine tests failed'}
& $compiler '-std=c99' '-Wall' '-Wextra' '-Werror' '-pedantic' '-O2' '-static' '-DBCM_EEPROM_ADDRESS_BYTES=1' '-DTEST_EEPROM_ADDRESS_BYTES=1' "-I$root\tests\fake_sdk" "-I$root\include" "$root\src\bcm.c" "$root\src\platform_nvm.c" "$root\tests\test_nvm.c" '-o' "$out\test_nvm_24c02.exe"
if($LASTEXITCODE -ne 0){throw '24C02 compatibility compilation failed'}
& "$out\test_nvm_24c02.exe"
if($LASTEXITCODE -ne 0){throw '24C02 compatibility tests failed'}
& $compiler '-std=c99' '-Wall' '-Wextra' '-Werror' '-pedantic' '-O2' '-static' "-I$root\include" @sources "$root\tests\test_boundaries.c" '-o' "$out\test_boundaries.exe"
if($LASTEXITCODE -ne 0){throw 'Boundary test compilation failed'}
& $compiler '-std=c99' '-Wall' '-Wextra' '-Werror' '-pedantic' '-O2' '-static' "-I$root\include" "$root\src\bcm.c" "$root\tests\can_freshness_peer.c" '-o' "$out\can_freshness_peer.exe"
if($LASTEXITCODE -ne 0){throw 'Freshness peer compilation failed'}
& "$out\test_boundaries.exe"
if($LASTEXITCODE -ne 0){throw 'Boundary tests failed'}
& $compiler '-std=c99' '-Wall' '-Wextra' '-Werror' '-pedantic' '-O2' '-static' "-I$root\tests\fake_sdk" "-I$root\include" "$root\src\platform_can.c" "$root\tests\test_can.c" '-o' "$out\test_can.exe"
if($LASTEXITCODE -ne 0){throw 'CAN platform test compilation failed'}
& "$out\test_can.exe"
if($LASTEXITCODE -ne 0){throw 'CAN platform tests failed'}
