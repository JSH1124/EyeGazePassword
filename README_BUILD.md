# EyeGazePassword 复现说明（Rebuild & Run Guide）

> 这份文档的目标：**换一台电脑、换一个 VS 版本，也能把程序编译出来并跑起来。**
> 如果只想快速确认程序能跑，**不需要摄像头、不需要标定**，直接看第 4 节「无摄像头自检」。

---

## 1. 环境要求

| 项目 | 要求 | 说明 |
|---|---|---|
| 操作系统 | Windows 10 / 11 (x64) | 本项目只在 Windows 上验证过 |
| IDE | Visual Studio 2022 或 2026 | 必须勾选「**使用 C++ 的桌面开发**」工作负载 |
| OpenCV | 4.9 ~ 4.14 任意版本（x64 预编译包） | 工程会**自动探测**版本号与 vc 目录 |
| 摄像头 | 笔记本内置或 USB 摄像头 | 没有摄像头可用 `--simulate` 验证逻辑 |

### 版本兼容性是怎么做到的

工程文件 `EyeGazePassword.vcxproj` 里做了三层自动适配，**不需要手动改工程**：

1. **平台工具集**：按 `$(VisualStudioVersion)` 自动选择
   - VS2019 (16.0) → `v142`｜VS2022 (17.0) → `v143`｜VS2026 (18.0) → `v145`
2. **OpenCV 目录**：优先环境变量 `OPENCV_DIR`，其次自动尝试 `C:\opencv\build`、`D:\opencv\build`
3. **库文件版本**：自动在 `x64\vc16|vc17|vc15\lib` 里探测 `opencv_world490/4100/4110/4120/4130/4140.lib`

如果自动探测不中，命令行显式指定即可（见 2.3）。

---

## 2. 编译

### 2.0 先确认机器上有没有 OpenCV

```bat
dir C:\opencv\build\include\opencv2\opencv.hpp
dir D:\opencv\build\include\opencv2\opencv.hpp
```

两个都不存在，就去 <https://opencv.org/releases/> 下载 `opencv-4.x.0-windows.exe`，
运行后解压到 `C:\`（会得到 `C:\opencv\build\...`）。

可选：设置用户环境变量，让工程一定找得到

```bat
setx OPENCV_DIR "C:\opencv\build"
```

### 2.1 方式一：Visual Studio 图形界面（推荐给老师用）

1. 双击打开 `EyeGazePassword.sln`
2. 顶部工具栏把平台选成 **x64**（不要选 x86/Win32，OpenCV 库只有 x64）
3. 配置选 **Debug** 或 **Release**
4. 按 **F5**（调试运行）或 **Ctrl+F5**（直接运行）

> 如果 VS 提示「平台工具集不匹配」，右键工程 → 属性 → 常规 → 平台工具集，选当前 VS 的版本即可。

### 2.2 方式二：命令行 msbuild

```bat
msbuild EyeGazePassword.sln -p:Configuration=Debug -p:Platform=x64
```

> 注意：`msbuild` 需要在 **Developer Command Prompt** 里运行，或者用完整路径
> `"C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe"`

### 2.3 方式三：本仓库的封装脚本（本机用它最省事）

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 -Config Debug
```

这个脚本额外做了两件事：
- 清理环境变量里**大小写重复**的 `HTTP_PROXY`/`http_proxy` —— 否则 msbuild 启动 `CL.exe` 时会崩（`MSB6001: 已添加项，字典中的关键字 HTTP_PROXY`），这是本机实测到的坑
- 编译完自动把 OpenCV 的 DLL 和 `data/` 拷到输出目录

自动探测失败时手动指定：

```bat
msbuild EyeGazePassword.sln -p:Configuration=Debug -p:Platform=x64 ^
  -p:OpenCVDir=D:\opencv\build -p:OpenCVVersion=490
```

---

## 3. 运行

