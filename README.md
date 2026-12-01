# MyProTest · Qt 产线测试平台

插件化的产线测试工具：**没有硬件也能跑全流程**（仿真 / 录制 / 回放三种设备后端），
**MES 不可用时结果不丢**（SQLite 本地队列 + 指数退避 + 进程重启后续传）。

技术栈：C++17 / Qt 6（Widgets · Sql · Network · Test）/ CMake + Ninja / SQLite

---

## 一、现在能做什么（每条都可复现）

| 能力 | 命令 | 期望 |
|---|---|---|
| 编译 | `cmake --build build --parallel` | 链接出 `build\bin\prot_app.exe` |
| 跑测试 | `ctest --test-dir build --output-on-failure` | `100% tests passed, 0 tests failed out of 7` |
| 无界面自检 | `build\bin\prot_app.exe --self-test -platform offscreen --plan config\testplan_all.json` | 退出码 `0` |
| 开界面 | `build\bin\prot_app.exe` | 主窗口：开始 / 停止、结果表、历史、日志 |
| 打包 | `.\scripts\package.ps1` | `dist\` + `ProTest-win64.zip` |
| 安装包 | `iscc packaging\installer.iss` | `release\ProTest-Setup-0.4.0.exe`（需装 Inno Setup 6） |

## 二、快速开始

```powershell
$env:QT_ROOT_DIR = "H:\qt\6.12.0\mingw_64"
$env:Path = "$env:QT_ROOT_DIR\bin;H:\qt\Tools\mingw1310_64\bin;H:\qt\Tools\Ninja;$env:Path"

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$env:QT_ROOT_DIR"
cmake --build build --parallel
ctest --test-dir build --output-on-failure
.\build\bin\prot_app.exe
```

> `--self-test` 一定要带 `--plan config\testplan_all.json`：
> 工程里 `config\testplan.json` 是第 9 阶段断网演练用的**故障注入版**（1 项必然 ERROR），
> 裸跑会得到退出码 `1`，那不是 bug。退出码约定：`0` 全过 / `1` 有用例失败 / `2` 环境或配置问题。

## 三、目录结构

```
myQtproject/
├─ core/                 prot_core.dll：唯一实体（插件与主程序共享它，不能做成 STATIC）
│  ├─ include/core/      Types/IDevice/ITestItem/TestEngine/Storage/Uplink/Logger/Trace…
│  └─ src/               对应实现（设备、插件管理、引擎、SQLite、上报队列、日志）
├─ plugins/              voltage / current / comm：各一个 MODULE dll + json 元数据
├─ app/                  main.cpp（命令行 + 自检分支）、MainWindow、Models（两个表格模型）
├─ tests/                7 个 QtTest 套件 + TestSupport.h
├─ config/               testplan*.json + traces/*.ptlog（录制轨迹）
├─ tools/mock_mes/       Python 版模拟 MES（演示断网续传）
├─ scripts/package.ps1   windeployqt + 手拷自有 dll/插件/配置 + 打 zip
├─ packaging/installer.iss  Inno Setup 安装脚本
└─ .github/workflows/build.yml  三平台 CI（Windows / Ubuntu / macOS）
```

## 四、配置文件怎么选

| 文件 | 内容 | 用途 |
|---|---|---|
| `testplan.json` | 1 项、`faultRate: 1.0` | 第 9 阶段断网演练（必失败，用来观察重试与积压） |
| `testplan_all.json` | 3 项、无故障注入 | **自检 / 演示用**，3 项全 PASS |
| `testplan_fault.json` | 3 项、两台设备 `faultRate: 1.0` | 反面对照：证明判定真的生效（3 项全 ERROR） |
| `testplan_rec3.json` → `traces/demo3.ptlog` | 录制 3 项 | 生成回放素材 |
| `testplan_replay3.json` | 回放 `demo3.ptlog` | 回放复现，3 项全 PASS |
| `testplan_rec.json` / `testplan_replay.json` | 单设备录制/回放 | 第 6 阶段的最小用例 |

## 五、测试

- **7 个套件 / 44 个用例**：plan 9、devices 9、engine 8、uplink 7、storage 2、plugins 4、integration 5
- 单个程序跑完打印 `Totals` 含自动补的 `initTestCase`/`cleanupTestCase`，所以 7 个程序合计 **58 passed**（58 − 7×2 = 44）
- `ctest` 只报套件数（7/7），用例数要自己数

```powershell
.\build\bin\test_uplink.exe      # 期望 Totals: 9 passed
ctest --test-dir build -R test_uplink --output-on-failure
```

## 六、自检清单（交付前跑一遍）

| 类别 | 项 | 命令 | 判据 |
|---|---|---|---|
| A | 编译 | `cmake --build build --parallel` | 最后一行 `Linking CXX executable …prot_app.exe` |
| A | 无警告 | 同上（看输出） | 没有 `warning:` |
| B | 7 套件 | `ctest --test-dir build --output-on-failure` | `100% tests passed … out of 7` |
| B | 无界面自检 | `prot_app.exe --self-test -platform offscreen --plan config\testplan_all.json` | `$LASTEXITCODE -eq 0` |
| B | 反面对照 | 同上但 `--plan config\testplan_fault.json` | 退出码 `1`，日志里 `失败 3` |
| B | 断网续传 | 起 `python tools\mock_mes\mock_mes.py`，跑一轮后杀进程再跑 | 「启动时待上报 N 条」并能补传 |
| C | 打包 | `.\scripts\package.ps1` | 打印 `== 完成 ==` |
| C | 产物齐全 | `Get-ChildItem dist` | 有 exe / prot_core.dll / plugins\voltage.dll / platforms\qwindows.dll / platforms\qoffscreen.dll / config\testplan.json |
| C | 干净环境 | PATH 只留 `system32;Windows` 后跑 `dist\prot_app.exe --self-test -platform offscreen --plan config\testplan_all.json` | 退出码 `0` |

## 七、数字口径（简历 / README 用同一套）

```powershell
$files = Get-ChildItem -Recurse -File -Include *.h,*.cpp |
         Where-Object { $_.FullName -notmatch '\\(build|dist|\.qtcreator|\.git)\\' }
$lines = $files | ForEach-Object { Get-Content -LiteralPath $_.FullName } | Where-Object { $_.Trim() -ne '' }
"文件数 $($files.Count) ／ 非空行 $($lines.Count)"
# 本机实测：44 个源文件 ／ 4932 非空行（含空行 5883）
```

简历写「44 个源文件、约 4.9k 行」；别写 5k+（那是把空行和括号都算成代码）。

## 八、已知边界（被问到时主动交代）

1. **上报是 at-least-once**：`POST` 成功但 `DELETE` 前进程崩，重启会重发一次；要 exactly-once 得在 MES 侧用 `unitId + planId` 做幂等键。
2. **超时是协作式取消**：插件不查 `ITestContext::isCancelled()` 就打断不了；硬保证需要把插件放进独立进程（`QProcess`）。
3. **单引擎顺序执行**：没有多工位并行；多工位要按工位实例化 `TestEngine`。
4. **没有真实仪器驱动**：`IDevice` 已按 SCPI 语义抽象，接真机只需新增一个 `IDevice` 实现 + 一个 `driver` 名字。
5. **CI 与安装包未在云端/本机验证过**：`.github/workflows/build.yml` 与 `installer.iss` 已写，但本仓库尚未 push，`iscc` 需自行安装后执行。
