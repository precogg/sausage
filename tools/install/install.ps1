# Installs a release of the Sausage engine on Windows: its command goes to %LOCALAPPDATA%\Programs\Sausage\bin, and the engine beside it.
#
#   powershell -ExecutionPolicy Bypass -File install.ps1 [-Version 0.0.1] [-Root DIR] [-NoDefault] [-NoPathUpdate]
#   powershell -ExecutionPolicy Bypass -File install.ps1 -Archive sausage-0.0.1-windows-x86_64.zip -Checksums SHA256SUMS.txt
#
# It writes only below the root, and the folder of the command into your own PATH, unless -NoPathUpdate says not to. Nothing is unpacked
# before its SHA-256 is what both the engine's site and its repository say, and each name in the archive has been looked at.
# `sausage toolchain install` does the same (packages/cli/src/install.blood, archive.blood, release.blood), and both use the same
# folders as locks, so the two may run at once. See docs/decisions/0104-releases-versioning-and-installation.md.
#
# For Windows PowerShell 5.1 and later. All of it is in functions, and the last lines start it: half a download does nothing.
[CmdletBinding()]
param(
    [string]$Version = '',
    [Alias('Dir')][string]$Root = '',
    [switch]$NoDefault,
    [string]$Archive = '',
    [string]$Checksums = '',
    [switch]$NoPathUpdate
)
Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

$MostFiles = 20000
$MostBytes = 512MB
$MostText = 1MB
$Target = 'windows-x86_64'
$Plain = '\A(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})\.(0|[1-9][0-9]{0,8})\z'
$script:Held = @()

function Stop-Install([string]$Why) { throw [System.InvalidOperationException]::new($Why) }

# Programs of Windows itself, and none that something else put on the PATH.
function Get-SystemProgram([string]$Name) {
    $path = Join-Path (Join-Path $env:SystemRoot 'System32') $Name
    if (-not (Test-Path -LiteralPath $path)) { Stop-Install "this needs $path, which Windows 10 has since version 1803" }
    $path
}

# Runs a program and gives back its lines. What it says to the error stream is shown when it fails.
function Invoke-Program([string]$Path, [string[]]$Words) {
    $before = $ErrorActionPreference
    # Windows PowerShell takes a line on the error stream for an error of its own.
    $ErrorActionPreference = 'Continue'
    try { $said = & $Path @Words 2>&1 } finally { $ErrorActionPreference = $before }
    $lines = @($said | ForEach-Object { "$_" })
    if ($LASTEXITCODE -ne 0) { Stop-Install "$(Split-Path -Leaf $Path) failed: $($lines -join ' ')" }
    , $lines
}

function Test-Before([string]$A, [string]$B) { [version]$A -lt [version]$B }

# ---- what the makers say ----

function Get-Web([string]$Url, [string]$To, [long]$Most) {
    $words = @('-q', '--globoff', '--proto', '=https', '--proto-redir', '=https', '--tlsv1.2', '-L', '--max-redirs', '5', '--connect-timeout', '15', '--max-time', '600', '--retry', '3',
        '--retry-delay', '2', '-sS', '--max-filesize', "$Most", '-A', "sausage-install ($Target)", '-o', $To, '-w', '%{http_code}', '--url', $Url)
    try { $code = (Invoke-Program (Get-SystemProgram 'curl.exe') $words)[-1] } catch { Stop-Install "cannot get ${Url}: $($_.Exception.Message)" }
    if ($code -cne '200') { Stop-Install "cannot get ${Url}: the server answers $code" }
    if (-not (Test-Path -LiteralPath $To) -or (Get-Item -LiteralPath $To -Force).Length -gt $Most) { Stop-Install "more comes from $Url than should" }
}

# The value `Name` of an object that came out of JSON, or $null.
function Get-Field($Of, [string]$Name) {
    if ($null -eq $Of -or $Of -isnot [System.Management.Automation.PSCustomObject]) { return $null }
    $found = @($Of.PSObject.Properties | Where-Object { $_.Name -ceq $Name })
    if ($found.Count -eq 1) { , $found[0].Value } else { $null }
}

