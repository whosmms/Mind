# 仅由打包脚本在核实程序、来源与验证报告后调用。公开配置随包，个人资料留在原处。
function New-LingyaOnlineCandidate {
    param(
        [Parameter(Mandatory)][string]$Source,
        [Parameter(Mandatory)][string]$PublicAuthFile,
        [switch]$Isolated
    )
    $ErrorActionPreference = 'Stop'
    $inputFile = Get-Item -LiteralPath $PublicAuthFile
    if ($inputFile.PSIsContainer -or $inputFile.Length -gt 8192 -or
        ($inputFile.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw '请指定仅含项目地址与公开标识的小型 JSON 普通文件。'
    }
    # 仅接受客户端保存的两项标量，拒绝重复字段、注释和附带的私密信息。错误不回显输入。
    $raw = [IO.File]::ReadAllText($inputFile.FullName)
    $url = '"projectUrl"\s*:\s*"https://(?<project>[a-z0-9]{20})\.supabase\.co/?"'
    $key = '"publishableKey"\s*:\s*"(?<public>sb_publishable_[a-zA-Z0-9_-]{16,200})"'
    $pair = [regex]::Match($raw, "\A\s*\{\s*(?:$url\s*,\s*$key|$key\s*,\s*$url)\s*\}\s*\z")
    if (-not $pair.Success -or $pair.Groups['project'].Value -eq 'abcdefghijklmnopqrst' -or
        $pair.Groups['public'].Value -like 'sb_publishable_offline_test*') {
        throw '需要正式 Supabase 项目地址和 Publishable key。禁止测试夹具、管理密钥或多余字段。'
    }
    $json = [ordered]@{
        projectUrl = 'https://' + $pair.Groups['project'].Value + '.supabase.co'
        publishableKey = $pair.Groups['public'].Value
    } | ConvertTo-Json -Compress
    $manifest = Get-Content -LiteralPath (Join-Path $Source '候选程序校验.json') -Raw -Encoding UTF8 | ConvertFrom-Json
    $name = '联网登录_' + $manifest.sourceCommit.Substring(0,7) + '_' + (Get-Date -Format 'yyyyMMdd_HHmmss_fff')
    if ($Isolated) { $name = '仅供隔离验证_' + $name }
    $target = Join-Path (Split-Path $Source -Parent) $name
    New-Item -ItemType Directory -Path $target | Out-Null
    foreach ($part in 'program','样例','说明','许可证') {
        Copy-Item -LiteralPath (Join-Path $Source $part) -Destination $target -Recurse
    }
    $auth = Join-Path $target 'program/online-auth.json'
    if (Test-Path -LiteralPath $auth) { throw '源候选已内置配置，禁止覆盖。' }
    $utf8 = [Text.UTF8Encoding]::new($false)
    [IO.File]::WriteAllText($auth, $json, $utf8)
    $manifest.files = @($manifest.files) + @([ordered]@{
        path = 'online-auth.json'
        sha256 = (Get-FileHash -LiteralPath $auth -Algorithm SHA256).Hash
    })
    [IO.File]::WriteAllText((Join-Path $target '候选程序校验.json'), ($manifest | ConvertTo-Json -Depth 8), $utf8)
    return $target
}
