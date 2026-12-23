# Makes the portable zip: the program, the Qt libraries it needs, the packet descriptions and the
# licence texts. Run it in a Visual Studio command prompt after a release build.
param(
    [Parameter(Mandatory)] [string] $Build,
    [Parameter(Mandatory)] [string] $Qt,
    [Parameter(Mandatory)] [string] $Version,
    [string] $Out = "dist"
)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot
$name = "DeviceScope-$Version-windows-x64"
$folder = Join-Path $Out $name
if (Test-Path $folder) { Remove-Item -Recurse -Force $folder }
New-Item -ItemType Directory -Force $folder | Out-Null

Copy-Item "$Build/bin/devicescope.exe" $folder
& "$Qt/bin/windeployqt.exe" --release --no-compiler-runtime --no-opengl-sw --no-system-d3d-compiler --no-system-dxc-compiler `
    --translations uk --skip-plugin-types tls,networkinformation,generic,iconengines,imageformats `
    --exclude-plugins qsqlibase,qsqlmimer,qsqloci,qsqlodbc,qsqlpsql,qmodernwindowsstyle "$folder/devicescope.exe"
if ($LASTEXITCODE -ne 0) { throw "windeployqt failed" }

# The C++ runtime of Microsoft, so that nothing has to be installed.
$crt = Get-ChildItem "$env:VCToolsRedistDir/x64" -Directory -Filter "Microsoft.VC*.CRT" | Select-Object -First 1
if (-not $crt) { throw "The C++ runtime was not found" }
Copy-Item "$($crt.FullName)/msvcp140*.dll", "$($crt.FullName)/vcruntime140*.dll" $folder

Copy-Item -Recurse "$root/formats" $folder
Copy-Item -Recurse "$root/licenses" $folder
Copy-Item "$root/THIRD_PARTY.md" "$folder/licenses/THIRD_PARTY.txt"
Copy-Item "$root/LICENSE" "$folder/licenses/DeviceScope.txt"
# The bill of materials that Qt ships: every part inside Qt with its copyright and licence.
foreach ($part in "qtbase", "qtserialport", "qttranslations") {
    Copy-Item (Get-Item "$Qt/sbom/$part-*.spdx" -Exclude "*.source.spdx").FullName "$folder/licenses"
}
Copy-Item "$root/packaging/README.txt" $folder

# Everything in the package has its licence in the package.
$notices = Get-Content -Raw "$folder/licenses/THIRD_PARTY.txt"
Get-ChildItem $folder -Filter *.dll | Where-Object { $_.BaseName -notlike "Qt6*" } | ForEach-Object {
    if ($notices -notmatch [regex]::Escape(($_.BaseName -replace "140.*$", "140"))) {
        throw "THIRD_PARTY.md does not name $($_.Name)"
    }
}
$texts = Get-Content -Raw "$folder/licenses/qt-third-party.txt"
foreach ($part in "doubleconversion", "HarfBuzz", "FreeType", "libjpeg", "PCRE2",
    "Redistribution and use in source and binary forms", "Permission is hereby granted",
    "The FreeType Project LICENSE", "Independent JPEG Group") {
    if ($texts -notmatch [regex]::Escape($part)) { throw "qt-third-party.txt lacks: $part" }
}
if ($texts -notmatch [regex]::Escape("inside the Qt $((& "$Qt/bin/qmake.exe" -query QT_VERSION)) libraries")) {
    throw "qt-third-party.txt belongs to another version of Qt"
}

# Nothing under the GPL may get in by accident.
$allowed = "Qt6Core", "Qt6Gui", "Qt6Widgets", "Qt6Network", "Qt6Sql", "Qt6SerialPort"
$extra = Get-ChildItem $folder -Filter "Qt6*.dll" | Where-Object { $_.BaseName -notin $allowed }
if ($extra) { throw "Unexpected Qt libraries: $($extra.Name -join ', ')" }

$zip = Join-Path $Out "$name.zip"
if (Test-Path $zip) { Remove-Item $zip }
Compress-Archive -Path $folder -DestinationPath $zip
Write-Output "$zip $([math]::Round((Get-Item $zip).Length / 1MB, 1)) MB"
