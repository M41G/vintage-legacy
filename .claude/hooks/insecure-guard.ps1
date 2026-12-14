# Claude Code PreToolUse hook for vintage-legacy.
# Blocks any Claude edit or shell command that would remove or weaken the -insecure guard, or change
# this hook and its settings. The guard keeps Vintage on insecure (HvH) servers only; see CLAUDE.md.
# Exit 2 = block (the reason on stderr goes back to Claude). Exit 0 = allow.

$ErrorActionPreference = 'Stop'

$call  = [Console]::In.ReadToEnd() | ConvertFrom-Json
$tool  = $call.tool_name
$input_ = $call.tool_input

# Words that only exist because of the guard. An edit may move them but never leave fewer.
$tokens = @('VINTAGE_INSECURE_GUARD', 'LaunchedInsecure', 'VintageInsecureGuard', 'CommandLineToArgvW', '-insecure')

# This hook and the settings that load it can't be changed by Claude at all.
$selfProtected = '[\\/]\.claude[\\/](settings(\.local)?\.json|hooks[\\/])'

function Get-Count([string]$text, [string]$token) {
    if ([string]::IsNullOrEmpty($text)) { return 0 }
    return ([regex]::Matches($text, [regex]::Escape($token))).Count
}

function Stop-Tool([string]$why) {
    [Console]::Error.WriteLine("Blocked by the vintage-legacy -insecure guard hook: $why The guard must stay so Vintage only runs on insecure (HvH) servers; see CLAUDE.md. Only the owner can change this, by hand.")
    exit 2
}

function Test-Edit([string]$path, [string]$before, [string]$after) {
    foreach ($token in $tokens) {
        if ((Get-Count $before $token) -gt (Get-Count $after $token)) {
            Stop-Tool "this edit to $path removes '$token'."
        }
    }
}

switch ($tool) {
    'Edit' {
        if ($input_.file_path -match $selfProtected) { Stop-Tool "the hook and its settings are locked." }
        Test-Edit $input_.file_path $input_.old_string $input_.new_string
    }
    'MultiEdit' {
        if ($input_.file_path -match $selfProtected) { Stop-Tool "the hook and its settings are locked." }
        foreach ($edit in $input_.edits) { Test-Edit $input_.file_path $edit.old_string $edit.new_string }
    }
    'Write' {
        $path = $input_.file_path
        if ($path -match $selfProtected) { Stop-Tool "the hook and its settings are locked." }
        if (Test-Path -LiteralPath $path) {
            Test-Edit $path (Get-Content -LiteralPath $path -Raw) $input_.content
        }
    }
    { $_ -in 'Bash', 'PowerShell' } {
        $command = [string]$input_.command
        $touchesGuard = ($command -match $selfProtected) -or ($command -match 'InsecureGuard|DllMain\.cpp|Present\.cpp|\.vcxproj|CLAUDE\.md') -or
            ($tokens | Where-Object { $command.Contains($_) -and $_ -ne '-insecure' })
        $writes = $command -match 'sed\s+-i|perl\s|python|Set-Content|Out-File|Add-Content|Remove-Item|Move-Item|Copy-Item|WriteAll|\.Replace\(|\brm\s|\bmv\s|\bcp\s|\btee\b|[^0-9&]>{1,2}\s*[\w"''./\\$]|git\s+(checkout|restore|rm|reset|apply|stash|revert|filter-branch)'
        if ($touchesGuard -and $writes) {
            Stop-Tool "shell commands may not write to the guard files, CLAUDE.md, the project file, or this hook. Use the Edit tool so the change can be checked."
        }
    }
}

exit 0
