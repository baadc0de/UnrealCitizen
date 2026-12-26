# What was checked with which engine commit, for scripts/engine_sync.ps1 -Promote: -Build and scripts/ue_tests.ps1 -Full
# each leave a record when they succeed, and a commit is promoted only on both. The records are this checkout's
# (out/engine-sync/<step>.json), like the binaries and the run they speak of, and speak of the last attempt: a step
# withdraws its record when it begins (a build the tests' too, which ran on what it replaces). A step holds the locks below
# from before that until it has ended, and -Promote while it reads: so there is no other attempt between.
# Dot-source this file.
. "$PSScriptRoot\dlss.ps1"

function Get-EngineEvidencePath([string]$Root, [string]$Step) { Join-Path $Root "out\engine-sync\$Step.json" }

# $LASTEXITCODE is the exit code of the last program that started. One that cannot start (missing, denied) leaves it as it was,
# and under ErrorActionPreference=Continue the script goes on: an earlier program's 0 would be read as its success. So this
# comes before every call whose exit code decides something. It is read as $global:LASTEXITCODE, which is the one PowerShell sets: a caller
# in the same session can have a $LASTEXITCODE of its own, and a plain one would be that.
function Reset-ExitCode { $global:LASTEXITCODE = 9009 }

# What the environment adds to a build or an editor, as far as we know it: UE-CmdLineArgs to the editor's command line; what UnrealBuildTool
# reads (IsBuildMachine groups the sources in another way); what Visual C++'s compiler, assembler and linker read, and what a developer prompt
# sets, by which the compiler and the Windows SDK are picked. Then what makes cargo build something else (another compiler, its flags, a
# profile, a crate's feature), and what the cc crate reads, which builds the C and assembler in our crates. With one of them a run is another
# than the one a record speaks of. Their names alone: what is printed goes into a pull request, and a value can hold a password.
function Get-EnvironmentSwitches {
    $switch = '^(UE-CmdLineArgs|UBT_.+|IsBuildMachine|' +
              '_?CL_?|_?LINK_?|ML|ML64|(EXTERNAL_)?INCLUDE|LIB|LIBPATH|VCINSTALLDIR|VSINSTALLDIR|VCToolsVersion|VisualStudioVersion|VSCMD_.+|Windows(SDK|Library).+|UniversalCRTSdkDir|UCRTVersion|' +
              'RUSTFLAGS|RUSTC|RUSTC_.+|RUSTUP_TOOLCHAIN|CARGO_ENCODED_RUSTFLAGS|CARGO_INCREMENTAL|CARGO_(BUILD|TARGET|PROFILE|UNSTABLE|FEATURE|CFG)_.+|' +
              'CRATE_CC_.+|CROSS_COMPILE|((HOST|TARGET)_)?(CC|CXX|NVCC|CFLAGS|CXXFLAGS|CXXSTDLIB|AR|ARFLAGS|RANLIB|RANLIBFLAGS)(_.+)?)$'
    $variables = [Environment]::GetEnvironmentVariables()
    foreach ($name in ($variables.Keys | Sort-Object)) {
        if ($variables[$name] -and $name -match $switch -and $name -notmatch '^CARGO_(BUILD_)?TARGET_DIR$|^CARGO_BUILD_JOBS$') { "`$env:$name" } # (where, and how many at a time)
    }
}

# A git command's lines. An error when it fails, and when it could not look into a folder, which it only warns of. (Paths beyond 260
# characters are nothing special to cargo, so git is to follow them whatever the checkout's setting is.)
# (core.ignorecase=false: in a folder that tells upper from lower case, git otherwise takes foo.h for the tracked Foo.h, and names no other file.)
function Read-Git([string]$Repository, [string[]]$GitArgs) {
    $ErrorActionPreference = 'Continue'
    Reset-ExitCode
    $all = @(& git -C $Repository -c core.quotepath=true -c core.ignorecase=false -c core.longpaths=true -c core.safecrlf=false -c advice.addEmbeddedRepo=false @GitArgs 2>&1)
    $code = $global:LASTEXITCODE
    $said = @($all | Where-Object { $_ -is [Management.Automation.ErrorRecord] } | ForEach-Object { $_.ToString() })
    if ($code -ne 0) { throw "git $($GitArgs[0]) failed ($code) in ${Repository}: $($said -join ' ')" }
    $unread = @($said -match 'could not open directory')
    if ($unread) { throw "git $($GitArgs[0]) in ${Repository}: $($unread[0])" }
    return , @($all | Where-Object { $_ -isnot [Management.Automation.ErrorRecord] })
}
# A path as git prints it: one with other than ASCII characters in quotation marks, its bytes in octal.
function ConvertFrom-GitPath([string]$Path) {
    if (-not $Path.StartsWith('"')) { return $Path }
    $bytes = foreach ($m in [regex]::Matches($Path.Substring(1, $Path.Length - 2), '\\([0-7]{3})|\\?(.)')) { if ($m.Groups[1].Success) { [Convert]::ToByte($m.Groups[1].Value, 8) } else { [byte][char]$m.Groups[2].Value } }
    [Text.Encoding]::UTF8.GetString([byte[]]$bytes)
}
# The lines of a git command that prints nothing but paths, as paths.
function Read-GitPath([string]$Repository, [string[]]$GitArgs) {
    return , @(foreach ($line in (Read-Git $Repository $GitArgs)) { if ($line.StartsWith('"')) { ConvertFrom-GitPath $line } else { $line } })
}