编译产物在 `x64\Debug\EyeGazePassword.exe`（或 `x64\Release\`）。

```bat
EyeGazePassword.exe                        :: 摄像头 + 视线演示模式
EyeGazePassword.exe --password-mode        :: 直接进入密码输入模式（演示密码 1234）
EyeGazePassword.exe --camera 1             :: 指定摄像头编号
EyeGazePassword.exe --video data\test.avi  :: 用视频文件代替摄像头
EyeGazePassword.exe --simulate --password-mode --frames 300   :: 不用摄像头，自动跑一遍
EyeGazePassword.exe --help                 :: 全部参数
```

### 按键

| 键 | 作用 |
|---|---|
| `Esc` / `Q` | 退出 |
| `M` | 切换「视线演示 / 密码输入」 |
| `C` | 开始九点标定。标定过程中再次按 C 可取消 |
| `R` | 清空已输入 PIN |
| `1`~`9` | 密码模式下键盘直输（与眼控同一入口，便于对照测试） |

> **窗口要先点一下**再按键，否则 OpenCV 窗口收不到键盘事件。
> 另外 PIN 输满后如果 6 秒没有操作，会自动清空，方便反复演示。

### 九点标定

固定窗口位置、摄像头编号和坐姿后，依次注视九宫格的黄色目标。每次换点有约 750 ms 调整视线的时间，随后进度百分比随有效采样更新。使用 `--save-calib gaze.txt` 保存，下次用 `--load-calib gaze.txt` 加载。旧版 v1 文件可以读回。新采集的 v2 文件固定视线坐标基准。

同一格只会触发一次。连续输入相同数字时，先把视线移到待机区或另一格，再回到目标格。默认中心保留小片待机区。需要直接注视数字 5 的中心时可用 `--idle 0`。

### 常用调参

| 参数 | 默认 | 作用 |
|---|---|---|
| `--hold MS` | 600 | 注视多少毫秒算选中 |
| `--gain X` | 1.6 | 视线增益：边缘格子够不到就调大，抖动就调小 |
| `--smooth X` | 0.30 | 平滑系数：越小越稳 |
| `--dead X` | 0.30 | 三段分界线 |
| `--idle X` | 0.14 | 正中央待机区半径 |
| `--calibrate` | — | 九点引导式标定（E1 扩展项） |
| `--load-calib FILE` | — | 读入已保存的标定结果 |

---

## 4. 无摄像头自检（老师验收用，30 秒）

**不需要摄像头、不需要真人配合**，就能验证业务逻辑是否正确：

```bat
cd x64\Debug

:: 1) 端到端：假检测器按脚本注视 1-2-3-4，应打印 ACCESS GRANTED
EyeGazePassword.exe --simulate --headless --password-mode --frames 300
:: 期望输出：[KEY] len=4/4 -> ACCESS GRANTED，selections=4

:: 2) 错误密码应打印 WRONG PASSWORD
EyeGazePassword.exe --simulate --headless --password-mode --password 9876 --frames 300

:: 3) 九点标定全流程（自动驱动，应打印 applied OK）
EyeGazePassword.exe --simulate --headless --calibrate --frames 135 --save-calib gaze.txt
EyeGazePassword.exe --simulate --headless --password-mode --load-calib gaze.txt --frames 300

