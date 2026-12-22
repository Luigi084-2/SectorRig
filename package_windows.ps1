#Requires -Version 5.1
# Fabrique l'installateur Windows de SectorRig à partir de la compilation Release (build_windows.bat).
#  1. rassemble sectorrig.exe et tout ce dont il a besoin dans dist\SectorRig (Qt, plugins, runtime Visual C++) ;
#  2. vérifie que SectorRig démarre depuis ce dossier seul (auto-test, sans le PATH du poste de développement) ;
#  3. compile l'installateur avec Inno Setup 6 : dist\SectorRig-Setup-<version>.exe (+ une archive portable).
param([string]$Config = "Release")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

function Fail([string]$msg) { Write-Host "[ERREUR] $msg" -ForegroundColor Red; exit 1 }
function Info([string]$msg) { Write-Host "[INFO] $msg" }
function Warn([string]$msg) { Write-Host "[ATTENTION] $msg" -ForegroundColor Yellow }

# --- 1. Compilation présente ? ---
$build = Join-Path $root "build\windows"
$bin = Join-Path $build $Config
$exe = Join-Path $bin "sectorrig.exe"
if (-not (Test-Path $exe)) { Fail "sectorrig.exe introuvable ($exe). Lancez d'abord build_windows.bat." }

# --- Version (générée par CMake) ---
$verFile = Join-Path $build "generated\core\Version.h"
if (-not (Test-Path $verFile)) { Fail "Fichier de version introuvable ($verFile). Relancez build_windows.bat." }
$verText = Get-Content $verFile -Raw
$ver = [regex]::Match($verText, 'SECTORRIG_VERSION_STRING "([^"]+)"').Groups[1].Value
$label = [regex]::Match($verText, 'SECTORRIG_VERSION_LABEL "([^"]+)"').Groups[1].Value
if (-not $ver) { Fail "Version illisible dans $verFile." }
if (-not $label) { $label = $ver }
$fileLabel = ($label -replace '[^A-Za-z0-9.]+', '-').Trim('-')
Info "Version : $label ($ver)"

# --- 2. Dossier de distribution ---
$dist = Join-Path $root "dist"
$stage = Join-Path $dist "SectorRig"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Path $stage -Force | Out-Null
Get-ChildItem $bin -File | Where-Object { ($_.Extension -in '.exe', '.dll', '.conf') -and ($_.Name -notlike 'test_*') } |
    Copy-Item -Destination $stage
Get-ChildItem $bin -Directory | Where-Object { $_.Name -notlike '*.dir' } |
    ForEach-Object { Copy-Item $_.FullName -Destination $stage -Recurse }
# Licences : celle de SectorRig et celles des bibliothèques livrées (Qt, labsupport, RtMidi…).
foreach ($doc in 'LICENSE', 'THIRD_PARTY.md') {
    if (Test-Path (Join-Path $root $doc)) { Copy-Item (Join-Path $root $doc) (Join-Path $stage "$doc.txt") }
}
Info "Fichiers de $bin copiés."

# Qt : windeployqt ajoute les bibliothèques et plugins Qt nécessaires (affichage, images…).
$vcpkgInstalled = @((Join-Path $build "vcpkg_installed\x64-windows"))
if ($env:VCPKG_ROOT) { $vcpkgInstalled += (Join-Path $env:VCPKG_ROOT "installed\x64-windows") }
$windeployqt = $vcpkgInstalled | ForEach-Object { Join-Path $_ "tools\Qt6\bin\windeployqt.exe" } |
    Where-Object { Test-Path $_ } | Select-Object -First 1
