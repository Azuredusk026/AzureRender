param(
    [ValidateSet("Debug", "Release")]
    [string]$Config,
    [string]$VcpkgRoot,
    [string]$ToolchainRoot
)

$ErrorActionPreference = "Stop"
& (Join-Path $PSScriptRoot "cli/maintenance/configure_windows.ps1") @PSBoundParameters
exit $LASTEXITCODE