:: 4) 测试短片复核视频读取和无脸时的行为（30 帧，0 次选中）
EyeGazePassword.exe --headless --video data\test.avi
```

### 单元测试

```bat
tests\build_test.bat     :: 业务逻辑单测（映射/停留判定/防抖/密码/标定）→ 95 项全过
tests\build_det.bat path\to\face.jpg  :: 用指定正面人脸图验证视觉检测器
tests\build_ui.bat       :: 界面渲染测试（三种状态出图）
```

`tests\build_test.bat` 会打印 `通过 95 项，失败 0 项`。无窗口统计中的 `reliable_gaze_frames` 为当前有有效瞳孔观测的帧数，排除短时丢检保持值。使用假检测器时，帧统计只反映模拟流程。

---

## 5. 目录结构

```
EyeGazePassword/
├── EyeGazePassword.sln             VS 解决方案
├── EyeGazePassword.vcxproj         工程文件（OpenCV/工具集自动探测）
├── build.ps1                       封装编译脚本（清理环境变量 + 编译 + 拷 DLL）
├── run.ps1                         启动脚本（隐藏控制台窗口）
├── README_BUILD.md                 本文档
├── src/
│   ├── GazeTypes.h                 高层抽象数据类型（不依赖 OpenCV）
│   ├── EyeFrameSource.h/.cpp       图像源抽象
│   ├── IGazeDetector.h             检测器纯抽象接口
│   ├── EyeDetector.h/.cpp          YuNet 人脸 DNN、Haar 眼睛级联、虹膜关键点与视线
│   ├── FakeDetector.h              假检测器（无摄像头演示/回归测试）
│   ├── GazeMapper.h/.cpp           注视点 → 九宫格（含 E1 九点标定）
│   ├── GazeStateTracker.h/.cpp     停留判定与防抖（时序抽象）
│   ├── EyePassword.h/.cpp          密码业务（封装不变性）
│   ├── UIProvider.h/.cpp           界面反馈抽象（含 Win32 菜单）
│   ├── App.h/.cpp                  应用主逻辑（编排层，很薄）
│   └── main.cpp                    入口，3 行
├── data/
│   ├── haarcascades/*.xml          Haar 级联（已随仓库，免安装 OpenCV 的 data）
│   └── test.avi                    无摄像头时的测试视频
├── tests/                          单元测试与集成测试
└── screenshots/                    真机运行截图与标定数据（报告素材）
```

---

## 6. 常见问题

出现 `LNK1101: MSPDB140.DLL 的版本不正确~ 时，可用 `.\build.ps1 -Config Release -ExtraProps '-p:SkipLinkerPdb=true'` 生成验收版本。需要链接调试符号时，修复本机 VS 工具集后重新编译。

| 现象 | 原因与解决 |
|---|---|
| `MSB8020: 无法找到 v100/v143 的生成工具` | 用 VS 打开 sln，右键工程 → 重定向解决方案；或 `-p:PlatformToolset=v143` |
| `LNK2019: 无法解析的外部符号 opencv_world4xxx` | 平台没选 **x64**；或 OpenCV 版本号不匹配 → 用 `-p:OpenCVVersion=490` 显式指定 |
| `MSB6001: 已添加项，字典中的关键字 HTTP_PROXY` | 环境变量有大小写重复的代理变量 → 用 `build.ps1` 编译，或删掉重复项 |
| 运行时弹窗「找不到 opencv_world4120d.dll」 | 编译后事件没执行成功 → 手动把 `C:\opencv\build\x64\vc16\bin\opencv_world*d.dll` 拷到 exe 同级目录 |
| 提示 `cannot load haarcascades` | 确认 `data\haarcascades\*.xml` 在 exe 同目录或工程根目录；也可设 `OPENCV_DIR` 让它去 OpenCV 自带的 `etc\haarcascades` 找 |
| 摄像头画面全黑 | 0 号常是红外/虚拟摄像头 → `--camera 1`；或关掉微信/腾讯会议等占用相机的软件 |
| 窗口一片空白 | 已修复（曾漏调 `cv::imshow`）；如果仍出现，确认编译的是最新源码 |
| 视线怎么都停在中间格 | `--gain 2.2` 提高增益；或先左右上下环视几秒让自动量程收敛；或做一次 `--calibrate` |

---

## 7. 一句话验收清单

```bat
:: 1. 能编译
powershell -ExecutionPolicy Bypass -File build.ps1 -Config Debug

:: 2. 逻辑正确（不需要摄像头）
x64\Debug\EyeGazePassword.exe --simulate --headless --password-mode --frames 300
::   → 应包含 ACCESS GRANTED，摘要显示 selections=4

:: 3. 单测全过
tests\build_test.bat
::   → 通过 95 项，失败 0 项

:: 4. 真机演示（有摄像头时）
x64\Debug\EyeGazePassword.exe --password-mode
::   → 打开窗口，出现摄像头画面 + 3×3 九宫格，注视 1-2-3-4 可解锁
```

前 3 项**不需要摄像头也不需要真人**，任何一台装了 VS 的 Windows 机器都能复现。
