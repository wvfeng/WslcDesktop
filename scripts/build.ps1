param([ValidateSet('debug','release','relwithdebinfo')]$Config='release')
$ErrorActionPreference='Stop'
Push-Location "$PSScriptRoot\.."
try {
  $hash=(Get-FileHash vcpkg.json).Hash
  $triplet = if ($Config -eq 'release') { 'x64-windows-static' } else { 'x64-windows-static-md' }
  $deps = if ($Config -eq 'release') { 'out/deps-mt' } else { 'out/deps' }
  if (!(Test-Path "$deps/$triplet/include/nlohmann/json.hpp") -or !(Test-Path "$deps/$triplet/lib/archive.lib") -or !(Test-Path "$deps/$triplet/include/yaml-cpp/yaml.h") -or ((Test-Path "$deps/manifest.sha256") -and (Get-Content "$deps/manifest.sha256") -ne $hash)) {
    vcpkg install --triplet $triplet "--x-install-root=$deps"
    if ($LASTEXITCODE) { throw 'vcpkg failed' }
  }
  Set-Content -Path "$deps/manifest.sha256" -Value $hash
  if (!$env:VSCMD_VER) {
    $vs=& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
    Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64'
  }
  if ($Config -eq 'debug' -and !$env:SUNFLECK_SDK_ROOT) {
    $versionFile = 'lib/cmake/Sunfleck/SunfleckConfigVersion.cmake'
    $version = (Get-Content -Raw cmake/Sunfleck.version).Trim()
    $candidates = @("../SunfleckWorkspace/sdk/local/windows-x64-debug/$versionFile",
                    "out/sdk-$version/windows-x64-debug/$versionFile", "out/sdk-debug/$versionFile")
    if (!($candidates | Where-Object { (Test-Path -LiteralPath $_) -and (Select-String -LiteralPath $_ -SimpleMatch "set(PACKAGE_VERSION `"$version`")" -Quiet) })) {
      & "$PSScriptRoot/prepare-sdk.ps1"
    }
  }
  cmake --preset $Config
  if ($LASTEXITCODE) { throw 'CMake configure failed' }
  cmake --build --preset $Config --parallel 6
  if ($LASTEXITCODE) { throw 'Build failed' }
} finally { Pop-Location }
