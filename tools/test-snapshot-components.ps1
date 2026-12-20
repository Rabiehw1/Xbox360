# Standalone tests for 64-bit MSYS2 UCRT GCC on Windows.
param([string]$Compiler = 'C:/msys64/ucrt64/bin/g++.exe')
$ErrorActionPreference = 'Stop'
$build = Join-Path ([IO.Path]::GetTempPath()) ("waternoose-test-" + [guid]::NewGuid())
New-Item -ItemType Directory -Path $build | Out-Null
$oldPath = $env:PATH
Push-Location (Split-Path $PSScriptRoot)
try {
    $env:PATH = (Split-Path $Compiler) + ';' + $oldPath
    function Invoke-CheckedTestProcess($exe, [string[]]$arguments) {
        & $exe @arguments
        if ($LASTEXITCODE -ne 0) { throw "$exe failed ($LASTEXITCODE)" }
    }
    foreach ($unit in 'dispatch_barrier', 'register_image', 'guest_memory_image') {
        $binary = Join-Path $build "$unit.exe"
        $data = Join-Path $build "$unit.bin"
        $flags = @('-std=c++23', '-O2', '-Isrc', '-I.', "tools/${unit}_test.cc", '-o', $binary)
        if ($unit -eq 'register_image') {
            # The MSVC-focused platform headers use MSVC intrinsic signatures.
            $flags += @('-mavx2', '-fpermissive')
        } else {
            $flags += @('-Wall', '-Wextra', '-Werror')
        }
        if ($unit -eq 'guest_memory_image') {
            $flags += 'src/xenia/base/guest_memory_image_win.cc'
        }
        Invoke-CheckedTestProcess $Compiler $flags
        if ($unit -eq 'dispatch_barrier') {
            Invoke-CheckedTestProcess $binary @()
        } else {
            Invoke-CheckedTestProcess $binary @('write', $data)
            Invoke-CheckedTestProcess $binary @('read', $data)
            Remove-Item -LiteralPath $data
        }
        Remove-Item -LiteralPath $binary
    }
    [IO.Directory]::Delete($build, $false)
} finally {
    $env:PATH = $oldPath
    Pop-Location
}
