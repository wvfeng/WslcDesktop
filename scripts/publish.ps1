$ErrorActionPreference = 'Stop'
Push-Location "$PSScriptRoot/.."
try {
  & "$PSScriptRoot/test.ps1" release
  $name = 'WslcDesktop.exe'
  $exe = (Get-Item -LiteralPath "out/release/$name").FullName
  # Only Windows 11 system imports may remain. This also catches an accidental /MD build.
  $imports = & dumpbin.exe /nologo /dependents $exe
  if ($LASTEXITCODE) { throw 'dumpbin failed' }
  $dlls = @($imports.Trim() | Where-Object { $_ -match '\.dll$' })
  if ($dlls -notcontains 'kernel32.dll') { throw 'Cannot read EXE dependencies' }
  $system = @('COMCTL32', 'ADVAPI32', 'SHLWAPI', 'USER32', 'GDI32', 'IMM32', 'dwmapi',
              'DWrite', 'icu', 'UIAutomationCore', 'OLEAUT32', 'SHELL32', 'ole32', 'd3d11',
              'KERNEL32', 'comdlg32', 'WINspool')
  foreach ($dll in $dlls) {
    if ($dll -notmatch '^api-ms-win-core-' -and $system -notcontains [IO.Path]::GetFileNameWithoutExtension($dll)) {
      throw "Unexpected DLL dependency: $dll"
    }
  }

  $out = (Get-Item -LiteralPath 'out').FullName
  $publish = Join-Path $out 'publish'
  $folder = Join-Path $publish 'WslcDesktop'
  $zip = Join-Path $publish 'WslcDesktop-win-x64.zip'
  foreach ($path in $out, $publish, $folder) {
    if ((Test-Path -LiteralPath $path) -and ((Get-Item -LiteralPath $path).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
      throw "Unexpected link: $path"
    }
  }
  New-Item -ItemType Directory -Force -Path $publish | Out-Null
  $id = [guid]::NewGuid().ToString('N')
  $verify = Join-Path $out "verify-$id"
  Compress-Archive -LiteralPath $exe -DestinationPath $zip -Force
  Expand-Archive -LiteralPath $zip -DestinationPath $verify
  $checkExe = Join-Path $verify $name
  if (@(Get-ChildItem -LiteralPath $verify -Force).Count -ne 1 -or
      (Get-FileHash -LiteralPath $checkExe).Hash -ne (Get-FileHash -LiteralPath $exe).Hash) {
    throw 'ZIP must contain only the original executable'
  }
  $p = Start-Process -FilePath $checkExe -WorkingDirectory $verify -ArgumentList '--test' -WindowStyle Hidden -Wait -PassThru
  if ($p.ExitCode -ne 0) { throw "ZIP self-test failed ($($p.ExitCode))" }
  if (@(Get-ChildItem -LiteralPath $verify -Force).Count -ne 1) { throw 'Unexpected files after self-test' }

  # Preserve previous multi-file releases outside the new single-file output.
  if ((Test-Path -LiteralPath $folder) -and (Get-ChildItem -LiteralPath $folder -Force | Where-Object Name -ne $name)) {
    $backup = Join-Path $out "previous-release-$id"
    if ((Resolve-Path -LiteralPath $folder).Path -ne "$out\publish\WslcDesktop" -or
        (Split-Path -Parent $backup) -ne $out -or (Test-Path -LiteralPath $backup)) {
      throw 'Unexpected publish path'
    }
    Move-Item -LiteralPath $folder -Destination $backup
    Write-Host "Previous release saved in $backup"
  }
  New-Item -ItemType Directory -Force -Path $folder | Out-Null
  Move-Item -LiteralPath $checkExe -Destination "$folder/$name" -Force
  [IO.Directory]::Delete($verify, $false)
  Get-FileHash -LiteralPath "$folder/$name", $zip -Algorithm SHA256
} finally { Pop-Location }