# What git does not track in the engine's folders is the commit's all the same when its manifest names it (what Setup.bat
# and GitDependencies download), and is nothing the build starts from when it is the build's own product. Only its place tells that:
# Intermediate and Binaries directly beside a plugin's tracked descriptor or in a platform's folder; obj and bin directly beside a
# tracked C# project (uatobj and uatbin where RunUAT builds it); Python's caches; what GenerateProjectFiles.bat and the IDEs write into
# the root, and beside a project of UnrealBuildTool's plugins (Test-PluginProps). Anywhere else these names are folders like others, whose files are compiled. Everything else counts as a
# change, whatever its name: a source file of any type, a .ubtignore, which takes a folder out of the build, a text file in Engine/Build
# that marks a kind of installation. Not looked at: settings (Engine/Config, BuildConfiguration.xml), which are the machine's, like its
# compiler; one that the commit has, or that its manifest downloads, is compared like any other file.
$enginePlaces = @('Engine/Source', 'Engine/Plugins', 'Engine/Shaders', 'Engine/Platforms', 'Engine/Restricted', 'Engine/Build'),
                @(':(glob)*', ':(glob)Engine/*') # the files directly in the root and in Engine (MSBuild's Directory.Build.props)
$engineGenerated = '/__pycache__/[^/]*\.pyc$|^(\.uedependencies|\.vsconfig|\.ignore|compile_commands\.json|[^/]+\.(sln|slnx|code-workspace|user))$'
$engineProducts = [regex]'/(Intermediate|Binaries|obj|uatobj|bin|uatbin)(?=/)'
# Text the build reads, by extension (what UnrealBuildTool compiles or hashes for a module, C#, shaders, descriptors, Verse): never a
# product in Binaries or bin, and in obj only what MSBuild writes there.
$engineSourceFile = '\.(h|isph|cpp|cxx|ixx|c|cc|m|mm|swift|rc|ispc|proto|hpp|hh|hxx|inl|inc|rc2|cs|csproj|props|targets|usf|ush|hlsl|glsl|uplugin|verse|vmodule)$'
$msbuildFile = '\.(cs|props|targets)$'

# SHA-1 of many files at once (the downloads are 130,000, near 100 GB: a minute or two). For each: whether it is the one given. One
# that cannot be read is an error.
function Test-FileHashes([string[]]$Paths, [string[]]$Sha1) {
    if (-not ('EngineEvidence.Files' -as [type])) {
        Add-Type -TypeDefinition @'
namespace EngineEvidence {
    public static class Files {
        public static bool[] Match(string[] paths, string[] sha1) {
            var same = new bool[paths.Length];
            var degree = new System.Threading.Tasks.ParallelOptions { MaxDegreeOfParallelism = System.Math.Max(4, System.Environment.ProcessorCount / 2) };
            System.Threading.Tasks.Parallel.For(0, paths.Length, degree, i => {
                try {
                    using (var hash = new System.Security.Cryptography.SHA1Cng())
                    using (var file = new System.IO.FileStream(paths[i], System.IO.FileMode.Open, System.IO.FileAccess.Read, System.IO.FileShare.ReadWrite | System.IO.FileShare.Delete, 1 << 20, System.IO.FileOptions.SequentialScan))
                        same[i] = System.BitConverter.ToString(hash.ComputeHash(file)).Replace("-", "").Equals(sha1[i], System.StringComparison.OrdinalIgnoreCase);
                }
                catch (System.Exception e) { throw new System.IO.IOException(paths[i] + ": " + e.Message); }
            });
            return same;
        }
    }
}
'@ -ReferencedAssemblies System.Core -ErrorAction Stop
    }
    try { , [EngineEvidence.Files]::Match($Paths, $Sha1) } catch { throw $_.Exception.GetBaseException().Message } # (of a crowd, the first)
}

# A tracked file whose bytes are not the commit's although git status, which goes by size and time, does not list it; '' when there is
# none. By way of an index made here: it knows no times, so git reads every file (250,000, under a minute).
function Get-UnseenChange([string]$Engine) {
    $ErrorActionPreference = 'Continue'
    $index = Join-Path ([IO.Path]::GetTempPath()) "engine_evidence-$PID.index"
    $callers = $env:GIT_INDEX_FILE
    try {
        $env:GIT_INDEX_FILE = $index
        Reset-ExitCode
        & git -C $Engine read-tree HEAD
        if ($global:LASTEXITCODE -ne 0) { throw "git cannot read the engine's commit" }
        $null = & git -C $Engine update-index -q --refresh # (its exit code says that some differ)
        Reset-ExitCode
        $listed = @(& git -C $Engine -c core.quotePath=true diff-files --raw)
        if ($global:LASTEXITCODE -ne 0) { throw "git cannot compare the engine's files" }
        foreach ($line in $listed) {
            # Upstream has files with line ends that its own .gitattributes would take out: git calls each of them changed in a new
            # index. The same bytes are the same file.
            $entry, $file = $line -split "`t", 2
            $file = ConvertFrom-GitPath $file
            $status = $entry.Split(' ')
            if ($status[4] -eq 'D') { return $file }
            Reset-ExitCode
            $here = [string](& git -C $Engine hash-object --no-filters -- $file)
            if ($global:LASTEXITCODE -ne 0) { throw "git cannot read $file" }
            if ($here -ne $status[2]) { return $file }
        }
        return ''
    }
    finally {
        $env:GIT_INDEX_FILE = $callers
        foreach ($left in $index, "$index.lock") { if (Test-Path -LiteralPath $left) { Remove-Item -LiteralPath $left -Force } }
    }
}

