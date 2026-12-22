param([string]$Build = "build/portable", [string]$Name = "HEFW-M10-Windows-x64")
$ErrorActionPreference = "Stop"
Set-Location (Split-Path $PSScriptRoot -Parent)
if (!$env:UCRT64_ROOT) { throw "请指定 UCRT64_ROOT" }
if ($Name -notmatch '^[\w.-]+$' -or $Name.StartsWith('.')) { throw "包名无效" }
$stage = New-Item -ItemType Directory -Path ("build/package-" + [guid]::NewGuid().ToString("N"))
$dest = (New-Item -ItemType Directory -Path (Join-Path $stage.FullName $Name)).FullName
$licenses = (New-Item -ItemType Directory -Path "$dest/licenses").FullName
Copy-Item "$Build/HEFW.exe","$Build/PfReader.exe" $dest
Get-ChildItem "$Build/*.dll" -Exclude Qt6Test.dll,PfFixture.dll | Copy-Item -Destination $dest
foreach ($dir in "platforms", "imageformats", "multimedia") {
    New-Item -ItemType Directory "$dest/$dir" | Out-Null
    Copy-Item "$Build/$dir/*.dll" "$dest/$dir/"
}
foreach ($path in "Mono.Cecil.dll","multimedia/ffmpegmediaplugin.dll","platforms/qwindows.dll","avcodec-*.dll","avformat-*.dll","Qt6Core5Compat.dll") {
    if (!(Test-Path "$dest/$path")) { throw "缺少运行库 $path" }
}
New-Item -ItemType File -Path "$dest/portable.flag" | Out-Null
@("[Paths]", "Prefix=.", "Plugins=.") | Set-Content "$dest/qt.conf" -Encoding ascii
Copy-Item "ACKNOWLEDGEMENTS.md","README.md","LICENSE" $dest
Copy-Item -Recurse "definitions" $dest
Copy-Item "scripts/Portable.txt" "$dest/使用说明.txt"
foreach ($lib in "cecil","scintilla","tree-sitter","tree-sitter-xml") {
    New-Item -ItemType Directory -Path "$dest/third_party/$lib" | Out-Null
    Copy-Item "third_party/$lib/LICENSE*" "$dest/third_party/$lib/"
}
$runtime = @{}
Get-ChildItem "$dest/*.dll" | ForEach-Object { $runtime["ucrt64/bin/" + $_.Name] = $true }
$packageNames = @("qt6-base","qt6-multimedia","qt6-5compat")
$records = foreach ($pkg in Get-ChildItem "$env:UCRT64_ROOT/../var/lib/pacman/local/mingw-w64-ucrt-x86_64-*" -Directory) {
    $matchesRuntime = Get-Content "$($pkg.FullName)/files" | Where-Object { $runtime.ContainsKey($_) } | Select-Object -First 1
    if ($matchesRuntime) {
        $desc = Get-Content "$($pkg.FullName)/desc"
        $packageNames += $desc[1].Replace("mingw-w64-ucrt-x86_64-", "")
        $pkg.Name
        foreach ($key in "%URL%","%LICENSE%") {
            $i = [array]::IndexOf($desc, $key)
            if ($i -ge 0) {
                while ($desc[++$i]) { $desc[$i] }
            }
        }
        ""
    }
}
$records | Set-Content "$licenses/runtime.txt" -Encoding UTF8
foreach ($lib in $packageNames | Sort-Object -Unique) {
    foreach ($prefix in $env:UCRT64_ROOT, "build/packages/ucrt64") {
        $path = "$prefix/share/licenses/$lib"
        if (Test-Path $path) {
            Copy-Item -Recurse $path $licenses
            break
        }
    }
}
Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = Join-Path (Get-Location) "$Name.zip"
[System.IO.Compression.ZipFile]::CreateFromDirectory($dest,$zip,[System.IO.Compression.CompressionLevel]::Optimal,$true)
Get-Item $zip | Select-Object FullName,Length
Get-FileHash $zip
