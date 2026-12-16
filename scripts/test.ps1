param($Config='release')
$ErrorActionPreference='Stop'
& "$PSScriptRoot/build.ps1" $Config
ctest --test-dir "$PSScriptRoot/../out/$Config" --output-on-failure
if ($LASTEXITCODE) { throw 'Tests failed' }
