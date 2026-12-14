# 只生成本地夹具，禁止用测试地址连接网络或更新启动入口。
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent
. (Join-Path $PSScriptRoot '准备联网候选.ps1')
$root = Join-Path $repo ('build/validation/online-candidate-' + [guid]::NewGuid().ToString('N'))
$base = Join-Path $root '原候选'
foreach ($part in 'program','样例','说明','许可证') {
    New-Item -ItemType Directory -Path (Join-Path $base $part) -Force | Out-Null
}
$manifest = Join-Path $base '候选程序校验.json'
'{"sourceCommit":"1234567","files":[]}' | Set-Content -LiteralPath $manifest -Encoding UTF8
$file = Join-Path $root '输入.json'
$project = 'https://zzzzzzzzzzzzzzzzzzzz.supabase.co'
$public = 'sb_publishable_' + ('x' * 23)
$valid = [ordered]@{publishableKey=$public; projectUrl=$project + '/'} | ConvertTo-Json
$rejected = @(
    '{}'
    $valid.Replace('https:', 'http:')
    $valid.Replace('.co/', '.co/path')
    $valid.Replace($public, 'sb_secret_fixture')
    $valid.Replace($public, 'eyJ.fixture')
    $valid.Replace($public, 'sb_publishable_offline_test_only_123456')
    $valid.Replace('zzzzzzzzzzzzzzzzzzzz', 'abcdefghijklmnopqrst')
    $valid.Replace('{', '{"password":"fixture",')
    $valid.Replace('{', '{"projectUrl":"duplicate",')
    $valid.Replace($public, $public + '\n')
    (' ' * 8193)
)
foreach ($bad in $rejected) {
    [IO.File]::WriteAllText($file, $bad)
    $failed = $false
    try { $null = New-LingyaOnlineCandidate -Source $base -PublicAuthFile $file }
    catch {
        if ($_.Exception.Message.Contains($public) -or $_.Exception.Message.Contains('fixture')) { throw '错误回显了输入' }
        $failed = $true
    }
    if (-not $failed) { throw '无效配置未被拒绝' }
}
if (@(Get-ChildItem $root -Directory).Count -ne 1) { throw '拒绝前不应创建候选' }
[IO.File]::WriteAllText($file, $valid)
$target = New-LingyaOnlineCandidate -Source $base -PublicAuthFile $file
$path = Join-Path $target 'program/online-auth.json'
$data = Get-Content -LiteralPath $path -Raw -Encoding UTF8 | ConvertFrom-Json
$record = Get-Content -LiteralPath (Join-Path $target '候选程序校验.json') -Raw -Encoding UTF8 | ConvertFrom-Json
if (@($data.PSObject.Properties).Count -ne 2 -or $data.projectUrl -cne $project -or
    $data.publishableKey -cne $public -or $record.files[0].sha256 -cne (Get-FileHash -LiteralPath $path).Hash -or
    (Test-Path -LiteralPath (Join-Path $base 'program/online-auth.json'))) { throw '配置内容、清单或原候选保护异常' }
Write-Output "联网候选测试通过，拒绝 $($rejected.Count) 种无效输入，合法配置已归一并登记 SHA-256。"
