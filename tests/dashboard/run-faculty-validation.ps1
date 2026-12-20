param(
    [string]$Build = "build-workspace",
    [int]$Port = 49179
)
$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "../..")).Path
Push-Location $root
try {
    $buildPath = (Resolve-Path $Build).Path
    $api = (Resolve-Path (Join-Path $buildPath "AHS-RTOS-API.exe")).Path
    $ctl = (Resolve-Path (Join-Path $buildPath "AHS-CTL.exe")).Path
    $qa = (New-Item -ItemType Directory -Path (Join-Path $buildPath ("faculty-demo-" + [guid]::NewGuid()))).FullName
    $env:AHS_API_URL = "http://127.0.0.1:$Port"
    $env:AHS_FACULTY_RESULTS = Join-Path $qa "results.json"

    function Start-FacultyApi([string]$DataDirectory = $qa) {
        $child = Start-Process -FilePath $api -WorkingDirectory $DataDirectory -ArgumentList $Port -WindowStyle Hidden -PassThru
        for ($attempt = 0; $attempt -lt 40; $attempt++) {
            if ($child.HasExited) { throw "The isolated API exited during startup." }
            try {
                if ((Invoke-RestMethod "$env:AHS_API_URL/health" -TimeoutSec 1).status -eq "ok") {
                    return $child
                }
            } catch { Start-Sleep -Milliseconds 150 }
        }
        Stop-Process -Id $child.Id -ErrorAction SilentlyContinue
        throw "The isolated API did not start."
    }

    function Invoke-FacultyJson([string]$Route, [object]$Body) {
        Invoke-RestMethod "$env:AHS_API_URL$Route" -Method Post -ContentType "application/json" -Body (
            ConvertTo-Json -InputObject $Body -Depth 10 -Compress
        )
    }

    $server = Start-FacultyApi
    try {
        node tests/dashboard/js/system_test.js
        if ($LASTEXITCODE -ne 0) { throw "Live system tests failed." }
        node tests/dashboard/js/acceptance_check.js
        if ($LASTEXITCODE -ne 0) { throw "Faculty browser tests failed." }

        $cli = @("--api-url", $env:AHS_API_URL, "--state-dir", (Join-Path $qa "terminal"))
        & $ctl @cli task create --id 1 --arrival 0 --deadline 2 --period 20 --priority 0 --phases "cpu:5" | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "Terminal could not stage task 1." }
        & $ctl @cli task create --id 2 --arrival 1 --deadline 3 --period 3 --priority 0 --phases "cpu:1" | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "Terminal could not stage task 2." }
        $profile = & $ctl @cli workload classify --cores 1
        if ($LASTEXITCODE -ne 0 -or -not ($profile -match "^Cores\s+: 1$")) { throw "Terminal classification mismatch." }
        $comparison = & $ctl @cli compare --cores 1
        if ($LASTEXITCODE -ne 0 -or -not ($comparison -match "^Scheduler\s+: Rate Monotonic$")) {
            throw "Terminal and dashboard disagree on the winning policy."
        }
        Write-Output "PASS terminal classification and comparison matched the browser's RM scenario."

        $task = @{id = 1; arrival = 0; priority = 0; deadline = 9; period = 9; phases = @(@{type = "CPU"; duration = 7})}
        $aliasRun = Invoke-FacultyJson "/experiments" @{
            scheduler = "rr"; cores = 1; roundRobinQuantum = 3; workload = @{tasks = @($task)}
        }
        if ($aliasRun.quantum -ne 3 -or $aliasRun.execution.totals.preemptions -ne 2) {
            throw "Quantum alias experiment did not run with the submitted quantum."
        }
        $maxCoreTrial = Invoke-FacultyJson "/comparisons/run" @{
            scheduler = "fcfs"; cores = 64; workload = @{tasks = @($task)}
        }
        if ($maxCoreTrial.execution.per_core.Count -ne 64 -or
            [math]::Abs($maxCoreTrial.execution.capacity_utilization - (1.0 / 64)) -gt 1e-9) {
            throw "64-core capacity result mismatch."
        }
        Write-Output "PASS 64-core capacity boundary and explicit quantum alias."

        $indexBefore = Invoke-RestMethod "$env:AHS_API_URL/experiments/list"
        $stored = @{}
        foreach ($id in $indexBefore.experiments) {
            $stored[$id] = (Invoke-WebRequest "$env:AHS_API_URL/experiments/$id/result").Content
        }
    } finally {
        Stop-Process -Id $server.Id -ErrorAction SilentlyContinue
        $server.WaitForExit()
    }

    $server = Start-FacultyApi
    try {
        $after = Invoke-RestMethod "$env:AHS_API_URL/experiments/list"
        if ((@($after.experiments | Sort-Object) -join ",") -ne (@($indexBefore.experiments | Sort-Object) -join ",")) {
            throw "Stored experiment index changed after restart."
        }
        foreach ($id in $after.experiments) {
            if ((Invoke-WebRequest "$env:AHS_API_URL/experiments/$id/result").Content -cne $stored[$id]) {
                throw "Stored result $id changed after restart."
            }
        }
        $manifest = Invoke-RestMethod "$env:AHS_API_URL/experiments/$($aliasRun.experiment_id)/manifest"
        $replay = Invoke-FacultyJson "/experiments/$($aliasRun.experiment_id)/replay" @{}
        if (-not ($replay.identical -and $replay.validated) -or
            $replay.originalResultHash -cne $manifest.resultHash -or
            $replay.replayedResultHash -cne $manifest.resultHash) {
            throw "Saved Round Robin alias run did not replay with identical validated hashes."
        }
        $next = Invoke-FacultyJson "/experiments" @{scheduler = "fcfs"; cores = 1; workload = @{tasks = @($task)}}
        if ($next.experiment_id -in $after.experiments) { throw "Restart reused a saved experiment ID." }
        Write-Output "PASS API restart preserved $($after.count) results, replay hashes and experiment ID uniqueness."

        $resultPath = Join-Path $qa "experiments/$($aliasRun.experiment_id)/result.json"
        $originalBytes = [IO.File]::ReadAllBytes($resultPath)
        try {
            $document = [Text.Encoding]::UTF8.GetString($originalBytes) | ConvertFrom-Json
            ($document.execution.events | Where-Object type -eq PREEMPTED | Select-Object -First 1).time = 2
            [IO.File]::WriteAllText($resultPath, (ConvertTo-Json -InputObject $document -Depth 20 -Compress))
            $altered = Invoke-FacultyJson "/experiments/$($aliasRun.experiment_id)/replay" @{}
            if ($altered.identical -or $altered.diff -notmatch "trace differs") {
                throw "Replay accepted an altered timeline with unchanged summary values."
            }
        } finally {
            [IO.File]::WriteAllBytes($resultPath, $originalBytes)
        }
        Write-Output "PASS replay detected a changed event with unchanged summary metrics."
    } finally {
        Stop-Process -Id $server.Id -ErrorAction SilentlyContinue
        $server.WaitForExit()
    }

    $blocked = (New-Item -ItemType Directory -Path (Join-Path $qa "blocked-storage")).FullName
    Set-Content -LiteralPath (Join-Path $blocked "experiments") -Value "test fixture"
    $server = Start-FacultyApi $blocked
    try {
        $body = ConvertTo-Json -InputObject @{scheduler = "fcfs"; cores = 1; workload = @{tasks = @($task)}} -Depth 10
        $response = Invoke-WebRequest "$env:AHS_API_URL/experiments" -Method Post -ContentType "application/json" -Body $body -SkipHttpErrorCheck
        if ($response.StatusCode -ne 500 -or ($response.Content | ConvertFrom-Json).error.code -ne "experiment_persistence_failed") {
            throw "An unsaved experiment did not return a persistence failure. $($response.Content)"
        }
        Write-Output "PASS storage failure returns an error without a saved experiment ID."
    } finally {
        Stop-Process -Id $server.Id -ErrorAction SilentlyContinue
        $server.WaitForExit()
    }
    Write-Output "Faculty evidence $env:AHS_FACULTY_RESULTS"
} finally {
    Pop-Location
}