# What git status keeps quiet about; '' when there is nothing. A tracked file that git was told not to look at (assume-unchanged, skip-worktree) is not in its list,
# changed or not, and with skip-worktree it can also be missing (a sparse checkout), while UnrealBuildTool compiles the files it finds. A folder that was a repository of its own
# when it was added is one entry, without any of its files.
function Get-Unlisted([string]$Engine) {
    $files = Read-Git $Engine 'ls-files', '-v', '--stage'
    $name = { ConvertFrom-GitPath ($args[0] -split "`t", 2)[1] }
    $hidden = @($files -cmatch '^([a-z]|S) ')
    if ($hidden) { return "$($hidden.Count) tracked engine files are hidden from git status or not checked out (git update-index --no-assume-unchanged / --no-skip-worktree <file>, git sparse-checkout disable; first: $(& $name $hidden[0]))" }
    $links = @($files -cmatch '^. 160000 ')
    if ($links) { return "$(& $name $links[0]) was a repository of its own when it was added, so the commit has none of its files: git rm --cached it, move the .git in it out of the engine, add it again and commit" }
    return ''
}

# GitDependencies' files are XML: the manifest, which names every download with its SHA-1, and its record of what it wrote. Read by .NET's
# serializer, so that what is no entry (one in a comment) is none here. A name that is no plain path below the engine is an error: the tool would write or
# delete there.
function Read-DownloadXml([string]$Path, [string]$Type) {
    if (-not ('EngineEvidence.WorkingManifest' -as [type])) {
        Add-Type -TypeDefinition @'
namespace EngineEvidence {
    using System.Xml.Serialization;
    public class Download {
        [XmlAttribute] public string Name = ""; [XmlAttribute] public string Hash = "";
        // Below the engine, as git writes it: without a root, an empty part, "." or "..", a part that ends in a dot or a space, or a character that no file
        // name has. By any other name git, Windows and the tool do not mean the same file.
        public bool IsPlain() {
            return !System.Array.Exists((Name ?? "").Split('/', '\\'), part => part.Length == 0 || part[part.Length - 1] == '.' || part[part.Length - 1] == ' '
                || part.IndexOfAny(System.IO.Path.GetInvalidFileNameChars()) >= 0);
        }
    }
    public class DependencyFile : Download { }
    public class DependencyManifest { [XmlArrayItem("File")] public DependencyFile[] Files = new DependencyFile[0]; }
    public class WorkingFile : Download { [XmlAttribute] public string ExpectedHash = ""; [XmlAttribute] public long Timestamp; }
    public class WorkingManifest { [XmlArrayItem("File")] public WorkingFile[] Files = new WorkingFile[0]; }
}
'@ -ReferencedAssemblies System.Xml -ErrorAction Stop
    }
    $reader = New-Object IO.StreamReader $Path
    try { $files = (New-Object Xml.Serialization.XmlSerializer ("EngineEvidence.$Type" -as [type])).Deserialize($reader).Files }
    catch { throw "${Path}: $($_.Exception.GetBaseException().Message)" }
    finally { $reader.Dispose() }
    foreach ($file in $files) { if (-not $file.IsPlain()) { throw "$Path has a name that is not a plain path below the engine: '$($file.Name)'" } }
    return , $files
}
# The downloads of the commit, each with its SHA-1: what its manifest says. GitDependencies goes by every manifest that it finds in the checkout, so this
# one has to be as the commit has it, by its content, and the only one, whatever git says of another (one that it ignores, or in a plugin that is a
# repository of its own). Upstream has no other. The tool goes by a .gitdepsignore too: it leaves out what that names, and forgets what is there of it.
$engineManifest = 'Engine/Build/Commit.gitdeps.xml'
function Get-Downloads([string]$Engine) {
    if ([IO.File]::Exists("$Engine\.gitdepsignore")) { throw "$Engine\.gitdepsignore keeps GitDependencies from some of them: move it away" }
    $full = [IO.Path]::GetFullPath($Engine).TrimEnd('\')
    $found = [IO.Directory]::GetFiles("\\?\$full", '*.gitdeps.xml', [IO.SearchOption]::AllDirectories) # (some seconds)
    $other = @($found | ForEach-Object { $_.Substring($full.Length + 5).Replace('\', '/') } | Where-Object { $_ -like '*.gitdeps.xml' -and $_ -cne $engineManifest })
    if ($other) { throw "$($other[0]) is another manifest than $engineManifest, the only one that the scripts know" }
    $committed = [string](Read-Git $Engine 'rev-parse', '--verify', "HEAD:$engineManifest")[0]
    # (What is staged can be the only copy of a change: nothing is said about the file before that is settled.)
    if (Read-Git $Engine 'diff', '--cached', '--name-only', 'HEAD', '--', $engineManifest) { throw "a change of $engineManifest is staged. In a merge, finish that first; one that is meant, commit; to give it up for good: git -c core.hooksPath=none restore --staged $engineManifest" }
    $asCommitted = "The commit's comes back with git -c core.hooksPath=none restore $engineManifest"
    $blocking = Get-Blocking $Engine $engineManifest
    if ($blocking) { throw "$blocking is in the way of the manifest $engineManifest (a folder where a file goes, or a file where a folder goes), and git would delete it with all that is in it: move it out of the engine first. $asCommitted" }
    if (-not [IO.File]::Exists("$Engine\$engineManifest")) { throw "$engineManifest is not there. $asCommitted" }
    $here = foreach ($raw in @('--no-filters'), @()) { [string](Read-Git $Engine (@('hash-object') + $raw + @('--', $engineManifest)))[0] }
    if ($committed -notin $here) { throw "$engineManifest is not as the commit has it. A change that is meant, commit; else move the file out of the engine. $asCommitted" }
    $sha1 = New-Object 'Collections.Generic.Dictionary[string,string]' ([StringComparer]::OrdinalIgnoreCase)
    foreach ($file in (Read-DownloadXml "$Engine\$engineManifest" 'DependencyManifest')) {
        $sha1[$file.Name.Replace('\', '/')] = $file.Hash
    }
    return $sha1
}

# A file's name as the disk has it, which can differ from the one that finds it in upper and lower case: one that git has now under another spelling is git's.
function Get-NameOnDisk([string]$Engine, [string]$File) {
    $at = $Engine
    foreach ($part in $File.Split('/')) {
        $names = @([IO.Directory]::GetFileSystemEntries($at, $part) | ForEach-Object { [IO.Path]::GetFileName($_) } | Where-Object { $_ -eq $part })
        $at += '\' + $(if ($names -ccontains $part) { $part } else { $names[0] })
    }
    return $at.Substring($Engine.Length + 1).Replace('\', '/')
}

# What is where a download has to go: a folder of its name, or a file where one of its folders has to be. '' when nothing is.
function Get-Blocking([string]$Engine, [string]$File) {
    if ([IO.Directory]::Exists("$Engine\$File")) { return $File }
    while (($at = $File.LastIndexOf('/')) -gt 0) {
        $File = $File.Substring(0, $at)
        if ([IO.File]::Exists("$Engine\$File")) { return $File }
        if ([IO.Directory]::Exists("$Engine\$File")) { break }
    }
    return ''
}

# Whether a file beside such a project, which imports it, says what the generator writes: where this engine is, and nothing else.
function Test-PluginProps([string]$Engine, [string]$File) {
    $says = [IO.File]::ReadAllText("$Engine\$File") -replace '>\s+<', '><'
    $form = '<?xml version="1.0" encoding="utf-8"?><Project ToolsVersion="Current" xmlns="http://schemas.microsoft.com/developer/msbuild/2003"><PropertyGroup><EngineDir Condition="''$(EngineDir)'' == ''''">{0}</EngineDir></PropertyGroup></Project>'
    return $says.Trim() -eq $form.Replace('{0}', "$([IO.Path]::GetFullPath($Engine).TrimEnd('\'))\Engine")
}

# The engine checkout's commit, and why its sources are not that commit's ('' when they are): a changed tracked file, or a
# file the commit does not know. Downloads: that part of it which is about them; Recorded: whether GitDependencies' record is there; Changed: the downloads, former ones too, that somebody has changed, and other files in the place of one, which the tool would replace, or leave and forget; Twice: one that git has too; Blocked: what is where one has to go. $null when it is not a git checkout or cannot be read.
# A tracked file counts as unchanged while its time and size are those in git's index, a downloaded one while its time is that in
# GitDependencies' record, which has no sizes. With -Read every tracked and every downloaded file is read instead: for a file that was
# replaced and given the old one's time. That takes about two minutes, so -Build does it before it builds and -Promote before it promotes,
# and what lies between them (ue_tests.ps1 -Full) does not.
function Get-EngineState([string]$Engine, [switch]$Read) {
    $ErrorActionPreference = 'Continue'
    if (-not (Test-Path -LiteralPath (Join-Path $Engine '.git'))) { return $null }
    $new = New-Object 'Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase) # (a manifest can write a name in other upper and lower case)
    $twice = ''
    try {
        $commit = [string](Read-Git $Engine 'rev-parse', '--verify', 'HEAD')[0]
        $changed = Read-Git $Engine 'status', '--porcelain', '--untracked-files=no'
        $unlisted = Get-Unlisted $Engine
        $products = New-Object 'Collections.Generic.HashSet[string]' ([StringComparer]::OrdinalIgnoreCase)
        foreach ($f in (Read-GitPath $Engine 'ls-files', '--', '*.uplugin', '*.csproj')) {
            foreach ($name in $(if ($f -like '*.csproj') { 'obj', 'uatobj', 'bin', 'uatbin' } else { 'Intermediate', 'Binaries' })) { $null = $products.Add($f.Substring(0, $f.LastIndexOf('/') + 1) + $name) }
            if ($f -like '*.ubtplugin.csproj') { $null = $products.Add("$f.props") }
        }
        # Ignored files too: the engine's .gitignore ignores everything but a list of file types. A directory that is a repository
        # of its own is listed by its name alone, with a slash at the end (but not in one call with the glob patterns: hence two).
        foreach ($places in $enginePlaces) {
            foreach ($f in (Read-GitPath $Engine (@('ls-files', '--others', '--') + $places)) -notmatch $engineGenerated) {
                $product = $products.Contains($f) -and (Test-PluginProps $Engine $f)
                foreach ($m in $engineProducts.Matches($f)) {
                    $folder = $f.Substring(0, $m.Index + $m.Length)
                    if (-not $products.Contains($folder) -and $folder -notmatch '^Engine/Platforms/[^/]+/(Intermediate|Binaries)$') { continue }
                    $product = $folder -like '*/Intermediate' -or $f -notmatch $engineSourceFile -or ($folder -like '*obj' -and $f -match $msbuildFile)
                    break
                }
                if (-not $product -and -not $new.Add($f)) { $twice = $f }
            }
        }
    }
    catch { Write-Host "the engine checkout cannot be read: $($_.Exception.Message)"; return $null }
    # The downloads, wherever they lie: each has to be there, as the manifest has it. GitDependencies keeps a record of what it wrote (content and time of
    # every file), which settles it for a file nobody touched since, as git's index does for the tracked ones (not with -Read); any other is read. What
    # it wrote and the commit does not have is no less wrong: upstream has dropped it, or it came by another manifest. Only the record tells, so each has to be
    # in it too: one that somebody copied here would stay unnamed when upstream drops it.
    $wrong = New-Object Collections.Generic.List[string]
    $both = $blocked = ''
    $edited = @()
    try {
        $wanted = Get-Downloads $Engine
        $written = New-Object 'Collections.Generic.Dictionary[string,string]' ([StringComparer]::Ordinal)
        $record = try { Read-DownloadXml "$Engine\.uedependencies" 'WorkingManifest' } catch { }
        if (-not $record) { $wrong.Add("GitDependencies' record of them, .uedependencies, is not there or cannot be read"); $wanted.Clear() }
        $came = New-Object 'Collections.Generic.Dictionary[string,string]' ([StringComparer]::Ordinal) # (what it wrote, where a later look found another file)
        foreach ($file in $record) { $f = $file.Name.Replace('\', '/'); $written[$f] = "$($file.Hash) $($file.Timestamp)"; $came[$f] = $file.ExpectedHash }
        $files = New-Object Collections.Generic.List[string]
        $hashes = New-Object Collections.Generic.List[string]
        # What lies in the place of a download, wanted or former, and is not what the commit wants there: with the SHA-1 it has when nobody has changed it. (The tool says once that a file was
        # modified, and enters it in its record as good all the same: when upstream changes that download too, it replaces the file and says nothing.)
        $instead = New-Object 'Collections.Generic.Dictionary[string,string]' ([StringComparer]::Ordinal)
        foreach ($want in $wanted.GetEnumerator()) {
            $f = $want.Key
            $path = "$Engine\$f"
            $null = $new.Remove($f)
            $by = ''
            $known = $written.TryGetValue($f, [ref]$by)
            if ($known) { $null = $written.Remove($f) }
            if (-not [IO.File]::Exists($path)) { $wrong.Add("$f is not there"); if (-not $blocked) { $blocked = Get-Blocking $Engine $f } }
            elseif (-not $known) { $wrong.Add("$f is not in GitDependencies' record"); $instead[$f] = $want.Value }
            elseif ($Read -or $by -ne "$($want.Value) $([IO.File]::GetLastWriteTimeUtc($path).Ticks)") { $files.Add($f); $hashes.Add($want.Value) }
        }
        if ($files.Count) {
            $same = Test-FileHashes @($files | ForEach-Object { "$Engine\$_" }) $hashes.ToArray()
            for ($i = 0; $i -lt $files.Count; $i++) { if (-not $same[$i]) { $f = $files[$i]; $wrong.Add("$f is another file"); $instead[$f] = $came[$f] } }
        }
        $foreign = @($written.Keys | Where-Object { [IO.File]::Exists("$Engine\$_") })
        if ($foreign -or $instead.Count) {
            $tracked = New-Object 'Collections.Generic.HashSet[string]' ([string[]](Read-GitPath $Engine 'ls-files')), ([StringComparer]::Ordinal)
            $isTracked = { $tracked.Contains($args[0]) -or $tracked.Contains((Get-NameOnDisk $Engine $args[0])) }
            $both = [string]($instead.Keys | Where-Object { & $isTracked $_ } | Select-Object -First 1)
            foreach ($f in $foreign) { if (-not (& $isTracked $f)) { $null = $new.Remove($f); $wrong.Add("$f is none of the commit's"); $instead[$f] = $came[$f] } }
            $files = [string[]]@($instead.Keys)
            if ($files) { $same = Test-FileHashes @($files | ForEach-Object { "$Engine\$_" }) @($files | ForEach-Object { $instead[$_] }) }
            $edited = @(for ($i = 0; $i -lt $files.Count; $i++) { if (-not $same[$i]) { $files[$i] } })
        }
    }
    catch { Write-Host "the engine's downloads cannot be read: $($_.Exception.Message)"; return $null }
    $downloads = if ($wrong.Count) { "$($wrong.Count) of the engine's downloads are not as the commit has them (first: $($wrong[0]))" } else { '' }
    $differs = if ($changed.Count) { "$($changed.Count) tracked engine files are changed (first: $($changed[0].Trim()))" }
               elseif ($unlisted) { $unlisted }
               elseif ($twice) { "two files in one folder have names that differ in upper and lower case alone, which are one name here: $twice" }
               elseif ($downloads) { $downloads }
               elseif ($new.Count) { "$($new.Count) files in the engine's folders are not the commit's (first: $(@($new)[0]))" }
               else { '' }
    if ($Read -and -not $differs) {
        try { $unseen = Get-UnseenChange $Engine } catch { Write-Host "the engine's files cannot be read: $($_.Exception.Message)"; return $null }
        if ($unseen) { $differs = "a tracked engine file is changed, which git status does not see (its time and size are the old ones): $unseen" }
    }
    return [pscustomobject]@{ Commit = $commit; Differs = $differs; Downloads = $downloads; Recorded = [bool]$record; Changed = $edited; Twice = $both; Blocked = $blocked }
}

# This repository's files, as the tests find them. Content: a name for them, changed and new ones included, committed or not, and those
# git ignores too: UnrealBuildTool and cargo compile a source file whatever .gitignore says. (Line ends as git takes them: LF and CRLF are
# one content, but in a new file of StarBreaker, which counts byte for byte.) Problem: why these files cannot be the ones a record speaks of, or ''. Call it under the locks: its files are the same each
# time. Left out, each by its place:
$projectApart = @(
    # the documents, the pin, which -Promote writes, with what a killed one left of it, and the input bindings the editor writes for the
    # game (lib/affected.ps1);
    'docs', '**/*.md', 'viewer/verification', 'scripts/engine_pin.json*', 'game/Config/DefaultInput.ini',
    # the machine's settings and tools, as in the engine;
    '.cargo/config.toml', '**/.mcp.json', '**/.env', '.claude', '**/*.sln', '**/*.slnx', '**/*.code-workspace', '**/*.user', '**/.vsconfig', '**/.vscode/**',
    # what is built, prepared, downloaded or cached from the rest (and the same in each plugin's folder: $pluginApart). Below a module's
    # Source folder, and in a folder that is no plugin, no name is taken for a product;
    'target', 'out', 'cache', 'exports', 'probe', '**/__pycache__/**',
    '{project}/Binaries', '{project}/Intermediate', '{project}/DerivedDataCache', '{project}/Saved', '{project}/.vs', '{project}/Build/*/FileOpenOrder/**',
    '{project}/Content/SC', '{project}/Content/SCAudio', '{project}/Content/SCPacks', '{project}/Content/SCPrepared', '{project}/Content/SciFi_Drone_4',
    'game/Source/ThirdParty/UcSimLib/lib', 'plugins/*/Source/ThirdParty/SCBridgeLib/lib/**',
    # NVIDIA's plugins, which have to be what this checkout's script installs (lib/dlss.ps1: Problem);
    'plugins/NVIDIA',
    # and the layout before WP-O1-1.
    'ue') | ForEach-Object { if ($_ -match '{project}') { $_ -replace '{project}', 'game'; $_ -replace '{project}', 'viewer' } else { $_ } }
$pluginApart = 'Binaries', 'Intermediate', 'DerivedDataCache', 'Saved', '.vs'
# The same for StarBreaker: its build, its exports and its developers' notes. (Its documents only where it lies here without its .git.)
$starbreakerApart = 'docs', '**/*.md', '.claude', '.vscode', '.dev-logs', '.cargo/config.toml', '**/.mcp.json', '**/.env', 'target', 'exports', 'ships', 'research', 'test-artifacts', 'docs-local', 'graphify-out', '**/__pycache__/**'
function Get-ProjectState([string]$Root) {
    function Remove-ProjectScratch {
        foreach ($left in $index, "$index.lock", $objects) { if (Test-Path -LiteralPath $left) { Remove-Item -LiteralPath $left -Recurse -Force -ErrorAction Stop } }
    }
    $ErrorActionPreference = 'Continue'
    $because = { param([string]$Problem) [pscustomobject]@{ Content = ''; Problem = $Problem } }
    # An index and an object store of its own, made anew each time and removed: nothing of this comes into the checkout's, where a file that
    # git ignores (an export, somebody's key) has no business. What the repository has already is read from its own store.
    $index = Join-Path $Root 'out\engine-sync\project.index'
    $objects = Join-Path $Root 'out\engine-sync\project.objects'
    $callers = $env:GIT_INDEX_FILE, $env:GIT_OBJECT_DIRECTORY
    $trees = @()
    try {
        # StarBreaker is a repository of its own, compared like this one; as plain files (a copy without its .git, which cargo builds too)
        # it is part of this one.
        $submodule = Test-Path -LiteralPath "$Root\vendor\StarBreaker\.git"
        $plugins = @(Get-ChildItem -LiteralPath "$Root\plugins" -Directory -Force -ErrorAction SilentlyContinue | Where-Object { Get-ChildItem -LiteralPath $_.FullName -Filter *.uplugin -File -Force })
        foreach ($repository in @($Root) + @(if ($submodule) { "$Root\vendor\StarBreaker" })) {
            $apart = if ($repository -ne $Root) { $starbreakerApart }
                     else {
                         $projectApart
                         foreach ($plugin in $plugins) { $pluginApart | ForEach-Object { "plugins/$($plugin.Name)/$_" } }
                         if ($submodule) { 'vendor/StarBreaker' } else { $starbreakerApart | ForEach-Object { "vendor/StarBreaker/$_" } }
                     }
            Remove-ProjectScratch
            $env:GIT_INDEX_FILE, $env:GIT_OBJECT_DIRECTORY = $callers
            $store = [string](Read-Git $repository 'rev-parse', '--path-format=absolute', '--git-path', 'objects')[0]
            if ($repository -ne $Root) { # (by its own index)
                $unknown = Read-GitPath $repository 'ls-files', '--others', '--exclude-standard'
                $dirty = [bool](Read-Git $repository 'status', '--porcelain').Count
            }
            $null = New-Item -ItemType Directory -Force -Path "$objects\info" -ErrorAction Stop
            [IO.File]::WriteAllText("$objects\info\alternates", "$store`n")
            $env:GIT_INDEX_FILE, $env:GIT_OBJECT_DIRECTORY = $index, $objects
            if ($repository -ne $Root) {
                # The exporter's identity, which is compiled in and part of every cache key (scviewer-core's build.rs), is made of
                # StarBreaker's commit, what differs from it, documents included, which files git does not know yet, and whether git calls it
                # clean, which a change that is only in the index ends: the same files in another commit, or added to the index, are
                # another exporter.
                $trees += [string](Read-Git $repository 'rev-parse', '--verify', 'HEAD')[0], $(if ($dirty) { 'dirty' } else { 'clean' })
                $trees += $unknown
                $null = Read-Git $repository 'add', '--all', '--', '.'
            }
            $null = Read-Git $repository (@('add', '--all', '--force', '--', '.') + @($apart | ForEach-Object { ":(exclude,glob)$_" }))
            # A repository of its own in here (a plugin somebody cloned) is one entry, its commit, whatever its files are; a symbolic link is
            # its target's name, whatever that holds.
            $nested = @((Read-Git $repository 'ls-files', '--stage') -match '^1[26]0000 ')
            if ($nested) { return & $because "$repository holds $(if ($nested[0][1] -eq '6') { 'a repository of its own, whose files' } else { 'a symbolic link, whose target''s content' }) git does not compare: $(($nested[0] -split "`t", 2)[1])" }
            foreach ($file in $(if ($repository -ne $Root) { $unknown })) { # byte for byte, as build.rs reads these: with other line ends they are another exporter too
                $stream = [IO.File]::OpenRead("\\?\$repository\$file".Replace('/', '\'))
                $sha = [Security.Cryptography.SHA256]::Create()
                try { $trees += [BitConverter]::ToString($sha.ComputeHash($stream)) } finally { $sha.Dispose(); $stream.Dispose() }
            }
            $trees += [string](Read-Git $repository 'write-tree')[0]
        }
    }
    catch { return & $because "the files of this repository cannot be compared: $($_.Exception.Message)" }
    finally {
        $env:GIT_INDEX_FILE, $env:GIT_OBJECT_DIRECTORY = $callers
        # What another program has open (a virus scanner) stays for the next call, which removes it first: the result stands.
        try { Remove-ProjectScratch } catch { }
    }
    [pscustomobject]@{ Content = $trees -join ' '; Problem = Get-DlssProblem $Root }
}

# Text into a file, all of it or none: written beside it, then renamed over it. An interrupted or failed write leaves the
# file as it was.
function Set-FileText([string]$Path, [string]$Text) {
    $ErrorActionPreference = 'Stop'
    [IO.File]::WriteAllText("$Path.new", $Text, (New-Object Text.UTF8Encoding $false))
    Move-FileInto "$Path.new" $Path
}
# One rename that replaces (MoveFileEx, by way of Visual Basic's library: .NET Framework's own File.Move does not replace, and
# its File.Replace is two renames, with no file of that name between them). A reader that has the file open makes it fail.
function Move-FileInto([string]$New, [string]$Path) {
    $ErrorActionPreference = 'Stop'
    Add-Type -AssemblyName Microsoft.VisualBasic
    for ($try = 1; ; $try++) {
        try { [Microsoft.VisualBasic.FileIO.FileSystem]::MoveFile($New, $Path, $true); return }
        catch { if ($try -ge 5) { throw }; Start-Sleep -Milliseconds 200 }
    }
}

# One step at a time: on an engine checkout (with its worktrees: they share the branches) and in a checkout of this repository
# (the binaries, the records, the pin). -Merge, -Build and -Promote hold both alone. ue_tests.ps1 -Full holds its own checkout
# alone and the engine with others like it (Shared): the engine must stay as it is, and other checkouts may test on it. A step
# that does not get them stops at once. A lock is an open file and goes with the process that holds it, however that ends; the
# files stay. It does not hold what that process started: after a step that was killed, let its UnrealBuildTool or editor end
# before the next one. Returns what to Dispose.
function Enter-EngineLocks([string]$Root, [string]$Engine, [switch]$Shared) {
    $ErrorActionPreference = 'Continue'
    $files = @()
    if (Test-Path -LiteralPath (Join-Path $Engine '.git')) {
        Reset-ExitCode
        $git = [string](& git -C $Engine rev-parse --path-format=absolute --git-common-dir)
        if ($global:LASTEXITCODE -ne 0 -or -not $git) { throw "the engine checkout's git directory cannot be found: $Engine" }
        $files += , @((Join-Path $git 'engine_sync.lock'), [bool]$Shared)
    }
    $files += , @((Join-Path $Root 'out\engine-sync\step.lock'), $false)
    $held = @()
    foreach ($f in $files) {
        try {
            $null = New-Item -ItemType Directory -Force -Path (Split-Path -Parent $f[0]) -ErrorAction Stop
            $held += [IO.File]::Open($f[0], 'OpenOrCreate', $(if ($f[1]) { 'Read' } else { 'ReadWrite' }), $(if ($f[1]) { 'Read' } else { 'None' }))
        }
        catch {
            foreach ($h in $held) { $h.Dispose() }
            throw "another engine_sync.ps1 step or ue_tests.ps1 -Full is at work ($($f[0])): $($_.Exception.Message)"
        }
    }
    return $held
}

# A step begins, under the locks: what it and the steps after it recorded no longer holds.
function Clear-EngineEvidence([string]$Root, [string]$Step) {
    foreach ($s in $(if ($Step -eq 'build') { 'build', 'tests' } else { $Step })) {
        $path = Get-EngineEvidencePath $Root $s
        if (Test-Path -LiteralPath $path) { Remove-Item -LiteralPath $path -Force -ErrorAction Stop }
    }
}

# Records that Step passed. Before: Get-EngineState's result from before anything was built or started; the record is written
# only when the engine was a commit's own tree then and is the same now. Project, for the tests: Get-ProjectState's from then,
# which has to be the same now. (A build's record is the engine's alone: the tests build this repository's part again.) These are
# two moments: what somebody changes and puts back while the step runs is not seen. Returns why nothing was written, or ''.
function Write-EngineEvidence([string]$Root, [string]$Engine, [string]$Step, $Before, [string]$Log, $Project = $null) {
    $now = Get-EngineState $Engine
    if (-not $Before -or -not $now) { return "the state of the engine checkout could not be read (is $Engine a git checkout?)" }
    foreach ($state in $Before, $now) { if ($state.Differs) { return "$($state.Differs): what was checked is no commit" } }
    if ($Before.Commit -ne $now.Commit) { return "the engine checkout moved from $($Before.Commit) to $($now.Commit) meanwhile" }
    if ($Step -eq 'tests') {
        $projectNow = Get-ProjectState $Root
        foreach ($state in $Project, $projectNow) { if (-not $state) { return 'the state of this repository before the run is not known' } elseif ($state.Problem) { return $state.Problem } }
        if ($Project.Content -ne $projectNow.Content) { return 'files of this repository changed meanwhile' }
    }
    $null = New-Item -ItemType Directory -Force -Path (Join-Path $Root 'out\engine-sync') -ErrorAction Stop
    $path = Get-EngineEvidencePath $Root $Step
    $record = [ordered]@{ step = $Step; commit = $now.Commit; project = $(if ($Project) { $Project.Content }); at = [DateTime]::UtcNow.ToString('o'); log = $Log }
    try {
        Set-FileText $path ($record | ConvertTo-Json)
    }
    catch { return $_.Exception.Message }
    return ''
}

# Why Commit, which is checked out in Engine, may not be promoted, or '': exactly this commit was built and passed the tests, those after
# the build, which withdraws their record, and with this repository's files as they are now: the pin says that these work on that
# engine. The engine's files are read here, all of them.
function Get-EngineEvidenceProblem([string]$Root, [string]$Commit, [string]$Engine) {
    foreach ($step in 'build', 'tests') {
        $how = if ($step -eq 'build') { 'scripts/engine_sync.ps1 -Build' } else { 'scripts/ue_tests.ps1 -Full' }
        $path = Get-EngineEvidencePath $Root $step
        if (-not (Test-Path -LiteralPath $path)) { return "no record in this checkout that $how passed on its last run" }
        try { $record = [IO.File]::ReadAllText($path) | ConvertFrom-Json -ErrorAction Stop }
        catch { return "the record that $how passed cannot be read ($path): $($_.Exception.Message)" }
        if ($record.commit -ne $Commit) { return "$how last passed for engine commit $($record.commit), not for $Commit" }
        if ($step -eq 'tests') {
            $project = Get-ProjectState $Root
            if ($project.Problem) { return $project.Problem }
            if ($record.project -ne $project.Content) { return "$how last passed with other files of this repository than are here now (the pin and this repository's documents aside, StarBreaker's not): run it again" }
        }
    }
    $state = Get-EngineState $Engine -Read
    if (-not $state) { return "the files of the engine checkout could not be read ($Engine)" }
    if ($state.Differs) { return "$($state.Differs): what was checked is no commit" }
    if ($state.Commit -ne $Commit) { return "the engine checkout moved to $($state.Commit)" }
    return ''
}