if ($windeployqt) {
    Info "windeployqt : $windeployqt"
    # Sortie détaillée envoyée dans un journal (elle est bavarde et ses messages se mélangent à l'écran).
    $wdqLog = Join-Path $dist "windeployqt.log"
    $wdqErr = Join-Path $dist "windeployqt.err"
    $wdqArgs = @('--release', '--no-translations', '--no-system-d3d-compiler', '--no-opengl-sw', '--no-compiler-runtime',
                 '--dir', "`"$stage`"", "`"$(Join-Path $stage 'sectorrig.exe')`"")
    $w = Start-Process -FilePath $windeployqt -ArgumentList $wdqArgs -Wait -PassThru -NoNewWindow `
        -RedirectStandardOutput $wdqLog -RedirectStandardError $wdqErr
    if (Test-Path $wdqErr) { Get-Content $wdqErr | Add-Content $wdqLog; Remove-Item $wdqErr -Force }
    if ($w.ExitCode -ne 0) { Warn "windeployqt a signalé une erreur (journal : $wdqLog) : copie manuelle des plugins Qt." }
    else { Info "windeployqt terminé (journal : dist\windeployqt.log)." }
} else {
    Warn "windeployqt introuvable : copie manuelle des plugins Qt."
}
# Plugins indispensables, au cas où windeployqt aurait échoué : affichage (platforms), images (icône)
# et TLS (https des mises à jour : Schannel de Windows, ou OpenSSL).
foreach ($base in $vcpkgInstalled) {
    foreach ($sub in 'platforms', 'imageformats', 'tls') {
        $src = Join-Path $base "Qt6\plugins\$sub"
        if (Test-Path $src) {
            $dst = Join-Path $stage $sub
            New-Item -ItemType Directory -Path $dst -Force | Out-Null
            # (dossier « Release » de vcpkg : il ne contient pas les plugins de débogage)
            Get-ChildItem $src -Filter *.dll |
                ForEach-Object { if (-not (Test-Path (Join-Path $dst $_.Name))) { Copy-Item $_.FullName $dst } }
        }
    }
}
if (-not (Test-Path (Join-Path $stage "platforms\qwindows.dll"))) { Fail "Plugin d'affichage Qt (platforms\qwindows.dll) introuvable." }
# Les sons (GeneralUser GS et sa licence), téléchargés par CMake et copiés à côté de sectorrig.exe.
if (-not (Test-Path (Join-Path $stage "sounds\GeneralUser-GS.sf2"))) { Fail "Banque de sons absente (sounds\GeneralUser-GS.sf2) : relancer la configuration avec accès au réseau." }
if (-not (Test-Path (Join-Path $stage "sounds\Ritournelle-80s.sf2"))) { Fail "Banque Ritournelle 80s absente (sounds\Ritournelle-80s.sf2) : recompiler." }
Info "Sons : sounds\GeneralUser-GS.sf2, sounds\Ritournelle-80s.sf2"

# Dépendances des plugins : windeployqt ne copie pas les DLL tierces de vcpkg dont dépendent les plugins
# (ex. imageformats\qjpeg.dll a besoin de jpeg62.dll). On parcourt toutes les DLL du dossier avec dumpbin
# et on complète depuis vcpkg jusqu'à ce que plus rien ne manque.
$vcpkgBins = $vcpkgInstalled | ForEach-Object { Join-Path $_ "bin" } | Where-Object { Test-Path $_ }
$dumpbin = $null
$vswhereTmp = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $vswhereTmp) {
    $vsTmp = & $vswhereTmp -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($vsTmp) {
        $dumpbin = Get-ChildItem (Join-Path $vsTmp "VC\Tools\MSVC") -Directory -ErrorAction SilentlyContinue |
            Sort-Object Name -Descending | ForEach-Object { Join-Path $_.FullName "bin\Hostx64\x64\dumpbin.exe" } |
            Where-Object { Test-Path $_ } | Select-Object -First 1
    }
}
$added = @()
if ($dumpbin) {
    $seen = @{}
    for ($pass = 0; $pass -lt 10; $pass++) {
        $new = 0
        $bins = Get-ChildItem $stage -Recurse -File | Where-Object { $_.Extension -in '.dll', '.exe' -and -not $seen.ContainsKey($_.FullName) }
        foreach ($f in $bins) {
            $seen[$f.FullName] = $true
            $deps = & $dumpbin /nologo /dependents $f.FullName |
                ForEach-Object { $_.Trim() } | Where-Object { $_ -match '^[^\s\\/:]+\.dll$' }
            foreach ($d in $deps) {
                if (Test-Path (Join-Path $stage $d)) { continue }
                $src = $vcpkgBins | ForEach-Object { Join-Path $_ $d } | Where-Object { Test-Path $_ } | Select-Object -First 1
                if ($src) { Copy-Item $src $stage; $added += $d; $new++ }
            }
        }
        if ($new -eq 0) { break }
    }
    if ($added.Count -gt 0) { Info "Dépendances ajoutées depuis vcpkg : $($added -join ', ')" }
    else { Info "Dépendances des DLL vérifiées (dumpbin) : rien ne manque." }
} else {
    Warn "dumpbin introuvable : vérification des dépendances des plugins limitée."
    foreach ($d in 'jpeg62.dll') {
        $src = $vcpkgBins | ForEach-Object { Join-Path $_ $d } | Where-Object { Test-Path $_ } | Select-Object -First 1
        if ($src -and -not (Test-Path (Join-Path $stage $d))) { Copy-Item $src $stage; Info "Ajouté : $d" }
    }
}

# Runtime Visual C++ : copié à côté de sectorrig.exe pour que le PC du testeur n'ait rien à installer.
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
$crtCopied = $false
if (Test-Path $vswhere) {
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($vs) {
        $redist = Join-Path $vs "VC\Redist\MSVC"
        $crt = Get-ChildItem $redist -Directory -ErrorAction SilentlyContinue | Sort-Object Name -Descending |
            ForEach-Object { Get-ChildItem (Join-Path $_.FullName "x64") -Directory -Filter "Microsoft.VC*.CRT" -ErrorAction SilentlyContinue } |
            Select-Object -First 1
        if ($crt) {
            Get-ChildItem $crt.FullName -Filter *.dll | Copy-Item -Destination $stage -Force
            Info "Runtime Visual C++ copié depuis $($crt.FullName)"
            $crtCopied = $true
        }
    }
}
if (-not $crtCopied) {
    Warn "Runtime Visual C++ introuvable : le PC du testeur devra avoir « Microsoft Visual C++ 2015-2022 (x64) » installé."
}

# --- 3. Auto-test : SectorRig doit démarrer depuis dist\SectorRig sans rien d'autre (PATH réduit au système). ---
$report = Join-Path $dist "autotest.txt"
if (Test-Path $report) { Remove-Item $report -Force }
$savedPath = $env:PATH
$env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
try {
    $p = Start-Process -FilePath (Join-Path $stage "sectorrig.exe") -ArgumentList "--selftest", "`"$report`"" -Wait -PassThru -WindowStyle Hidden
} finally {
    $env:PATH = $savedPath
}
if (Test-Path $report) { Get-Content $report -Encoding UTF8 | ForEach-Object { Write-Host "    $_" } }
if ($p.ExitCode -ne 0) {
    if ($p.ExitCode -eq -1073741515) { Fail "Auto-test : une bibliothèque (DLL) manque dans dist\SectorRig (code 0xC0000135)." }
    Fail "Auto-test échoué (code $($p.ExitCode)). Voir le détail ci-dessus."
}
Info "Auto-test réussi."

# --- 4. Installateur Inno Setup ---
$iscc = @(
    (Join-Path ${env:ProgramFiles(x86)} "Inno Setup 6\ISCC.exe"),
    (Join-Path $env:ProgramFiles "Inno Setup 6\ISCC.exe"),
    (Join-Path $env:LOCALAPPDATA "Programs\Inno Setup 6\ISCC.exe")
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { $cmd = Get-Command iscc.exe -ErrorAction SilentlyContinue; if ($cmd) { $iscc = $cmd.Source } }
if (-not $iscc) {
    Fail "Inno Setup 6 introuvable. Installez-le (gratuit) puis relancez : winget install JRSoftware.InnoSetup  (ou https://jrsoftware.org/isdl.php)"
}
Info "Inno Setup : $iscc"
& $iscc "/DAppVersion=$ver" "/DAppLabel=$label" "/DFileLabel=$fileLabel" "/DDistDir=$stage" "/DOutputDir=$dist" (Join-Path $root "installer\sectorrig.iss") | Out-Host
if ($LASTEXITCODE -ne 0) { Fail "Échec de la compilation de l'installateur (Inno Setup, code $LASTEXITCODE)." }
$setup = Join-Path $dist "SectorRig-Setup-$fileLabel.exe"
if (-not (Test-Path $setup)) { Fail "Installateur non produit : $setup" }

# Archive portable (sans installation), pratique pour un essai rapide.
$zip = Join-Path $dist "SectorRig-$fileLabel-portable.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip

$mo = [math]::Round((Get-Item $setup).Length / 1MB, 1)
Write-Host ""
Write-Host "[OK] Installateur : $setup ($mo Mo)" -ForegroundColor Green
Write-Host "     Archive portable : $zip"
Write-Host "     À envoyer au testeur : le fichier SectorRig-Setup. Double-clic = installation ou mise à jour, puis SectorRig se lance."
