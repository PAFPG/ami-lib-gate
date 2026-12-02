[CmdletBinding(DefaultParameterSetName = 'Host')]
param(
    [Parameter(Mandatory, ParameterSetName = 'Host')][string]$PackagePath,
    [Parameter(Mandatory, ParameterSetName = 'Host')][string]$TestScript,
    [Parameter(ParameterSetName = 'Host')][string]$FixturePath,
    [Parameter(ParameterSetName = 'Host')][ValidateRange(1, 120)][int]$TimeoutMinutes = 5,
    [Parameter(Mandatory, ParameterSetName = 'Guest')][switch]$Guest
)
$ErrorActionPreference = 'Stop'

if ($Guest) {
    $result = 'C:\package-smoke\result'
    try {
        Start-Transcript -LiteralPath "$result\guest.log" | Out-Null
        try {
            $work = Join-Path $env:USERPROFILE 'package-smoke'
            $package = Join-Path $work 'package'
            $output = Join-Path $work 'work'
            New-Item -ItemType Directory -Path $output -Force | Out-Null
            Expand-Archive -LiteralPath "$PSScriptRoot\package.zip" -DestinationPath $package
            Set-Location -LiteralPath $output
            & "$PSScriptRoot\guest-test.ps1" -PackageRoot $package -FixtureRoot "$PSScriptRoot\fixtures" -WorkRoot $output
            $status = 'PASS: packaged executable passed its Windows Sandbox smoke test.'
        } finally {
            Stop-Transcript | Out-Null
        }
    } catch {
        $status = "FAIL: $($_.Exception.Message)"
    }
    Write-Host $status
    Set-Content -LiteralPath "$result\status.tmp" -Value $status -Encoding UTF8
    Move-Item -LiteralPath "$result\status.tmp" -Destination "$result\status.txt"
    return
}

$launcher = (Get-Command WindowsSandbox.exe -CommandType Application).Source
$sandboxNames = @('WindowsSandbox', 'WindowsSandboxClient')
if (Get-Process -Name $sandboxNames -ErrorAction SilentlyContinue) {
    throw 'Windows Sandbox is already open. Close it before starting this smoke test.'
}
$packageFile = Get-Item -LiteralPath $PackagePath
$guestScript = Get-Item -LiteralPath $TestScript
if ($packageFile.PSIsContainer -or $guestScript.PSIsContainer) { throw 'Expected a ZIP file and a guest test script.' }
if ($FixturePath -and -not (Test-Path -LiteralPath $FixturePath -PathType Container)) {
    throw "Fixture directory not found: $FixturePath"
}

$run = New-Item -ItemType Directory -Path (Join-Path $env:TEMP ('package-sandbox-' + [guid]::NewGuid()))
$startup = New-Item -ItemType Directory -Path "$run\startup"
$result = New-Item -ItemType Directory -Path "$run\result"
$wsb = "$run\smoke.wsb"
$started = $false
$client = $null
try {
    Copy-Item -LiteralPath $PSCommandPath -Destination "$startup\runner.ps1"
    Copy-Item -LiteralPath $guestScript.FullName -Destination "$startup\guest-test.ps1"
    Copy-Item -LiteralPath $packageFile.FullName -Destination "$startup\package.zip"
    $null = New-Item -ItemType Directory -Path "$startup\fixtures"
    if ($FixturePath) {
        Get-ChildItem -LiteralPath $FixturePath -Force | Copy-Item -Destination "$startup\fixtures" -Recurse -Force
    }
    $inputXml = [Security.SecurityElement]::Escape($startup.FullName)
    $resultXml = [Security.SecurityElement]::Escape($result.FullName)
    @"
<Configuration>
  <Networking>Disable</Networking>
  <MappedFolders>
    <MappedFolder><HostFolder>$inputXml</HostFolder><SandboxFolder>C:\package-smoke\startup</SandboxFolder><ReadOnly>true</ReadOnly></MappedFolder>
    <MappedFolder><HostFolder>$resultXml</HostFolder><SandboxFolder>C:\package-smoke\result</SandboxFolder><ReadOnly>false</ReadOnly></MappedFolder>
  </MappedFolders>
  <LogonCommand><Command>cmd.exe /c start "Release smoke test" powershell.exe -NoProfile -NoExit -ExecutionPolicy Bypass -File C:\package-smoke\startup\runner.ps1 -Guest</Command></LogonCommand>
</Configuration>
"@ | Set-Content -LiteralPath $wsb -Encoding UTF8
    Write-Host "Sandbox smoke test: $($packageFile.Name); results: $result"
    Start-Process -FilePath $launcher -ArgumentList "`"$wsb`""
    $started = $true
    $deadline = (Get-Date).AddMinutes($TimeoutMinutes)
    while (-not (Test-Path -LiteralPath "$result\status.txt" -PathType Leaf)) {
        if (-not $client -or $client.HasExited) {
            $client = Get-Process -Name $sandboxNames -ErrorAction SilentlyContinue |
                Where-Object { $_.MainWindowHandle -ne [IntPtr]::Zero } |
                Sort-Object ProcessName -Descending | Select-Object -First 1
        }
        if ((Get-Date) -ge $deadline) { throw "Sandbox smoke test timed out. Inspect $result." }
        Start-Sleep -Seconds 1
    }
    $status = (Get-Content -LiteralPath "$result\status.txt" -Raw).Trim()
    if (-not $status.StartsWith('PASS:')) { throw "$status See $result." }
    Write-Host $status
} finally {
    if ($client -and -not $client.HasExited -and $client.CloseMainWindow()) {
        $deadline = (Get-Date).AddSeconds(15)
        while ((Get-Process -Name $sandboxNames -ErrorAction SilentlyContinue) -and (Get-Date) -lt $deadline) {
            Start-Sleep -Seconds 1
        }
    }
    if ($started -and (Get-Process -Name $sandboxNames -ErrorAction SilentlyContinue)) {
        Write-Warning "Close the Sandbox window manually. Staged inputs remain in $startup."
    } else {
        # The mapped-folder service can release file handles after the window exits.
        for ($attempt = 0; $attempt -lt 5 -and (Test-Path -LiteralPath $startup); $attempt++) {
            try {
                Remove-Item -LiteralPath $startup -Recurse -Force
            } catch {
                if ($attempt -eq 4) { Write-Warning "Could not remove staged inputs: $startup" }
                else { Start-Sleep -Seconds 1 }
            }
        }
        Remove-Item -LiteralPath $wsb -Force -ErrorAction SilentlyContinue
    }
}
