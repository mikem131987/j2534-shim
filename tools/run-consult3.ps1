<#
Simple helper script to set the required environment variables and launch Consult3

Usage:
    .\run-consult3.ps1 -ConsultExePath 'C:\Program Files\Consult3\Consult3.exe' -ProviderPath 'C:\Drivers\RealProvider.dll' -LogPath 'C:\Temp\j2534_shim.log'

Parameters:
    -ConsultExePath  Path to the Consult3 executable to launch (required)
    -ProviderPath    Absolute path to the real J2534 provider DLL (required)
    -LogPath         Optional path for the shim log file (defaults to %TEMP%\j2534_shim.log)
    -Wait            If specified, waits for the launched process to exit and returns its exit code
#>

param(
    [Parameter(Mandatory=$true)] [string] $ConsultExePath,
    [Parameter(Mandatory=$true)] [string] $ProviderPath,
    [string] $LogPath = "$env:TEMP\j2534_shim.log",
    [switch] $Wait
)

if (-not (Test-Path $ConsultExePath)) {
    Write-Error "Consult3 executable not found: $ConsultExePath"
    exit 1
}
if (-not (Test-Path $ProviderPath)) {
    Write-Error "Provider DLL not found: $ProviderPath"
    exit 1
}

Write-Host "Setting J2534_PROVIDER=$ProviderPath"
$env:J2534_PROVIDER = $ProviderPath
Write-Host "Setting J2534_SHIM_LOG=$LogPath"
$env:J2534_SHIM_LOG = $LogPath

Write-Host "Launching Consult3: $ConsultExePath"
if ($Wait) {
    $p = Start-Process -FilePath $ConsultExePath -PassThru
    Write-Host "Waiting for Consult3 (PID $($p.Id)) to exit..."
    $p.WaitForExit()
    Write-Host "Consult3 exited with code $($p.ExitCode)"
    exit $p.ExitCode
} else {
    Start-Process -FilePath $ConsultExePath
    Write-Host "Consult3 started (detached). Logs: $LogPath"
}
