[Setup]
AppName=BeatGrab
AppVersion=1.0
DefaultDirName={commonappdata}\BeatGrab
DisableDirPage=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputDir=out
OutputBaseFilename=BeatGrab-Setup

[Files]
Source: "build\BeatGrab_artefacts\Release\VST3\BeatGrab.vst3\*"; DestDir: "{commoncf64}\VST3\BeatGrab.vst3"; Flags: recursesubdirs ignoreversion
Source: "tools\*"; DestDir: "{app}\tools"; Flags: ignoreversion
