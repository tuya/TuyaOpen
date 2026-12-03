# Progress protocol parser tests for export.ps1
$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$Fixtures = Join-Path $PSScriptRoot 'fixtures'
$script:Pass = 0
$script:Fail = 0

function Pass([string]$Name) { $script:Pass++; Write-Host "  PASS  $Name" }
function Fail([string]$Name, [string]$Detail = '') {
    $script:Fail++
    Write-Host "  FAIL  $Name"
    if ($Detail) { Write-Host "        $Detail" }
}

$env:TUYAOPEN_EXPORT_SKIP_MAIN = '1'
. (Join-Path $Root 'export.ps1')

Write-Host "`n== Cold start kind =="
$kind = Get-TuyaExportColdStartKind -Root $Root
if ($kind -in @('full', 'venv_only', 'warm')) {
    Pass "cold start kind valid ($kind)"
} else {
    Fail 'cold start kind valid' $kind
}

Write-Host "`n== IDE host gate =="
$env:TUYAOPEN_EXPORT_IDE = $null
$script:TuyaOpenIdeHost = $false
if (-not $script:TuyaOpenIdeHost) { Pass 'IdeHost false when unset' } else { Fail 'IdeHost false when unset' }
$env:TUYAOPEN_EXPORT_IDE = '1'
$script:TuyaOpenIdeHost = ($env:TUYAOPEN_EXPORT_IDE -eq '1')
if ($script:TuyaOpenIdeHost) { Pass 'IdeHost true when set' } else { Fail 'IdeHost true when set' }
Remove-Item Env:TUYAOPEN_EXPORT_IDE -ErrorAction SilentlyContinue
$script:TuyaOpenIdeHost = $false

Write-Host "`n== Python install line parser =="
$state = @{
    Artifact    = 'cpython'
    TotalMiB    = 0.0
    ReceivedMiB = -1.0
    LastEmitAt  = [datetime]::MinValue
    LastPct     = -1
    LastText    = ''
}
$lines = Get-Content (Join-Path $Fixtures 'python_install_lines.txt')
foreach ($line in $lines) {
    if ([string]::IsNullOrWhiteSpace($line)) { continue }
    Update-TuyaPythonInstallFromUvLine -Line $line -Version '3.12.13' -State $state
}
if ($state.TotalMiB -gt 0 -and $state.ReceivedMiB -ge 0) {
    Pass 'python parser updated state from fixture'
} else {
    Fail 'python parser updated state' "recv=$($state.ReceivedMiB) total=$($state.TotalMiB)"
}

Write-Host "`n== Sync line parser =="
$progressState = New-TuyaUvSyncProgressState
$syncLines = Get-Content (Join-Path $Fixtures 'uv_sync_lines.txt')
foreach ($line in $syncLines) {
    if ([string]::IsNullOrWhiteSpace($line)) { continue }
    Update-TuyaUvSyncFromUvLine -Line $line -TotalPackages 10 -State $progressState
}
if ($progressState.Current -ge 1) {
    Pass "sync parser advanced count ($($progressState.Current))"
} else {
    Fail 'sync parser advanced count'
}

Write-Host "`n== CN tz range =="
foreach ($pair in @(
        @{ Offset = 450; Want = $true }
        @{ Offset = 480; Want = $true }
        @{ Offset = 510; Want = $true }
        @{ Offset = 449; Want = $false }
        @{ Offset = 511; Want = $false }
    )) {
    $got = Test-TuyaCnTzRange -Offset $pair.Offset
    if ($got -eq $pair.Want) {
        Pass "tz range offset=$($pair.Offset) -> $got"
    } else {
        Fail "tz range offset=$($pair.Offset)" "want $($pair.Want) got $got"
    }
}

Write-Host "`n== Region detection & bare-metal probe =="
foreach ($case in @(
        @{ Name = 'only gitee -> China'; Gh = $null; Gt = 60.0; Tz = $false; Want = 'China' }
        @{ Name = 'only github -> Other'; Gh = 80.0; Gt = $null; Tz = $true; Want = 'Other' }
        @{ Name = 'fast github -> Other'; Gh = 150.0; Gt = 50.0; Tz = $true; Want = 'Other' }
        @{ Name = 'slow github -> China'; Gh = 900.0; Gt = 60.0; Tz = $false; Want = 'China' }
        @{ Name = 'both fail -> null'; Gh = $null; Gt = $null; Tz = $true; Want = $null }
    )) {
    $got = Resolve-TuyaRegionFromProbe -GithubMs $case.Gh -GiteeMs $case.Gt -TzIsCn $case.Tz
    if ($got -eq $case.Want) {
        Pass "probe: $($case.Name)"
    } else {
        Fail "probe: $($case.Name)" "want '$($case.Want)' got '$got'"
    }
}

