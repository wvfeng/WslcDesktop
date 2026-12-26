# Produce a separate installation. Nothing is written to the framework checkout.
param([string]$Source = $env:SUNFLECK_CORE_ROOT)
$ErrorActionPreference = 'Stop'
Push-Location "$PSScriptRoot/.."
try {
  if (!$env:VSCMD_VER) {
    $vs=& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    Import-Module "$vs\Common7\Tools\Microsoft.VisualStudio.DevShell.dll"
    Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64'
  }
  if (!$Source) { $Source = '../SunfleckWorkspace/core' }
  $version = (Get-Content -Raw cmake/Sunfleck.version).Trim()
  $build = "$PWD/out/sdk-$version/debug-build"
  $install = "$PWD/out/sdk-$version/windows-x64-debug"
  cmake -S $Source -B $build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DUI_BUILD_CSHARP=OFF -DUI_BUILD_DEMOS=OFF -DUI_BUILD_TOOLS=ON -DBUILD_TESTING=OFF
  if ($LASTEXITCODE) { throw 'Sunfleck SDK configure failed' }
  cmake --build $build --parallel 6
  if ($LASTEXITCODE) { throw 'Sunfleck SDK build failed' }
  cmake --install $build --prefix $install
  if ($LASTEXITCODE) { throw 'Sunfleck SDK install failed' }
} finally { Pop-Location }
