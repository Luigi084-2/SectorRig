; Windows installer of SectorRig (Inno Setup 6.3 or later).
; Not to be compiled by hand: package_windows.ps1 prepares the files and passes the version.
;
; Behaviour wanted for anyone:
;  - first installation: one page, the choice of the folder (Program Files by default), then "Install";
;    administrator rights are asked (Program Files);
;  - SectorRig already installed: updated in the same place without any question, closed if it is open,
;    the old program files removed (the settings, kept elsewhere, stay);
;  - at the end, SectorRig starts.
; The installer speaks the language of Windows when Inno Setup has it (English otherwise).

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef AppLabel
  #define AppLabel "dev"
#endif
#ifndef FileLabel
  #define FileLabel "dev"
#endif
#ifndef DistDir
  #define DistDir "..\dist\SectorRig"
#endif
#ifndef OutputDir
  #define OutputDir "..\dist"
#endif

[Setup]
; FIXED identifier: it is what makes a new version update the old one. Never change it.
AppId={{9426ABB0-5A05-4B1B-B23A-415EC5B77AE9}
AppName=SectorRig
AppVersion={#AppVersion}
AppVerName=SectorRig {#AppLabel}
AppPublisher=Luigi LAPLACE
AppPublisherURL=https://github.com/Luigi084-2/SectorRig/releases
AppSupportURL=https://github.com/Luigi084-2/SectorRig/issues
AppUpdatesURL=https://github.com/Luigi084-2/SectorRig/releases
VersionInfoVersion={#AppVersion}.0
VersionInfoProductTextVersion={#AppLabel}
DefaultDirName={autopf}\SectorRig
UsePreviousAppDir=yes
DisableDirPage=auto
DisableProgramGroupPage=yes
DisableReadyPage=yes
DisableWelcomePage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
CloseApplications=force
RestartApplications=no
OutputDir={#OutputDir}
OutputBaseFilename=SectorRig-Setup-{#FileLabel}
SetupIconFile=..\src\resources\icons\sectorrig.ico
UninstallDisplayIcon={app}\sectorrig.exe
UninstallDisplayName=SectorRig
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ShowLanguageDialog=auto

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"
Name: "fr"; MessagesFile: "compiler:Languages\French.isl"
Name: "de"; MessagesFile: "compiler:Languages\German.isl"
Name: "es"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "it"; MessagesFile: "compiler:Languages\Italian.isl"
Name: "ptbr"; MessagesFile: "compiler:Languages\BrazilianPortuguese.isl"
Name: "ru"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "ja"; MessagesFile: "compiler:Languages\Japanese.isl"

[CustomMessages]
en.OwnFolder=This folder already contains other files (or it is the root of a drive).%nSectorRig will be installed in its own sub-folder:
fr.OwnFolder=Ce dossier contient déjà d'autres fichiers (ou c'est la racine d'un disque).%nSectorRig sera installé dans son propre sous-dossier :
de.OwnFolder=Dieser Ordner enthält bereits andere Dateien (oder ist das Stammverzeichnis eines Laufwerks).%nSectorRig wird in einem eigenen Unterordner installiert:
es.OwnFolder=Esta carpeta ya contiene otros archivos (o es la raíz de una unidad).%nSectorRig se instalará en su propia subcarpeta:
it.OwnFolder=Questa cartella contiene già altri file (o è la radice di un'unità).%nSectorRig verrà installato in una propria sottocartella:
ptbr.OwnFolder=Esta pasta já contém outros arquivos (ou é a raiz de uma unidade).%nO SectorRig será instalado em sua própria subpasta:
ru.OwnFolder=В этой папке уже есть другие файлы (или это корень диска).%nSectorRig будет установлен в собственную подпапку:
ja.OwnFolder=このフォルダーには既に他のファイルがあります（またはドライブのルートです）。%nSectorRig は専用のサブフォルダーにインストールされます:
en.StartIt=Start SectorRig
fr.StartIt=Lancer SectorRig
de.StartIt=SectorRig starten
es.StartIt=Iniciar SectorRig
it.StartIt=Avvia SectorRig
ptbr.StartIt=Iniciar o SectorRig
ru.StartIt=Запустить SectorRig
ja.StartIt=SectorRig を起動

[InstallDelete]
; Clean update: the old program is removed before the new one is copied (a library that no longer exists
; must not stay behind). Only the program's own files (never "{app}\*"): the folder is the user's choice.
Type: files; Name: "{app}\sectorrig.exe"
Type: files; Name: "{app}\*.dll"
Type: files; Name: "{app}\qt.conf"
Type: filesandordirs; Name: "{app}\platforms"
Type: filesandordirs; Name: "{app}\imageformats"
Type: filesandordirs; Name: "{app}\styles"
Type: filesandordirs; Name: "{app}\generic"
Type: filesandordirs; Name: "{app}\networkinformation"
Type: filesandordirs; Name: "{app}\tls"
Type: filesandordirs; Name: "{app}\iconengines"
Type: filesandordirs; Name: "{app}\translations"

[Files]
Source: "{#DistDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\SectorRig"; Filename: "{app}\sectorrig.exe"
Name: "{autodesktop}\SectorRig"; Filename: "{app}\sectorrig.exe"

[Run]
Filename: "{app}\sectorrig.exe"; Description: "{cm:StartIt}"; Flags: nowait postinstall

[Code]
// Folder chosen: neither the root of a drive, nor a folder that already holds something else than SectorRig.
// In those cases SectorRig goes in a sub-folder "SectorRig" (updates never touch other files).
function NextButtonClick(CurPageID: Integer): Boolean;
var
  Dir: String;
  FindRec: TFindRec;
  NotEmpty: Boolean;
begin
  Result := True;
  if CurPageID <> wpSelectDir then Exit;
  Dir := RemoveBackslashUnlessRoot(WizardDirValue);
  if FileExists(AddBackslash(Dir) + 'sectorrig.exe') then Exit;
  NotEmpty := False;
  if DirExists(Dir) then
    if FindFirst(AddBackslash(Dir) + '*', FindRec) then
    try
      repeat
        if (FindRec.Name <> '.') and (FindRec.Name <> '..') then NotEmpty := True;
      until NotEmpty or not FindNext(FindRec);
    finally
      FindClose(FindRec);
    end;
  if (Length(RemoveBackslash(Dir)) <= 2) or NotEmpty then
  begin
    WizardForm.DirEdit.Text := AddBackslash(Dir) + 'SectorRig';
    MsgBox(ExpandConstant('{cm:OwnFolder}') + #13#10#13#10 + WizardForm.DirEdit.Text, mbInformation, MB_OK);
    Result := False;
  end;
end;
