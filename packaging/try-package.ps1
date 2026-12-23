# Does what a client does: unzips the program into a new folder and starts it. The path has a space
# and letters outside of ASCII, and nothing from Qt or Visual Studio is on the search path.
param(
    [Parameter(Mandatory)] [string] $Zip,
    [Parameter(Mandatory)] [string] $Pictures
)
$ErrorActionPreference = "Stop"
$folder = Join-Path ([IO.Path]::GetTempPath()) ("Моя тека " + [Guid]::NewGuid().ToString("N").Substring(0, 6))
Expand-Archive -Path $Zip -DestinationPath $folder
$program = (Get-ChildItem $folder -Recurse -Filter devicescope.exe).FullName
New-Item -ItemType Directory -Force $Pictures | Out-Null
$Pictures = (Resolve-Path $Pictures).Path

foreach ($name in "PATH", "QT_PLUGIN_PATH", "QT_ROOT_DIR", "Qt6_DIR", "QML2_IMPORT_PATH") {
    Set-Item "env:$name" $(if ($name -eq "PATH") { "$env:SystemRoot\System32;$env:SystemRoot" } else { "" })
}

function Start-Program([string[]] $Arguments) {
    $process = Start-Process -FilePath $program -ArgumentList $Arguments -PassThru
    if (-not $process.WaitForExit(90000)) {
        $process.Kill()
        throw "The program did not end: $Arguments"
    }
    if ($process.ExitCode -ne 0) { throw "Exit code $($process.ExitCode): $Arguments" }
}

$data = Join-Path $folder "data"
$shots = @(
    @("light", "--demo --language en --theme light --size 1180x760 --after 19"),
    @("dark", "--demo --language uk --theme dark --size 1024x640 --after 8 --page events"),
    @("commands", "--demo --language en --theme light --size 1024x640 --after 5 --page send"),
    @("start", "--language en --theme light --size 1024x640 --after 1")
)
foreach ($shot in $shots) {
    $file = Join-Path $Pictures "$($shot[0]).png"
    Start-Program "$($shot[1]) --data-dir `"$data`" --screenshot `"$file`""
    $size = (Get-Item $file).Length
    if ($size -lt 10000) { throw "The picture $file is almost empty: $size bytes" }
    Write-Output "$($shot[0]): $size bytes"
}

# At 150 % scaling.
$env:QT_SCALE_FACTOR = "1.5"
Start-Program "--demo --language uk --theme light --size 1024x640 --after 5 --data-dir `"$data`" --screenshot `"$(Join-Path $Pictures "scaled.png")`""
Write-Output "The program from the zip works"
