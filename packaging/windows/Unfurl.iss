; The Windows installer for the friends beta, built in CI by Inno Setup 6 from the Windows
; build's plug-ins (see .github/workflows/build.yml).
;
;   iscc /DAppVersion=0.1.0 /DBuild=<CI run number> /DSource=<folder with Unfurl.vst3, Unfurl.clap, Unfurl.exe> /O<output folder> Unfurl.iss
;
; Build tells beta drops of one version apart (file name, Apps list, upgrade); without it
; the installer has the plain version. 64-bit Windows only.

#ifndef AppVersion
  #define AppVersion "0.1.0"
#endif
#ifdef Build
  #define FullVersion AppVersion + "." + Build
  #define FileVersion AppVersion + "-build-" + Build
  #define VerName AppVersion + " beta (build " + Build + ")"
#else
  #define FullVersion AppVersion
  #define FileVersion AppVersion
  #define VerName AppVersion + " beta"
#endif
#ifndef Source
  #define Source "dist"
#endif

[Setup]
AppId={{C68D7BE4-A5AB-4A82-B985-5A7292C073F6}
AppName=Unfurl
AppVersion={#FullVersion}
VersionInfoVersion={#FullVersion}
AppVerName=Unfurl {#VerName}
AppPublisher=Unfurl
DefaultDirName={autopf}\Unfurl
DefaultGroupName=Unfurl
DisableProgramGroupPage=yes
OutputBaseFilename=Unfurl-{#FileVersion}-Windows-Setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
UninstallDisplayName=Unfurl {#VerName}
UninstallDisplayIcon={uninstallexe}
; Several components' licences ask for their notices in documentation shipped with the
; binaries; the licence page shows them all (tools/third_party_licences.py builds the file).
LicenseFile=..\third-party-licences.txt
MinVersion=10.0

[Types]
Name: "full"; Description: "Everything"
Name: "custom"; Description: "Choose"; Flags: iscustom

[Components]
Name: "vst3"; Description: "VST3 plug-in (Cubase, Studio One, Ableton Live, Reaper and most others)"; Types: full custom
Name: "clap"; Description: "CLAP plug-in (Bitwig, Reaper and others)"; Types: full custom
Name: "app"; Description: "Standalone app"; Types: full custom

; A reinstall starts from clean folders: files an earlier build had but this one doesn't
; would otherwise stay inside the bundle, and a format left unticked this time would keep
; its old copy, which hosts would go on loading.
[InstallDelete]
Type: filesandordirs; Name: "{commoncf64}\VST3\Unfurl.vst3"
Type: files; Name: "{commoncf64}\CLAP\Unfurl.clap"
Type: files; Name: "{app}\Unfurl.exe"

; Nothing left behind: an empty Unfurl.vst3 folder shows up in some hosts as a broken plug-in.
[UninstallDelete]
Type: dirifempty; Name: "{commoncf64}\VST3\Unfurl.vst3\Contents\Resources"
Type: dirifempty; Name: "{commoncf64}\VST3\Unfurl.vst3\Contents\x86_64-win"
Type: dirifempty; Name: "{commoncf64}\VST3\Unfurl.vst3\Contents"
Type: dirifempty; Name: "{commoncf64}\VST3\Unfurl.vst3"
Type: dirifempty; Name: "{app}"

[Files]
Source: "{#Source}\Unfurl.vst3\*"; DestDir: "{commoncf64}\VST3\Unfurl.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#Source}\Unfurl.clap"; DestDir: "{commoncf64}\CLAP"; Components: clap; Flags: ignoreversion
Source: "{#Source}\Unfurl.exe"; DestDir: "{app}"; Components: app; Flags: ignoreversion
Source: "..\third-party-licences.txt"; DestDir: "{app}"; DestName: "Third-party licences.txt"; Flags: ignoreversion
Source: "..\user-guide.html"; DestDir: "{app}"; DestName: "User guide.html"; Flags: ignoreversion

[Icons]
Name: "{group}\Unfurl"; Filename: "{app}\Unfurl.exe"; Components: app
Name: "{group}\Unfurl user guide"; Filename: "{app}\User guide.html"
Name: "{group}\Third-party licences"; Filename: "{app}\Third-party licences.txt"
Name: "{group}\Uninstall Unfurl"; Filename: "{uninstallexe}"

[Run]
Filename: "{app}\Unfurl.exe"; Description: "Open Unfurl now"; Flags: nowait postinstall skipifsilent; Components: app
Filename: "{app}\User guide.html"; Description: "Read the user guide"; Flags: shellexec nowait postinstall skipifsilent unchecked
