; ProTest 产线测试平台 —— Inno Setup 6 安装脚本
; 上游产物：packaging/package.ps1（windeployqt）-> dist\
; 本脚本只吃 dist\，不重复部署 Qt 运行库。
; 编译：iscc packaging\installer.iss   输出：..\release\ProTest-Setup-0.4.0.exe
; 注意：本文件为 UTF-8 with BOM（Inno Setup 6 靠 BOM 识别 UTF-8 脚本）。

; ---------------- 编译期常量：版本号只改这一处 ----------------
#define MyAppName "ProTest 产线测试平台"
#define MyAppVersion "0.4.0"
#define MyAppPublisher "ProTest"
#define MyAppExeName "prot_app.exe"

[Setup]
; AppId 是升级安装 / 卸载的认人依据，发布后不要再改（改了会变成两个可并存的产品）。
; {{ 是转义，真值是 {5627E978-...}；此处用的是合法 GUID，不是教程里那个占位串。
AppId={{5627E978-3CCF-4675-9132-B303CF8404A9}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
; 默认装到 Program Files（需要管理员权限）。若产线机器是受限账户，
; 可改成 C:\ProTest 免提权，二选一。
DefaultDirName={autopf}\ProTest
DefaultGroupName={#MyAppName}
; 跳过"选择开始菜单文件夹"向导页，装机快一点
DisableProgramGroupPage=yes
; 安装包与 dist\ 分开放，重新打包不会互相清掉
OutputDir=..\release
OutputBaseFilename=ProTest-Setup-{#MyAppVersion}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
; 32/64 位两个键必须成对：只允许 x64 系统，且按 64 位模式写 Program Files
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
UninstallDisplayIcon={app}\{#MyAppExeName}

[Languages]
Name: "chinese"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"

[Tasks]
; 桌面快捷方式可选；产线机器默认勾上，操作员习惯双击桌面图标
Name: "desktopicon"; Description: "创建桌面快捷方式"; GroupDescription: "附加任务:"

[Files]
; 一条搞定：dist\ 的全部内容（含 platforms\ images\ sqldrivers\ 等 Qt 插件子目录）。
; recursesubdirs createallsubdirs 漏一个，装完就是"缺插件"起不来。
Source: "..\dist\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion

[Icons]
; 开始菜单图标总是创建
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
; 桌面图标跟随 [Tasks] 里的复选框
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
; nowait：常驻 GUI，等它就永远装不完。skipifsilent：静默部署不弹这一步。
Filename: "{app}\{#MyAppExeName}"; Description: "立即运行"; Flags: nowait postinstall skipifsilent

[UninstallDelete]
; data\protest.db 与 logs\*.log 是运行时生成的，不在 [Files] 清单里，
; 不加这段卸载后会留数据库和日志。config\ 是安装进去的，由 [Files] 自动处理。
Type: filesandordirs; Name: "{app}\data"
Type: filesandordirs; Name: "{app}\logs"
