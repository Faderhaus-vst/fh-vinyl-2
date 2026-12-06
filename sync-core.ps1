<#
    Gemeinsamen Kern aus FH Vinyl übernehmen (DSP, Pult-Optik mit Schriften und Texturen, Messtest).
    Kanonisch ist FH Vinyl - hier nicht ändern.
        .\sync-core.ps1
#>
$src = Join-Path (Split-Path $PSScriptRoot -Parent) "PB Vinyl"   # lokaler Ordner von FH Vinyl
foreach ($f in "Source\VinylDsp.h", "Source\VinylDsp.cpp", "Source\VinylSkin.h", "Source\VinylSkin.cpp") {
    Copy-Item (Join-Path $src $f) (Join-Path $PSScriptRoot $f) -Force
}
$pult = Join-Path $PSScriptRoot "Resources\pult"
if (Test-Path $pult) { Remove-Item $pult -Recurse -Force }
Copy-Item (Join-Path $src "Resources\pult") $pult -Recurse -Force
$test = [IO.File]::ReadAllText((Join-Path $src "Tests\VinylTest.cpp")).Replace('"FH Vinyl - DSP-Kern"', '"FH Vinyl 2 - DSP-Kern"')
[IO.File]::WriteAllText((Join-Path $PSScriptRoot "Tests\Vinyl2Test.cpp"), $test, (New-Object System.Text.UTF8Encoding($false)))
Write-Host "Kern aus $src übernommen."