function Read-Json([string]$Path, [string]$From) {
    try { ConvertFrom-Json ([System.IO.File]::ReadAllText($Path)) } catch { Stop-Install "$From cannot be read: $($_.Exception.Message)" }
}

# A file about releases, when it is right in what it says of itself.
function Read-Release([string]$Path, [string]$From) {
    $r = Read-Json $Path $From
    if ("$(Get-Field $r 'schema_version')" -cne '1') { Stop-Install "$From is in another format than this installer reads. Get the present one" }
    if ("$(Get-Field $r 'sequence')" -cnotmatch '\A[1-9][0-9]{0,17}\z') { Stop-Install "$From has no number" }
    $v = "$(Get-Field $r 'version')"
    if ($v -cnotmatch $Plain) { Stop-Install "$From names no version" }
    if ("$(Get-Field $r 'tag')" -cne "v$v") { Stop-Install "$From has the tag of another version" }
    $r
}

function Get-Sum([string]$Path) { (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant() }

# What SHA256SUMS.txt says of a file. Every line in it has to be right.
function Read-Sum([string]$Path, [string]$File, [string]$From) {
    $seen = @{}
    foreach ($line in [System.IO.File]::ReadAllLines($Path)) {
        if ($line -ceq '') { continue }
        if ($line -cnotmatch '\A([0-9a-f]{64}) [ *]([-+._0-9A-Za-z]+)\z' -or $seen.ContainsKey($Matches[2])) { Stop-Install "$From cannot be read" }
        $seen[$Matches[2]] = $Matches[1]
    }
    if (-not $seen.ContainsKey($File)) { Stop-Install "$From does not have $File" }
    $seen[$File]
}

# ---- the archive ----

function Test-Portable([string]$Name) {
    if ($Name -cnotmatch '\A[ -~]+\z' -or $Name -cmatch '[\\:*?"<>|]') { return $false }
    foreach ($part in $Name.Split('/')) {
        if ($part -ceq '' -or $part -cmatch '[. ]\z') { return $false }
        if ($part.Split('.')[0].Trim() -match '\A(con|prn|aux|nul|com[1-9]|lpt[1-9])\z') { return $false }
    }
    $true
}

# Looks at each name in the archive before anything is unpacked, and gives back how many files there are, and how many bytes.
function Test-Archive([string]$Path) {
    Add-Type -AssemblyName System.IO.Compression
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    try { $zip = [System.IO.Compression.ZipFile]::OpenRead($Path) } catch { Stop-Install 'the archive cannot be read' }
    try {
        if ($zip.Entries.Count -eq 0) { Stop-Install 'the archive is refused: it is empty' }
        if ($zip.Entries.Count -gt $MostFiles) { Stop-Install "the archive is refused: it has more than $MostFiles files" }
        $files = 0; $bytes = [long]0
        $place = New-Object 'System.Collections.Generic.Dictionary[string,string]' ([System.StringComparer]::OrdinalIgnoreCase)
        $kind = New-Object 'System.Collections.Generic.Dictionary[string,string]' ([System.StringComparer]::OrdinalIgnoreCase)
        foreach ($e in $zip.Entries) {
            $name = $e.FullName
            $folder = $name.EndsWith('/')
            if ($folder) { $name = $name.Substring(0, $name.Length - 1) }
            if ($name.Length -gt 400 -or -not (Test-Portable $name)) { Stop-Install "the archive is refused: a name is not allowed: $name" }
            # The rights of Unix are in the upper half: 8 is a file and 4 a folder. In the lower one, 0x400 is a link of Windows.
            $about = [long]$e.ExternalAttributes -band 0xFFFFFFFFL
            $type = ($about -shr 28) -band 0xF
            if (($about -band 0x400) -ne 0 -or -not ($type -eq 0 -or ($type -eq 8 -and -not $folder) -or ($type -eq 4 -and $folder))) { Stop-Install "the archive is refused: it has something that is no file and no folder: $name" }
            if ((($about -shr 25) -band 0x7) -ne 0) { Stop-Install "the archive is refused: a file has rights that it may not have: $name" }
            if (-not $folder) {
                $files++; $bytes += $e.Length
                if ($bytes -gt $MostBytes) { Stop-Install "the archive is refused: it unpacks to more than $MostBytes bytes" }
            }
            $parts = $name.Split('/')
            $path = ''
            for ($i = 0; $i -lt $parts.Length; $i++) {
                if ($i -gt 0) { $path += '/' }
                $path += $parts[$i]
                $whole = $i -eq $parts.Length - 1
                $isFile = $whole -and -not $folder
                if ($place.ContainsKey($path)) {
                    $was = ''
                    if ($kind.ContainsKey($path)) { $was = $kind[$path] }
                    if ($place[$path] -cne $path -or $was -ceq 'file' -or $isFile -or ($whole -and $was -ceq 'listed')) { Stop-Install "the archive is refused: two names are for one place: $name" }
                }
                $place[$path] = $path
                if ($whole) { if ($isFile) { $kind[$path] = 'file' } else { $kind[$path] = 'listed' } }
            }
        }
        [pscustomobject]@{ Files = $files; Bytes = $bytes }
    } finally { $zip.Dispose() }
}

function Expand-Release([string]$Path, [string]$Tree) {
    $listed = Test-Archive $Path
    [void][System.IO.Directory]::CreateDirectory($Tree)
    [void](Invoke-Program (Get-SystemProgram 'tar.exe') @('-xf', $Path, '-C', $Tree, '--no-same-owner', '--no-same-permissions'))
    $all = @(Get-ChildItem -LiteralPath $Tree -Recurse -Force)
    if (@($all | Where-Object { ($_.Attributes -band [System.IO.FileAttributes]::ReparsePoint) -ne 0 }).Count -gt 0) { Stop-Install 'something was unpacked that is no file and no folder' }
    $files = @($all | Where-Object { -not $_.PSIsContainer })
    if ($files.Count -ne $listed.Files -or ($files | Measure-Object -Property Length -Sum).Sum -ne $listed.Bytes) { Stop-Install 'what was unpacked is not what the archive lists' }
    if ((Read-Mark $Tree) -cne $Version) { Stop-Install "the archive is not of Sausage $Version" }
    $exe = Join-Path $Tree 'sausage.exe'
    if (-not (Test-Path -LiteralPath $exe -PathType Leaf)) { Stop-Install 'there is no program in the archive' }
    # In a folder of a game it would hand over to the release that the game wants.
    $before = $env:SAUSAGE_TOOLCHAIN
    $env:SAUSAGE_TOOLCHAIN = 'local'
    try { [void](Invoke-Program $exe @('--version')) } catch { Stop-Install "this system does not run the engine: $($_.Exception.Message)" } finally { $env:SAUSAGE_TOOLCHAIN = $before }
}

# ---- the folders that both installers use ----

function Read-Line([string]$Path) { try { [System.IO.File]::ReadAllText($Path).Trim() } catch { '' } }
function Read-Mark([string]$Dir) { Read-Line (Join-Path $Dir '.sausage-version') }
# As the command does it: without a byte order mark, and with the end of line of Unix.
function Write-Line([string]$Path, [string]$Text) { [System.IO.File]::WriteAllText($Path, "$Text`n", (New-Object System.Text.UTF8Encoding $false)) }
function Remove-Tree([string]$Path) { if (Test-Path -LiteralPath $Path) { Remove-Item -LiteralPath $Path -Recurse -Force -ErrorAction SilentlyContinue } }
function Test-Runs([string]$Id) { $Id -cmatch '\A[1-9][0-9]{0,9}\z' -and $null -ne (Get-Process -Id ([long]$Id) -ErrorAction SilentlyContinue) }

# Renames a folder. A program that looks for viruses may have a new file open for a moment.
function Move-Tree([string]$From, [string]$To) {
    for ($i = 1; ; $i++) {
        try { [System.IO.Directory]::Move($From, $To); return } catch { if ($i -ge 20 -or (Test-Path -LiteralPath $To)) { throw } }
        Start-Sleep -Milliseconds 250
    }
}

# Takes a lock, which is a folder with the number of its process in it. The folder is whole before it gets its name, and only one can.
function Lock-Folder([string]$Path) {
    $mine = Join-Path $Chains ".lock-$PID"
    Remove-Tree $mine
    [void][System.IO.Directory]::CreateDirectory($mine)
    Write-Line (Join-Path $mine 'pid') "$PID"
    $nobody = 0
    for ($waited = 0; ; ) {
        if (-not (Test-Path -LiteralPath $Path)) { try { [System.IO.Directory]::Move($mine, $Path); $script:Held += $Path; return } catch { if (-not (Test-Path -LiteralPath $Path) -and $waited -ge 60) { throw } } }
        $owner = Read-Line (Join-Path $Path 'pid')
        if ($owner -ceq '') { $nobody++ } else { $nobody = 0 }
        if ($nobody -gt 10 -or ($nobody -eq 0 -and -not (Test-Runs $owner))) {
            # Whoever had it is gone. If another took it just now, it goes back.
            $gone = Join-Path $Chains ".left-$PID"
            try {
                [System.IO.Directory]::Move($Path, $gone)
                if ((Read-Line (Join-Path $gone 'pid')) -ceq $owner -or (Test-Path -LiteralPath $Path)) { Remove-Tree $gone } else { [System.IO.Directory]::Move($gone, $Path) }
            } catch { Start-Sleep -Milliseconds 100 }
            $nobody = 0
            $waited++
            continue
        }
        if ($waited -ge 60) { Remove-Tree $mine; Stop-Install "another command changes the installed releases: process $owner. Try again when it ended, or delete $Path" }
        $waited++
        Start-Sleep -Seconds 1
    }
}
function Unlock-Folder([string]$Path) {
    Remove-Tree $Path
    $script:Held = @($script:Held | Where-Object { $_ -cne $Path })
}

function Test-Release([string]$V) { $at = Join-Path $Chains "v$V"; (Read-Mark $at) -ceq $V -and (Test-Path -LiteralPath (Join-Path $at 'sausage.exe') -PathType Leaf) }
function Get-Leavings([string]$Name) { @(Get-ChildItem -LiteralPath $Chains -Directory -Force | Where-Object { $_.Name.StartsWith("$Name-", [System.StringComparison]::Ordinal) }) }

# Brings back a release whose replacement did not come, and clears away what commands that were cut off left. Under its lock.
function Repair-Release {
    foreach ($old in Get-Leavings ".trash-$Version") {
        if (-not (Test-Path -LiteralPath $Place) -and (Read-Mark $old.FullName) -ceq $Version) { Move-Tree $old.FullName $Place }
        elseif (Test-Path -LiteralPath $Place) { Remove-Tree $old.FullName }
    }
    foreach ($old in Get-Leavings ".removed-$Version") { Remove-Tree $old.FullName }
    foreach ($old in @(Get-Leavings ".staging-$Version") + @(Get-Leavings '.staging-latest')) { if (-not (Test-Runs $old.Name.Split('-')[-1])) { Remove-Tree $old.FullName } }
}

# Whether the release is there now. If not, the folder `Tree` becomes it, when there is one.
function Confirm-Release([string]$Tree) {
    $lock = Join-Path $Chains ".install-$Version.lock.d"
    Lock-Folder $lock
    Repair-Release
    $there = Test-Release $Version
    if (-not $there) {
        if (Test-Path -LiteralPath $Place) { Stop-Install "$Place is there and is no whole release. Delete it, or run ``sausage toolchain install $Version --force``" }
        if ($Tree -cne '') { Move-Tree $Tree $Place }
    }
    Unlock-Folder $lock
    $there
}

# bin\sausage.exe is a copy, as not everybody may make links. One that runs can be renamed, and not replaced.
function Set-Default {
    $lock = Join-Path $Root '.default.lock.d'
    Lock-Folder $lock
    $note = Join-Path $Root 'default.txt'
    $now = Read-Line $note
    if ($now -cmatch $Plain -and (Test-Release $now) -and (Test-Before $Version $now)) {
        Write-Host "``sausage`` stays at $now, which is newer. ``sausage toolchain default $Version`` changes that"
    } else {
        $bin = Join-Path $Root 'bin'
        [void][System.IO.Directory]::CreateDirectory($bin)
        Get-ChildItem -LiteralPath $bin -Force | Where-Object { $_.Name -cmatch '\Asausage\..*\.(old|next)\z' } | Remove-Item -Force -ErrorAction SilentlyContinue
        $exe = Join-Path $bin 'sausage.exe'
        $next = Join-Path $bin "sausage.$PID.next"
        $old = Join-Path $bin "sausage.$PID.old"
        [System.IO.File]::Copy((Join-Path $Place 'sausage.exe'), $next, $true)
        # Whole under another name first, so that nobody reads half of it.
        $half = "$note.$PID"
        Write-Line $half $Version
        if (Test-Path -LiteralPath $note) { [System.IO.File]::Replace($half, $note, [NullString]::Value) } else { [System.IO.File]::Move($half, $note) }
        $replaces = Test-Path -LiteralPath $exe
        if ($replaces) { [System.IO.File]::Move($exe, $old) }
        try { [System.IO.File]::Move($next, $exe) } catch { if ($replaces) { [System.IO.File]::Move($old, $exe) }; throw }
        Remove-Item -LiteralPath $old -Force -ErrorAction SilentlyContinue
    }
    Unlock-Folder $lock
}

function Update-UserPath {
    $bin = Join-Path $Root 'bin'
    if ($NoPathUpdate) { Write-Host "Put $bin into your PATH to start ``sausage`` from anywhere"; return }
    # Read as it is written: an entry such as %USERPROFILE%\bin has to stay one.
    $key = [Microsoft.Win32.Registry]::CurrentUser.CreateSubKey('Environment')
    try {
        $path = [string]$key.GetValue('Path', '', [Microsoft.Win32.RegistryValueOptions]::DoNotExpandEnvironmentNames)
        $all = @($path.Split(';') | Where-Object { $_ -ne '' })
        if (@($all | Where-Object { [Environment]::ExpandEnvironmentVariables($_).TrimEnd('\') -eq $bin.TrimEnd('\') }).Count -gt 0) { return }
        $key.SetValue('Path', ((@($bin) + $all) -join ';'), [Microsoft.Win32.RegistryValueKind]::ExpandString)
    } finally { $key.Dispose() }
    # This tells the programs that run that something changed.
    [Environment]::SetEnvironmentVariable('SAUSAGE_INSTALL_TOLD', $null, 'User')
    Write-Host "Put $bin into your PATH. Open a new terminal"
}

# ---- where it comes from ----

function Get-Sources {
    $policy = 'https://sausage-engine.org/release/stable.json'
    $repo = "$env:SAUSAGE_TOOLCHAIN_REPO".Trim()
    if ("$env:SAUSAGE_RELEASE_URL" -ne '') { $policy = $env:SAUSAGE_RELEASE_URL.Trim() } elseif ($repo -ceq '') { $repo = 'precogg/sausage' }
    if ($policy -cnotmatch '\Ahttps://[^/?#@"\\\s]+/([^?#@"\\\s]+)?\.json\z') { Stop-Install "SAUSAGE_RELEASE_URL is no https address of a stable.json: $policy" }
    $base = $policy.Substring(0, $policy.LastIndexOf('/'))
    $from = $base; $name = $base
    if ($repo -cne '') {
        if ($repo -cnotmatch '\A[0-9A-Za-z_][-._0-9A-Za-z]{0,99}/[0-9A-Za-z_][-._0-9A-Za-z]{0,99}\z') { Stop-Install "SAUSAGE_TOOLCHAIN_REPO is no owner/repo: $repo" }
        $from = "https://github.com/$repo/releases/download"; $name = $repo
    }
    [pscustomobject]@{ Policy = $policy; Base = $base; From = $from; Name = $name }
}

# What the makers say now: the latest release, those that were taken back, and that it is no older list than one seen before.
function Read-Policy($S, [string]$Dir) {
    $to = Join-Path $Dir 'stable.json'
    Get-Web $S.Policy $to $MostText
    $r = Read-Release $to $S.Policy
    $cache = Join-Path (Join-Path (Join-Path "$env:LOCALAPPDATA" 'sausage') 'cache') 'releases.json'
    if (Test-Path -LiteralPath $cache) {
        $known = Get-Field (Read-Json $cache $cache) 'known'
        foreach ($k in @($known)) {
            if ("$(Get-Field $k 'url')" -ceq $S.Policy -and [long]$r.sequence -lt [long](Get-Field $k 'sequence')) { Stop-Install "$($S.Policy) is older than what this machine has seen. Try again later" }
        }
    }
    $r
}

# Gets the archive of the release, and compares it with what both sides say of it. Gives back its SHA-256.
function Get-Release($S, $R, [string]$About, [string]$Dir) {
    $file = "sausage-$Version-$Target.zip"
    $build = Get-Field (Get-Field $R 'targets') $Target
    if ($null -eq $build) { Stop-Install "there is no Sausage $Version for this system, which is $Target" }
    if ("$(Get-Field $build 'file')" -cne $file) { Stop-Install "$About gives the archive another name than it should have" }
    $sum = "$(Get-Field $build 'sha256')"
    if ($sum -cnotmatch '\A[0-9a-f]{64}\z') { Stop-Install "$About has no SHA-256 of the archive" }
    $size = "$(Get-Field $build 'size')"
    if ($size -cnotmatch '\A[1-9][0-9]{0,8}\z' -or [long]$size -gt $MostBytes) { Stop-Install "$About gives the archive a size that cannot be" }
    $sums = "$($S.From)/v$Version/SHA256SUMS.txt"
    Get-Web $sums (Join-Path $Dir 'sums') $MostText
    if ((Read-Sum (Join-Path $Dir 'sums') $file $sums) -cne $sum) { Stop-Install "$About and $sums do not say the same of the archive. Do not install it, and tell the makers of the engine" }
    Write-Host "Downloading $file ($([Math]::Ceiling([long]$size / 1e6)) MB) from $($S.Name)"
    $to = Join-Path $Dir 'archive.zip'
    Get-Web "$($S.From)/v$Version/$file" $to ([long]$size)
    if ((Get-Item -LiteralPath $to).Length -ne [long]$size) { Stop-Install 'the archive has another size than it should' }
    if ((Get-Sum $to) -cne $sum) { Stop-Install 'the archive is not the one that was published. Do not install it, and tell the makers of the engine' }
    $sum
}

# The same for an archive that is here already.
function Copy-Release([string]$Dir) {
    foreach ($f in $Archive, $Checksums) { if (-not (Test-Path -LiteralPath $f -PathType Leaf)) { Stop-Install "there is no file $f" } }
    if ((Get-Item -LiteralPath $Archive).Length -gt $MostBytes) { Stop-Install "$Archive is too large to be a release" }
    $to = Join-Path $Dir 'archive.zip'
    Copy-Item -LiteralPath $Archive -Destination $to
    $sum = Read-Sum (Resolve-Path -LiteralPath $Checksums).ProviderPath (Split-Path -Leaf $Archive) $Checksums
    if ((Get-Sum $to) -cne $sum) { Stop-Install "$Archive is not the archive that $Checksums tells of" }
    $sum
}

function Install-Sausage {
    if (-not [Environment]::Is64BitOperatingSystem) { Stop-Install 'there is no release for Windows with 32 bits' }
    $script:Version = $Version -creplace '\Av', ''
    if ($Version -cne '' -and $Version -cnotmatch $Plain) { Stop-Install "this is no version: $Version. Write three numbers, as 0.0.1" }
    if ($Root -eq '') { $script:Root = "$env:SAUSAGE_DIR" }
    if ($Root -eq '') { $script:Root = Join-Path (Join-Path $env:LOCALAPPDATA 'Programs') 'Sausage' }
    $script:Root = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Root)
    $asked = $Version
    $source = $null
    if ($Archive -ne '' -or $Checksums -ne '') {
        if ($Archive -eq '' -or $Checksums -eq '') { Stop-Install '-Archive and -Checksums go together' }
        if ((Split-Path -Leaf $Archive) -cnotmatch "\Asausage-([0-9.]+)-$Target\.zip\z" -or $Matches[1] -cnotmatch $Plain) { Stop-Install "$Archive is no archive for this system: it should be named sausage-<version>-$Target.zip" }
        [void]((Split-Path -Leaf $Archive) -cmatch "\Asausage-([0-9.]+)-$Target\.zip\z")
        if ($Version -cne '' -and $Version -cne $Matches[1]) { Stop-Install "$Archive is of $($Matches[1]), and not of $Version" }
        $script:Version = $Matches[1]
    } else {
        if ($env:SAUSAGE_OFFLINE -eq '1') { Stop-Install 'this needs the network, and SAUSAGE_OFFLINE is 1. Pass -Archive and -Checksums' }
        $source = Get-Sources
    }

    $script:Chains = Join-Path $Root 'toolchains'
    [void][System.IO.Directory]::CreateDirectory($Chains)
    # Which version it will be may not be known yet.
    $as = $Version
    if ($as -ceq '') { $as = 'latest' }
    $scratch = Join-Path $Chains ".staging-$as-$PID"
    try {
        Remove-Tree $scratch
        [void][System.IO.Directory]::CreateDirectory($scratch)
        $release = $null
        if ($null -ne $source) {
            $release = Read-Policy $source $scratch
            if ($Version -ceq '') { $script:Version = "$(Get-Field $release 'version')" }
            $revoked = Get-Field $release 'revoked_versions'
            if (@($revoked) -ccontains $Version) { Stop-Install "Sausage $Version was taken back by its makers. Install another one" }
        }
        $script:Place = Join-Path $Chains "v$Version"
        if (Confirm-Release '') { Write-Host "Sausage $Version is there already, in $Place" }
        else {
            $name = 'a file'
            if ($null -eq $source) { $sum = Copy-Release $scratch }
            else {
                $about = $source.Policy
                if ($asked -cne '') {
                    $about = "$($source.Base)/versions/v$Version.json"
                    Get-Web $about (Join-Path $scratch 'version.json') $MostText
                    $release = Read-Release (Join-Path $scratch 'version.json') $about
                    if ("$(Get-Field $release 'version')" -cne $Version) { Stop-Install "$about is about another release" }
                }
                $sum = Get-Release $source $release $about $scratch
                $name = $source.Name
            }
            $tree = Join-Path $scratch 'tree'
            Expand-Release (Join-Path $scratch 'archive.zip') $tree
            Write-Line (Join-Path $tree '.archive-sha256') $sum
            Write-Line (Join-Path $tree '.source-repo') $name
            [void](Confirm-Release $tree)
            Write-Host "Installed Sausage $Version in $Place"
        }
        if (-not $NoDefault) { Set-Default }
        if (Test-Path -LiteralPath (Join-Path (Join-Path $Root 'bin') 'sausage.exe')) { Update-UserPath }
        else { Write-Host "Nothing is in $(Join-Path $Root 'bin') yet: ``$(Join-Path $Place 'sausage.exe') toolchain default $Version`` puts ``sausage`` there" }
        Write-Host '`sausage doctor` says what else this machine needs, and `sausage new my_game` starts a game.'
    } finally {
        foreach ($lock in $script:Held) { Remove-Tree $lock }
        Remove-Tree (Join-Path $Chains ".lock-$PID")
        Remove-Tree $scratch
    }
}

$Chains = ''
$Place = ''
try { Install-Sausage } catch {
    [Console]::Error.WriteLine("sausage-install: $($_.Exception.Message)")
    exit 1
}
exit 0
