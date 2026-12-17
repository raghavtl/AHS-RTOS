[CmdletBinding(SupportsShouldProcess)]
param(
    [string]$ProjectRoot = (Split-Path $PSScriptRoot -Parent),
    [string[]]$StateDir = @()
)

$ErrorActionPreference = 'Stop'
$root = Get-Item -LiteralPath $ProjectRoot
$api = Join-Path $root.FullName 'build/AHS-RTOS-API.exe'
if (!$root.PSIsContainer -or ($root.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
    !(Test-Path -LiteralPath $api -PathType Leaf)) {
    throw 'ProjectRoot must be the AHS-RTOS folder used to launch the API.'
}
$api = (Get-Item -LiteralPath $api).FullName
if (Get-Process -Name 'AHS-RTOS-API' -ErrorAction SilentlyContinue |
    Where-Object { !$_.Path -or $_.Path -eq $api }) {
    throw 'Stop the AHS-RTOS-API for this project before resetting saved runs.'
}

function Get-PlainDirectory([string]$Path) {
    if (!(Test-Path -LiteralPath $Path)) { return }
    $item = Get-Item -LiteralPath $Path -Force
    if (!$item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "Expected a regular directory at $Path."
    }
    return $item
}

$build = Get-PlainDirectory (Join-Path $root.FullName 'build')
$experiments = Get-PlainDirectory (Join-Path $root.FullName 'experiments')
$backupRoot = Join-Path $build.FullName 'demo-reset-backups'
$null = Get-PlainDirectory $backupRoot
$backup = Join-Path $backupRoot (Get-Date -Format 'yyyyMMdd-HHmmss-fffffff')

$archive = @()
if ($experiments) {
    foreach ($run in Get-ChildItem -LiteralPath $experiments.FullName -Directory -Force) {
        if ($run.Name -notmatch '^EXP-[0-9]+$') { continue }
        if ($run.Parent.FullName -ne $experiments.FullName -or
            ($run.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Unexpected experiment directory $($run.FullName)."
        }
        $archive += @{ Source = $run.FullName; Folder = 'experiments'; Name = $run.Name }
    }
}

$sessions = @(
    (Join-Path $env:USERPROFILE '.ahsrtos')
    (Join-Path $root.FullName 'demo-state')
    (Join-Path $build.FullName 'verified-guide-demo-state')
) + $StateDir
if ($env:AHS_CTL_STATE_DIR) { $sessions += $env:AHS_CTL_STATE_DIR }
$visited = @{}
foreach ($path in $sessions) {
    $session = Get-PlainDirectory $path
    if (!$session -or $visited.ContainsKey($session.FullName)) { continue }
    $visited[$session.FullName] = $true
    foreach ($name in @('request.json', 'result.json')) {
        $file = Join-Path $session.FullName $name
        if (!(Test-Path -LiteralPath $file)) { continue }
        $item = Get-Item -LiteralPath $file -Force
        if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw "Unexpected session file $file."
        }
        $archive += @{ Source = $item.FullName; Folder = "session-$($visited.Count)"; Name = $name }
    }
}

if (!$archive.Count) {
    Write-Output 'No experiment runs or staged terminal files to clear.'
    return
}
if ($PSCmdlet.ShouldProcess("$($root.FullName) and the listed terminal sessions",
        "Move $($archive.Count) saved items to $backup")) {
    foreach ($entry in $archive) {
        $folder = Join-Path $backup $entry.Folder
        New-Item -ItemType Directory -Path $folder -Force | Out-Null
        Move-Item -LiteralPath $entry.Source -Destination (Join-Path $folder $entry.Name)
    }
    Write-Output "Saved experiments and staged terminal tasks cleared. Backup: $backup"
}
