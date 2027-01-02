; The setup of Mimora, for Inno Setup 6 or 7. build_setup.ps1 fills the folder `Stage` and runs this.
#ifndef Stage
  #error Run build_setup.ps1
#endif

[Setup]
AppId={{7D0B6A53-2C1E-4B7C-9F0A-5E6C1B8D9A42}
AppName=Mimora
AppVersion={#Version}
AppVerName=Mimora {#Version}
AppPublisher=Erhan Öztürk
AppPublisherURL=https://github.com/erhanozturkdev/Mimora
AppSupportURL=https://github.com/erhanozturkdev/Mimora/issues
VersionInfoVersion={#Version}
SetupIconFile={#Source}\src\ui\mimora.ico
UninstallDisplayIcon={app}\mimora.exe
OutputDir={#Output}
OutputBaseFilename=Mimora-Setup
DefaultDirName={autopf}\Mimora
DisableProgramGroupPage=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0.19041
#ifdef Trial
  #define Pack "lzma2/fast"
#else
  #define Pack "lzma2/normal"
#endif
Compression={#Pack}
SolidCompression=no
LZMANumBlockThreads=4
LZMABlockSize=32768
CloseApplications=yes
RestartApplications=no
#ifdef Trial
; Unpacks for one user and leaves the cameras of this computer alone.
PrivilegesRequired=lowest
CreateUninstallRegKey=no
#else
; Windows' camera service loads the camera, so it has to be where every account can read it.
PrivilegesRequired=admin
#endif

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktop"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[Files]
Source: "{#Stage}\*"; DestDir: "{app}"; Excludes: "softcam.dll,mimora_camera.dll"; Flags: ignoreversion recursesubdirs createallsubdirs
#ifdef Trial
Source: "{#Stage}\softcam.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Stage}\mimora_camera.dll"; DestDir: "{app}"; Flags: ignoreversion
#else
; Other applications may be using the camera at the moment; then it is replaced at the next start.
; The second kind of camera needs Windows 11.
Source: "{#Stage}\softcam.dll"; DestDir: "{app}"; Flags: ignoreversion regserver restartreplace uninsrestartdelete
Source: "{#Stage}\mimora_camera.dll"; DestDir: "{app}"; Flags: ignoreversion regserver restartreplace uninsrestartdelete; MinVersion: 10.0.22000
#endif

#ifndef Trial
[Icons]
Name: "{autoprograms}\Mimora"; Filename: "{app}\mimora.exe"
Name: "{autodesktop}\Mimora"; Filename: "{app}\mimora.exe"; Tasks: desktop

[Run]
Filename: "{app}\mimora.exe"; Description: "{cm:LaunchProgram,Mimora}"; Flags: nowait postinstall skipifsilent
#endif
