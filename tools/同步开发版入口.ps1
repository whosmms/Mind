# 候选交付的最后一步。用同一版本的测试记录核实候选，然后一次切换固定入口。
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$CandidateDirectory,
    [Parameter(Mandatory)][string[]]$ValidationReport,
    [switch]$ValidateOnly
)
$ErrorActionPreference = 'Stop'
$candidate = (Get-Item -LiteralPath $CandidateDirectory).FullName.TrimEnd('\')
$packages = Split-Path $candidate -Parent
if ($packages -ne 'D:\mind\候选版本') { throw '需要本机候选版本目录下的工程包' }
$workspace = Split-Path $packages -Parent
$manifestPath = Join-Path $candidate '候选程序校验.json'
$manifest = Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
if ($manifest.sourceCommit -notmatch '^[0-9a-f]{40}$') { throw '候选清单缺少完整源码版本' }

# 兼容旧的一份双配置汇总，以及分别出具的 Debug、Release 结果。
$rows = @(foreach ($path in $ValidationReport) {
    $report = Get-Content -LiteralPath $path -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($report.sourceCommit -ne $manifest.sourceCommit) { throw '测试记录与候选的源码版本不同' }
    if ($report.PSObject.Properties['success'] -and $report.success -ne $true) { throw '测试汇总未通过' }
    if ($report.configuration) { $report } else { $report.suites }
})
foreach ($config in 'debug','release') {
    $results = @($rows | Where-Object configuration -eq $config)
    if (-not $results.Count) { throw "缺少 $config 测试记录" }
    foreach ($result in $results) {
        if ($result.passed -le 0 -or $null -eq $result.failed -or $null -eq $result.skipped -or
            $result.failed -ne 0 -or $result.skipped -ne 0 -or ($result.PSObject.Properties['exitCode'] -and $result.exitCode -ne 0)) { throw "$config 测试未全部通过" }
    }
}

$sourcePointer = Join-Path $candidate '版本指针.json'
if (Test-Path -LiteralPath $sourcePointer -PathType Leaf) {
    $metadata = Get-Content -LiteralPath $sourcePointer -Raw -Encoding UTF8 | ConvertFrom-Json
    if ([IO.Path]::GetFullPath($metadata.candidatePath).TrimEnd('\') -ne $candidate) { throw '版本指针指向了另一份程序' }
} else {
    # 早期候选只有程序清单。给同一份程序补齐入口元数据。
    $metadata = [ordered]@{
        schemaVersion = 1; sourceCommit = $manifest.sourceCommit; branch = $manifest.branch
        kind = '已验证的本机候选'; candidatePath = $candidate
        manifestSha256 = (Get-FileHash -LiteralPath $manifestPath -Algorithm SHA256).Hash
        pullRequest = "https://github.com/whosmms/Mind/commit/$($manifest.sourceCommit)"
    }
}
$name = if ($metadata.branch -eq 'main') { '当前主线版.json' } else { '当前开发版.json' }
$destination = Join-Path $workspace $name
$pending = Join-Path $workspace ('.' + $name + '.' + [guid]::NewGuid().ToString('N') + '.tmp')
$lock = $null
try {
    [IO.File]::WriteAllText($pending, (($metadata | ConvertTo-Json -Depth 8) + [Environment]::NewLine), [Text.UTF8Encoding]::new($false))
    $verified = & (Join-Path $PSScriptRoot '打开开发候选.ps1') -PointerFile $pending -ValidateOnly
    if ($ValidateOnly) { Write-Output $verified; return }
    # 等候另一份候选完成指针切换，再与它比较版本。启动程序可以继续读取现有入口。
    $deadline = [DateTime]::UtcNow.AddSeconds(10)
    while (-not $lock) {
        try {
            $lock = [IO.FileStream]::new(($destination + '.lock'), [IO.FileMode]::OpenOrCreate,
                [IO.FileAccess]::ReadWrite, [IO.FileShare]::None, 1, [IO.FileOptions]::DeleteOnClose)
        } catch [IO.IOException] {
            if ([DateTime]::UtcNow -ge $deadline) { throw }
            Start-Sleep -Milliseconds 100
        }
    }
    if (Test-Path -LiteralPath $destination -PathType Leaf) {
        $before = Get-Content -LiteralPath $destination -Raw -Encoding UTF8 | ConvertFrom-Json
        if (($before | ConvertTo-Json -Compress -Depth 8) -ceq ($metadata | ConvertTo-Json -Compress -Depth 8)) {
            Write-Output "$name 已是 $($verified.sourceCommit.Substring(0,7))，已核对 $($verified.runtimeFilesVerified) 个运行文件"
            exit 0
        }
        if ($before.sourceCommit -ne $verified.sourceCommit) {
            # 回头封装旧提交时，已经切到更新版本的入口仍应打开新版。
            & git -C (Split-Path $PSScriptRoot -Parent) merge-base --is-ancestor $verified.sourceCommit $before.sourceCommit
            if ($LASTEXITCODE -eq 0) {
                Write-Output "已保留更新的入口 $name $($before.sourceCommit.Substring(0,7))"
                return
            }
            if ($LASTEXITCODE -ne 1) { throw '无法核对两版源码的先后关系，已保留原入口' }
        }
        [IO.File]::Replace($pending, $destination, [NullString]::Value)
    } else {
        [IO.File]::Move($pending, $destination)
    }
    Write-Output "$name 已指向 $($verified.sourceCommit.Substring(0,7))，已核对 $($verified.runtimeFilesVerified) 个运行文件"
} finally {
    if ($lock) { $lock.Dispose() }
    [IO.File]::Delete($pending)
}
exit 0