$prevCc = $env:OPEN_COUNTRY_CODE
$prevCn = $env:TUYAOPEN_CN_DOWNLOAD
try {
    Remove-Item Env:OPEN_COUNTRY_CODE -ErrorAction SilentlyContinue
    Remove-Item Env:_TUYA_EXPORTED_COUNTRY_CODE -ErrorAction SilentlyContinue
    $env:TUYAOPEN_CN_DOWNLOAD = '1'
    Invoke-TuyaRegionDetect -Root $Root -ColdKind 'warm'
    if ($env:OPEN_COUNTRY_CODE -eq 'China' -and $script:TuyaUseCnDownload) {
        Pass 'CN=1 exports OPEN_COUNTRY_CODE=China'
    } else {
        Fail 'CN=1 exports OPEN_COUNTRY_CODE=China' "got '$($env:OPEN_COUNTRY_CODE)'"
    }

    $env:TUYAOPEN_CN_DOWNLOAD = '0'
    Invoke-TuyaRegionDetect -Root $Root -ColdKind 'warm'
    if ($env:OPEN_COUNTRY_CODE -eq 'Other' -and (-not $script:TuyaUseCnDownload)) {
        Pass 'CN=0 exports OPEN_COUNTRY_CODE=Other'
    } else {
        Fail 'CN=0 exports OPEN_COUNTRY_CODE=Other' "got '$($env:OPEN_COUNTRY_CODE)'"
    }

    Remove-Item Env:_TUYA_EXPORTED_COUNTRY_CODE -ErrorAction SilentlyContinue
    $env:OPEN_COUNTRY_CODE = 'China'
    $env:TUYAOPEN_CN_DOWNLOAD = '0'
    Invoke-TuyaRegionDetect -Root $Root -ColdKind 'warm'
    $first = $script:TuyaUseCnDownload
    # Re-entering without clearing _TUYA_EXPORTED_COUNTRY_CODE must still honor caller OPEN_COUNTRY_CODE.
    Invoke-TuyaRegionDetect -Root $Root -ColdKind 'warm'
    $second = $script:TuyaUseCnDownload
    if ($first -and $second) {
        Pass 'OPEN_COUNTRY_CODE=China beats CN=0 across re-entry'
    } else {
        Fail 'OPEN_COUNTRY_CODE=China beats CN=0 across re-entry' "first=$first second=$second"
    }

    Remove-Item Env:OPEN_COUNTRY_CODE -ErrorAction SilentlyContinue
    Remove-Item Env:_TUYA_EXPORTED_COUNTRY_CODE -ErrorAction SilentlyContinue
    $env:TUYAOPEN_CN_DOWNLOAD = 'false'
    Invoke-TuyaRegionDetect -Root $Root -ColdKind 'warm'
    if (-not $script:TuyaUseCnDownload) { Pass 'TUYAOPEN_CN_DOWNLOAD=false honored' } else { Fail 'TUYAOPEN_CN_DOWNLOAD=false honored' }

    if ((Test-TuyaReachableHttpStatus -StatusCode 200) -and (Test-TuyaReachableHttpStatus -StatusCode 301) -and (-not (Test-TuyaReachableHttpStatus -StatusCode 407)) -and (-not (Test-TuyaReachableHttpStatus -StatusCode 502))) {
        Pass 'HTTP reachability rejects 407/502 and accepts 200/301'
    } else {
        Fail 'HTTP reachability status filter'
    }

    Restore-TuyaCountryCode
    if ($null -eq $env:OPEN_COUNTRY_CODE) { Pass 'Restore-TuyaCountryCode clears auto-exported var' } else { Fail 'Restore-TuyaCountryCode clears auto-exported var' $env:OPEN_COUNTRY_CODE }
} finally {
    if ($null -eq $prevCc) { Remove-Item Env:OPEN_COUNTRY_CODE -ErrorAction SilentlyContinue } else { $env:OPEN_COUNTRY_CODE = $prevCc }
    if ($null -eq $prevCn) { Remove-Item Env:TUYAOPEN_CN_DOWNLOAD -ErrorAction SilentlyContinue } else { $env:TUYAOPEN_CN_DOWNLOAD = $prevCn }
    Remove-Item Env:_TUYA_EXPORTED_COUNTRY_CODE -ErrorAction SilentlyContinue
    Remove-Item Env:_TUYA_COUNTRY_CODE_SAVED -ErrorAction SilentlyContinue
    Remove-Item Env:_OLD_TUYA_COUNTRY_CODE -ErrorAction SilentlyContinue
}

Write-Host "`n== Core functions exist =="
foreach ($fn in @(
        'Invoke-TuyaExportSetupCore',
        'Invoke-TuyaExportFinalize',
        'Write-TuyaCmdEnvBat',
        'Register-TuyaOpenCommandHelpers',
        'Invoke-TuyaRegionDetect',
        'Resolve-TuyaRegionFromProbe',
        'Invoke-TuyaProbeRegionNative',
        'Test-TuyaReachableHttpStatus',
        'ConvertFrom-TuyaCnDownloadFlag',
        'Restore-TuyaCountryCode',
        'Invoke-TuyaUvSyncHelper',
        'Get-TuyaAnyPythonExe',
        'Test-TuyaNonCnUtc8Timezone',
        'Get-TuyaUvDownloadUrls',
        'Test-TuyaCnTzRange'
    )) {
    if (Get-Command $fn -ErrorAction SilentlyContinue) {
        Pass "$fn defined"
    } else {
        Fail "$fn defined"
    }
}

Write-Host "`n== Summary =="
Write-Host "Pass: $($script:Pass)  Fail: $($script:Fail)"
if ($script:Fail -gt 0) { exit 1 }
exit 0
