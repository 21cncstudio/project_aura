param(
  [string]$Env = "project_aura",
  [Parameter(Mandatory = $true)][string]$Version,
  [ValidateSet("stable", "beta", "recovery")][string]$Channel = "stable",
  [string]$KeyDirectory = (Join-Path $env:USERPROFILE ".project_aura\signing"),
  [string]$OutputRoot = "release-assets",
  [string]$SourceRoot,
  [ValidateSet("idf", "platformio")][string]$BuildSystem = "idf",
  [string]$IdfPath = $env:IDF_PATH,
  [string]$ToolsPath = $env:IDF_TOOLS_PATH,
  [ValidateRange(1, 32)][int]$Jobs = 4,
  [string]$NodePath,
  [string]$RecoveryBinary,
  [string]$RecoveryIdentityPath,
  [switch]$SkipBuild,
  [switch]$AllowDirty
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Security
. (Join-Path $PSScriptRoot "release_identity.ps1")

$toolRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
if (!$SourceRoot) { $SourceRoot = $toolRoot }
$root = Resolve-Path -LiteralPath $SourceRoot
if ($root.Path -ne $toolRoot -and !$SkipBuild) {
  throw "An external source checkout requires an existing stamped build and -SkipBuild."
}
if ($Channel -eq "recovery") {
  throw "Recovery packaging is disabled until its binary is bound to a dedicated post-build artifact identity and physically qualified."
}
Assert-AuraReleaseChannelVersion -Channel $Channel -Version $Version
$privatePath = Join-Path $KeyDirectory "installer-release-private-key.dpapi"
$metadataPath = Join-Path $KeyDirectory "installer-release-key.json"
$notesPath = Join-Path $PSScriptRoot ("../docs/releases/v{0}.md" -f $Version)
$platformioIni = Join-Path $root "platformio.ini"
$node = $NodePath
if (-not $node) {
  $node = (Get-Command node -ErrorAction SilentlyContinue).Source
}
if (-not $node) {
  $node = Join-Path $env:ProgramFiles "nodejs\node.exe"
}
if (-not (Test-Path $node)) {
  $node = Join-Path $env:USERPROFILE ".cache\codex-runtimes\codex-primary-runtime\dependencies\node\bin\node.exe"
}
if (-not (Test-Path $node)) {
  throw "Node.js is required. Install Node.js or pass -NodePath <path-to-node.exe>."
}

Push-Location $root
try {
  if ($AllowDirty) {
    throw "Signed release packages no longer support -AllowDirty. Commit every build input first."
  }
  if (-not $AllowDirty) {
    $dirtyLines = @(& git status --porcelain)
    $statusExitCode = $LASTEXITCODE
    if ($statusExitCode -ne 0) {
      throw "Could not inspect Git working tree state."
    }
    if (-not [string]::IsNullOrWhiteSpace(($dirtyLines -join "`n"))) {
      throw "Git working tree is dirty. Commit or stash changes before creating a signed release."
    }
  }
  if ($root.Path -ne $toolRoot) {
    $toolStatus = @(& git -C $toolRoot status --porcelain)
    if ($LASTEXITCODE -ne 0 -or $toolStatus.Count) { throw "Packaging tools must be in a clean Git checkout." }
  }
  $commit = (& git rev-parse HEAD).Trim()
  if ($LASTEXITCODE -ne 0 -or $commit -notmatch "^[a-f0-9]{40}$") {
    throw "Could not resolve the source Git commit."
  }
} finally {
  Pop-Location
}

if (-not (Test-Path $privatePath) -or -not (Test-Path $metadataPath)) {
  throw "Installer release signing key is missing. Run scripts\create_installer_release_key.ps1 first."
}
if (-not (Test-Path $notesPath)) {
  throw "Release notes are required: $notesPath"
}

if (Test-Path $platformioIni) {
  $iniText = Get-Content -Raw -LiteralPath $platformioIni
  $match = [regex]::Match($iniText, '-DAPP_VERSION=\\?"?([0-9A-Za-z._-]+)\\?"?')
  if ($match.Success -and $match.Groups[1].Value -cne (Get-AuraFirmwareSourceVersion $Version)) {
    throw "Requested version $Version does not match platformio.ini version $($match.Groups[1].Value)."
  }
}

$metadata = Get-Content -Raw -LiteralPath $metadataPath | ConvertFrom-Json
$contract = Get-AuraHardwareContract -Environment $Env
$releaseRoot = Join-Path $root (Join-Path $OutputRoot ("v" + $Version))
$targetRoot = Join-Path $releaseRoot $contract.HardwareTarget
$sourceDir = $targetRoot
$stagingDir = Join-Path ([System.IO.Path]::GetTempPath()) ("aura-release-" + [guid]::NewGuid())
$tempPrivate = Join-Path ([System.IO.Path]::GetTempPath()) ("aura-release-" + [guid]::NewGuid() + ".pem")

try {
  $assetPreparation = @{
    Env = $Env
    Version = $Version
    OutputRoot = $OutputRoot
    SourceRoot = $root.Path
    SkipWebInstallerSync = $true
    BuildSystem = $BuildSystem
    IdfPath = $IdfPath
    ToolsPath = $ToolsPath
    Jobs = $Jobs
  }
  if ($SkipBuild) {
    $assetPreparation["SkipBuild"] = $true
  }
  & (Join-Path $PSScriptRoot "prepare_release_assets.ps1") @assetPreparation
  $layout = Get-AuraReleaseBuildLayout -RepositoryRoot $root -Environment $Env -BuildSystem $BuildSystem
  $identity = Read-AuraBuildIdentity `
    -IdentityPath $layout.IdentityPath `
    -Environment $Env `
    -RepositoryRoot $root

  $effectiveVersion = Get-AuraEffectiveVersion -Version $Version -BuildId $identity.BuildId
  $bundleName = "{0}-v{1}-{2}.aura-release.zip" -f $contract.HardwareTarget, $effectiveVersion, $Channel
  $bundlePath = Join-Path $sourceDir $bundleName

  $protected = [Convert]::FromBase64String((Get-Content -Raw -LiteralPath $privatePath).Trim())
  $privateBytes = [System.Security.Cryptography.ProtectedData]::Unprotect(
    $protected,
    $null,
    [System.Security.Cryptography.DataProtectionScope]::CurrentUser
  )
  [System.IO.File]::WriteAllBytes($tempPrivate, $privateBytes)

  & $node (Join-Path $PSScriptRoot "package_installer_release.mjs") `
    --source $sourceDir `
    --staging $stagingDir `
    --version $Version `
    --channel $Channel `
    --commit $commit `
    --environment $identity.Environment `
    --hardware-profile $identity.HardwareProfile `
    --hardware-target $identity.HardwareTarget `
    --build-id $identity.BuildId `
    --key-id $metadata.key_id `
    --private-key $tempPrivate `
    --notes $notesPath | Out-Null
  if ($LASTEXITCODE -ne 0) {
    throw "Release package validation or signing failed."
  }

  if (Test-Path $bundlePath) {
    throw "Release package already exists: $bundlePath"
  }
  Compress-Archive -Path (Join-Path $stagingDir "*") -DestinationPath $bundlePath -CompressionLevel Optimal
  Write-Host ""
  Write-Host "Signed Aura Admin package created:"
  Write-Host $bundlePath
  Write-Host ""
  Write-Host "Upload this ZIP in Aura Admin -> Firmware & Installers."
} finally {
  Remove-Item -LiteralPath $tempPrivate -Force -ErrorAction SilentlyContinue
  $tempRoot = [System.IO.Path]::GetFullPath([System.IO.Path]::GetTempPath()).TrimEnd('\') + '\'
  $resolvedStaging = [System.IO.Path]::GetFullPath($stagingDir)
  if ($resolvedStaging.StartsWith($tempRoot, [System.StringComparison]::OrdinalIgnoreCase) -and
      (Split-Path -Leaf $resolvedStaging) -match '^aura-release-[a-f0-9-]{36}$') {
    Remove-Item -LiteralPath $resolvedStaging -Recurse -Force -ErrorAction SilentlyContinue
  } else {
    throw "Refusing to clean an unexpected staging path: $resolvedStaging"
  }
}
