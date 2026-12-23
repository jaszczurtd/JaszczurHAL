<#
.SYNOPSIS
    Run the jh host CLI of this checkout, building it first when its inputs
    changed (scripts\jh_bootstrap.cmake).

.DESCRIPTION
    Needs CMake 3.22+, Git and Visual Studio 2019, 2022 or 2026, or cl.exe in
    PATH with the Ninja generator. A CMake without the generator of the
    installed Visual Studio (2026 before CMake 4.2) builds with Ninja in the
    environment of that installation. The managed checkouts come from the component manager.
    Works in Windows PowerShell 5.1 and PowerShell 7. The environment variables
    JH_BOOTSTRAP_CMAKE, JH_DEPENDENCY_ROOT, JH_OUTPUT_ROOT and JH_JHBASE_DIR
    reach the bootstrap as for scripts/jh.

.PARAMETER Arch
    Process architecture of jh on Windows x64: x64 (default) or x86.

.PARAMETER Generator
    CMake generator for the tool build; empty selects Visual Studio.

.PARAMETER ManagedEnvironment
    Load the host tools saved by runmefirst.ps1 for this checkout. A jh
    already built from these sources runs even when another CMake built it.

.PARAMETER Arguments
    Everything else is passed to jh unchanged.

.EXAMPLE
    scripts\jh.ps1 --version --json
    scripts\jh.ps1 -Arch x86 generate device-defaults --root . --check
#>
# Unbound arguments, including command names such as "generate", belong to jh.
[CmdletBinding(PositionalBinding = $false)]
param(
    [ValidateSet('x64', 'x86')]
    [string]$Arch = 'x64',
    [string]$Generator = '',
    [switch]$ManagedEnvironment,
    [Parameter(ValueFromRemainingArguments = $true)]
    [string[]]$Arguments = @()
)

$RepoRoot = Split-Path -Parent $PSScriptRoot
$Bootstrap = Join-Path $PSScriptRoot 'jh_bootstrap.cmake'
$CMake = if ($env:JH_BOOTSTRAP_CMAKE) { $env:JH_BOOTSTRAP_CMAKE } else { 'cmake' }
if ($ManagedEnvironment) {
    $HostEnvironmentPath = if ($env:JH_WINDOWS_HOST_ENVIRONMENT) {
        $env:JH_WINDOWS_HOST_ENVIRONMENT
    } else {
        Join-Path $RepoRoot '.build\windows\host-environment.json'
    }
    if (Test-Path -LiteralPath $HostEnvironmentPath -PathType Leaf) {
        try {
            $HostState = Get-Content -LiteralPath $HostEnvironmentPath -Raw -Encoding UTF8 |
                ConvertFrom-Json -ErrorAction Stop
            $HostTools = $HostState.tools
        } catch {
            [Console]::Error.WriteLine("jh: cannot read the Windows host environment at $HostEnvironmentPath")
            exit 3
        }
        $ToolDirs = $HostTools.PSObject.Properties |
            Where-Object { $_.Value -is [string] -and $_.Value } |
            ForEach-Object { Split-Path -Parent $_.Value } |
            Where-Object { $_ } | Select-Object -Unique
        if ($ToolDirs) {
            $env:Path = ($ToolDirs -join ';') + ';' + $env:Path
        }
        if ($HostTools.cmake -and !$env:JH_BOOTSTRAP_CMAKE) {
            $CMake = $HostTools.cmake
        }
    }
}
if (-not (Get-Command $CMake -ErrorAction SilentlyContinue)) {
    [Console]::Error.WriteLine('jh: cmake is required to build the host CLI; install CMake 3.22 or newer')
    exit 3
}
$Result = Join-Path ([IO.Path]::GetTempPath()) ('jh-bootstrap-' + [Guid]::NewGuid().ToString('N') + '.txt')
try {
    $Prepared = $false
    if ($ManagedEnvironment) {
        # runmefirst.ps1 builds jh with the CMake it finds first. The saved
        # CMake can be another version, which changes the build key, so take
        # the jh prepared from these sources and build only when there is none.
        & $CMake "-DJH_ROOT=$RepoRoot" "-DJH_ARCH=$Arch" '-DJH_VERIFY_ONLY=ON' `
            "-DJH_RESULT_FILE=$Result" -P $Bootstrap *> $null
        $Prepared = $LASTEXITCODE -eq 0
    }
    if (-not $Prepared) {
        # Progress goes to the console as error output; stdout stays with the tool.
        & $CMake "-DJH_ROOT=$RepoRoot" "-DJH_ARCH=$Arch" "-DJH_GENERATOR=$Generator" `
            "-DJH_RESULT_FILE=$Result" -P $Bootstrap 2>&1 | ForEach-Object { [Console]::Error.WriteLine("$_") }
        if ($LASTEXITCODE -ne 0) {
            exit $LASTEXITCODE
        }
    }
    # CMake writes the result as UTF-8; Windows PowerShell 5.1 would read it
    # as ANSI and lose a non-ASCII path.
    $Executable = (Get-Content -LiteralPath $Result -Raw -Encoding UTF8).Trim()
} finally {
    Remove-Item -LiteralPath $Result -ErrorAction SilentlyContinue
}
if (-not (Test-Path -LiteralPath $Executable -PathType Leaf)) {
    [Console]::Error.WriteLine("jh: the bootstrap published no executable at $Executable")
    exit 3
}
# Set the library generator after the host bootstrap. Native Windows builds
# need a compile database and may use a different generator from jh itself.
if ($ManagedEnvironment -and $Arguments[0] -eq 'ide' -and $Arguments[1] -eq 'library') {
    if (!$env:CMAKE_GENERATOR) { $env:CMAKE_GENERATOR = 'Ninja' }
    if (!$env:JH_COMPONENT_PYTHON -and $HostState.python) {
        $env:JH_COMPONENT_PYTHON = $HostState.python
    }
    if (!$env:JH_MANAGED_BUILD_ROOT -and $HostState.buildRoot) {
        $env:JH_MANAGED_BUILD_ROOT = $HostState.buildRoot
    }
    if (!$env:JH_RISCV_TOOLCHAIN_DIR -and $HostTools.riscv) {
        $env:JH_RISCV_TOOLCHAIN_DIR = Split-Path -Parent (Split-Path -Parent $HostTools.riscv)
    }
}
& $Executable @Arguments
exit $LASTEXITCODE
