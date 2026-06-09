# dev-env.ps1 — put this project's C++ toolchain on PATH for the CURRENT shell.
#
# Why this exists: winget installed the tools and updated the *registry* PATH,
# but a shell that was already open won't see that change until it restarts.
# Dot-source this script to use g++ / cmake / ninja right now:
#
#     . .\scripts\dev-env.ps1
#
# (New shells opened after install already have the toolchain on PATH.)

$toolPaths = @(
    'D:\toolchains\winlibs\mingw64\bin',                     # g++, gcc, gdb, mingw32-make
    'C:\Program Files\CMake\bin',                            # cmake, ctest
    (Join-Path $env:LOCALAPPDATA 'Microsoft\WinGet\Links')  # ninja shim
)

foreach ($p in $toolPaths) {
    if ((Test-Path $p) -and (($env:PATH -split ';') -notcontains $p)) {
        $env:PATH = "$p;$env:PATH"
    }
}

Write-Host ("Toolchain ready:  g++ {0}  |  cmake {1}  |  ninja {2}" -f `
    (& g++ -dumpversion),
    ((& cmake --version | Select-Object -First 1) -replace 'cmake version ', ''),
    (& ninja --version))
