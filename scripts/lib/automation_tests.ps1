# The target values used by the Win64 Development automation runs.
# An unknown condition leaves both branches eligible for discovery.
function Get-AutomationCondition([string]$Expression, [hashtable]$Defines) {
    $expression = ($Expression -replace '//.*$', '').Trim()
    $unknown = $false
    foreach ($branch in ($expression -split '\|\|')) {
        $value = 1
        foreach ($term in ($branch -split '&&')) {
            $token = $term.Trim()
            $not = $token.StartsWith('!')
            if ($not) { $token = $token.Substring(1).Trim() }
            if (-not $Defines.ContainsKey($token)) { $value = -1; continue }
            if ([bool]$Defines[$token] -eq $not) { $value = 0; break }
        }
        if ($value -eq 1) { return 1 }
        if ($value -eq -1) { $unknown = $true }
    }
    if ($unknown) { return -1 }
    return 0
}

function Get-SourceAutomationTests([string]$Text, [bool]$GameClient) {
    if (-not $Text.Contains('IMPLEMENT_')) { return }
    $defines = @{ WITH_EDITOR = -not $GameClient; SC_WITH_MESH_BUILDER = $GameClient; WITH_DEV_AUTOMATION_TESTS = $true; '0' = $false; '1' = $true }
    $pattern = '(?m)^\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b([^\r\n]*)|IMPLEMENT_\w*AUTOMATION_TEST\w*\(\s*\w+\s*,\s*"([^"]+)"\s*,([^)]*)\)'
    $branches = [Collections.Generic.Stack[hashtable]]::new()
    $active = $true
    foreach ($token in [regex]::Matches($Text, $pattern)) {
        $directive = $token.Groups[1].Value
        if ($directive -eq 'endif') { $active = $branches.Pop().Outer; continue }
        if ($directive) {
            if ($directive -in 'if', 'ifdef', 'ifndef') {
                $branches.Push(@{ Outer = $active; Taken = $false })
            }
            $branch = $branches.Peek()
            $condition = switch ($directive) {
                { $_ -in 'if', 'elif' } { Get-AutomationCondition $token.Groups[2].Value $defines }
                'else' { 1 }
                default { -1 }
            }
            $active = $branch.Outer -and -not $branch.Taken -and $condition -ne 0
            if ($condition -eq 1) { $branch.Taken = $true }
            continue
        }
        $flags = $token.Groups[4].Value
        $context = if ($GameClient) { 'ClientContext|ServerContext' } else { 'EditorContext' }
        $matchesContext = $flags -notmatch '::\w+Context\b' -or $flags -match "::(?:$context)\b"
        [pscustomobject]@{ Name = $token.Groups[3].Value; Flags = $flags; Available = $active -and $matchesContext }
    }
}
