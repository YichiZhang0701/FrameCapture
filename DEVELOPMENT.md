# 构建和验证

正式程序是原生 x64 Win32 应用，运行时使用系统图形、声音、媒体组件和显卡驱动。构建和测试工具不随 EXE 分发。界面资源已经嵌入可执行文件。

## 构建

在已安装 Visual Studio C++ x64 工具链和 Windows 11 SDK 10.0.26100 或更新版本的电脑上，从本目录运行 PowerShell。构建脚本通过 vswhere 进入开发者环境。默认构建只生成录屏程序。

新下载的源码默认把程序和中间文件写进项目根目录下的 `out`。想使用自定义构建目录，可在项目根目录新建 `.framecapture-output.local`，写一行绝对路径或相对项目根目录的路径。这个文件由 Git 忽略，仅供开发工具使用。下文示例均使用默认目录。

```powershell
.\build.ps1
.\build.ps1 -Target All -CleanBuild -Stage
```

- `App` 生成 `out/FrameCapture.exe`。静态链接 C++ 运行库。图标、图片和着色器嵌入程序。`-Stage` 将正式版写到 `out/build/App/FrameCapture.exe`，便于旧版仍在运行时验证。
- `Check` 生成 `out/checks/check.exe`。独立产生有帧编号的 D3D11 测试图，并通过 Windows Graphics Capture 录制该测试窗口。
- `UI` 生成同目录下的 `ui_check.exe`，用临时数据验证命名、F2、旧索引迁移、显示器识别、混合缩放、悬浮框布局、点击范围及删除。删除覆盖文件占用、索引占用、路径替换、列表重排、缺失和恢复。
- `QA` 生成 `FrameCaptureQA.exe`，仅连接同目录下运行中的测试图，使用隔离的设置和录像目录。用于手工检查主界面、后台快捷键和停止保存。需要先在 checks 目录运行 `.\check.exe 120 --serve --focus`，测试窗口关闭后停止。测试版禁止录制其他窗口，麦克风关闭。为了单独检查工具栏，QA 版开放工具栏和主界面的窗口截图。正式版的捕获排除逻辑由 `--probe-overlay` 验证。
- `All` 依次构建上述目标。对象文件和生成的着色器头保存在输出目录的 build 子目录中。重建前先关闭相应程序。

## 命令行实现

`native/cli.cpp` 负责解析、校验和 JSON 输出。`displays` 直接查询显示器，其余任务由主实例执行。托盘实例初始化完成后设置窗口属性，命令行进程用 `WM_COPYDATA` 传递请求和调用方工作目录。每个请求通过一次性本机命名管道接收结果。双方检查登录会话，管道拒绝远程客户端。主进程待机时没有常驻命令线程或轮询。

`app.cpp` 用临时设置副本同步主界面、选区和托盘。首帧和录制结束沿用原有通知。`capture.cpp` 在录制线程中检查帧数上限，调用方退出后限制仍生效。`trim` 由独立工作线程读取 MP4 末尾的视频包确定总帧数，再调用与界面相同的 `saveClip`。两个入口共用主线程维护的录像索引。

## 录屏实现

按下录制后，录制线程选择采集对象并准备声音端点，临时线程同时创建 D3D11 设备。设备就绪后，创建 Windows 捕获会话与初始化 NVENC、MP4 写入器并行进行。两条路径汇合后再启动声音和画面采集。临时线程只在启动阶段存在。录制线程负责创建、读取和释放 [WASAPI 采集接口](https://learn.microsoft.com/en-us/windows/win32/api/audioclient/nn-audioclient-iaudiocaptureclient)，两条路径遵循 [D3D11 上下文的线程约束](https://learn.microsoft.com/en-us/windows/win32/direct3d11/overviews-direct3d-11-render-multi-thread-intro)。

收到首帧和保存结束时，录制线程主动发消息给主窗口。界面定时器在录制期间按下一整秒唤醒，更新时长并处理可能延后的状态通知。停止后销毁定时器。待机不预热，不保留录制用的工作线程和帧缓冲。

主窗口收到关闭请求时按 `closeToTray` 决定是隐藏还是退出。这个布尔值追加到设置行的两个显示器标识后，旧配置缺省为开启。隐藏后保留接收原始输入的窗口和消息循环，跳过主窗口绘制。后台录制共用原有的启动、停止和写入流程，退出请求会等待录制结束消息。

`tray.cpp` 通过 [Shell_NotifyIconW](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shell_notifyiconw) 管理状态图标。只响应鼠标双击、键盘激活和通知点击来恢复窗口。右键使用 [TrackPopupMenuEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-trackpopupmenuex) 弹出菜单，开始和停止分开处理，避免菜单展开期间的状态变化反向触发录制。录制时长复用现有计时器。收到 [TaskbarCreated](https://learn.microsoft.com/en-us/windows/win32/shell/taskbar#taskbar-creation-notification) 后重新注册图标。注册失败才限次重试，持续不可用时把隐藏的主窗口最小化到任务栏。

列表拖动遵循系统拖动距离，按下时锁定录像 ID，超过阈值后才创建 Shell 数据对象。[SHDoDragDrop](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shdodragdrop) 只允许复制。Ctrl + C 按 [CF_HDROP](https://learn.microsoft.com/en-us/windows/win32/shell/clipboard#cf_hdrop) 提供 Unicode 文件列表及复制标志。校验文件路径和分配内存都在打开剪贴板前完成。F2 编辑期间 Ctrl + C 仍由文本框处理。

- `capture.cpp` 按显示器创建 [Windows Graphics Capture](https://learn.microsoft.com/en-us/windows/uwp/audio-video-camera/screen-capture) 帧池。对照源时间戳选择离每个 1/60 秒时间点最近的可用帧，保留一帧供下一拍判断。调度采用高精度等待定时器，始终以开始时刻推算后续采样时间。静止或缺帧时延续上一帧。
- `color.hlsl` 在 GPU 上按像素位置取选区、绘制可选点击圆环，并写入 BT.709 有限范围的 NV12 纹理。仅首帧生成一张缩略图，录制完成后读回 156 × 88 像素。程序没有整帧图像的 CPU 读回循环。
- `encoder.cpp` 使用 [NVIDIA NVENC](https://docs.nvidia.com/video-technologies/video-codec-sdk/13.0/nvenc-video-encoder-api-prog-guide/index.html) 的 Direct3D 11 输入和异步输出，H.264 High，P3 单遍，关闭 B 帧，每秒一个 IDR。以画质为目标的可变码率，按面积分配预算。头文件取自 [nv-codec-headers n12.2.72.0](https://github.com/FFmpeg/nv-codec-headers/blob/n12.2.72.0/include/ffnvcodec/nvEncodeAPI.h)，许可证原文见 [vendor/LICENSE.txt](native/vendor/LICENSE.txt)，也作为资源嵌入 EXE。
- `audio.cpp` 使用 WASAPI 默认播放设备回环和可选的默认录音设备。音频包的 QPC 时间戳与视频对齐。系统静音期间空缺补零，混合到 48 kHz 双声道。`movie.cpp` 通过系统 Media Foundation 写 H.264 和 AAC，视频直接复用已编码数据。先写同目录唯一临时文件，封装成功后禁止覆盖地改名。进程崩溃或断电时未完成的临时 MP4 可能无法播放。
- `displays.cpp` 将 GDI 屏幕和当前活动输出路径配对，按物理像素计算范围。旧设置行可继续读取，新增的全屏和选区标识追加在同一行。已保存的目标失效时不自动改录其他屏幕。
- `overlay.cpp` 把中空轮廓和半透明工具栏合并为同一个[分层窗口](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features#layered-windows)，中间的真实空洞可直接点击下方应用。参考 [winit 对窗口尺寸与绘制失步的讨论](https://github.com/rust-windowing/winit/issues/786)，纯平移只调用一次 `SetWindowPos`，复用窗口形状与工具栏图像。尺寸、缩放或停靠位置改变时才重新计算形状。Windows 对[后台窗口捕获指针](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setcapture)有限制，仅在拖动中用高精度定时器补读当前位置，松手即停止。工具栏计时按秒更新。
- `app.cpp` 在显示器下拉菜单展开时显示红色外框，关闭后隐藏。选区保持蓝色。主窗口和悬浮框使用 [WDA_EXCLUDEFROMCAPTURE](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowdisplayaffinity)。会话检查无边框能力并设置 [IsBorderRequired](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.graphicscapturesession.isborderrequired)，不修改系统隐私设置。
- `library.cpp` 调用 Windows [IFileOperation](https://learn.microsoft.com/en-us/windows/win32/api/shobjidl_core/nf-shobjidl_core-ifileoperation-setoperationflags) 请求回收和撤销记录。按确认框的文件标识、时间和大小复核目标，在 Shell 删除回调里再次检查回收标记和文件身份。拒绝回收时回滚索引，不主动改为永久删除。
- `app.cpp`、`select.cpp` 和 `paint.cpp` 使用 Win32、Direct2D、DirectWrite 和 WIC。界面按事件刷新。快捷键用 Windows 原始输入，只对指定键的按下和释放作响应，组合时检查左右 Alt，不拦截或记录输入。`library.cpp` 维护本机索引和缩略图，列表只绘制可见行，内存缓存最多 24 张。
- `ui/` 保留图标和插画的绘制脚本。需要重新生成界面资源时，可在已安装 Playwright 和 Chrome 的环境下运行 `node ui/native-art.cjs`。常规编译直接使用 `native/art.png` 和 `native/frame.ico`。

## 逐帧裁切

目标是准确保留两个手柄之间的画面，原片不变，片段可单独播放。调查了 [LosslessCut 的 Smart Cut 讨论](https://github.com/mifi/lossless-cut/issues/126)、[SmartCut](https://github.com/skeskinen/smartcut) 和 [MP4 编辑列表隐藏画面的兼容问题](https://github.com/mifi/lossless-cut/issues/3057)。导出时实际去掉区间外的画面，播放器无需识别隐藏范围。程序运行时无需安装其他剪辑软件或额外编解码包。

- `timeline.cpp` 按帧记录半开区间 `[first, end)`。起点对应第一帧，终点预览 `end - 1`，最小片段为一帧。进入裁切页先复用列表里已有的缩略图。首次播放或静帧预览失败时，`editor.cpp` 才创建 Windows Media Engine。
- `cut.cpp` 的 `StillReader` 用一个后台解码器优先处理当前画面，再按拖动方向预读相邻帧，最后生成十幅时间轴小图。逆向拖动时分段正序解码，松手后只接收目标帧。缓存最多 16 张 960 × 540 的 32 位预览图，约 31.6 MiB，不含解码器、显示位图和时间轴小图。离开裁切页释放缓存和解码器。保存片段仍从原文件取帧。预览优先走 [Media Foundation 的 D3D 解码](https://learn.microsoft.com/en-us/windows/win32/medfound/mf-source-reader-d3d-manager)，初始化失败或小选区使用软件解码。
- `cut.cpp` 仅支持本软件的 H.264 60 fps、无 B 帧录像。检查关键帧标记和实际 IDR 单元，起点落在 IDR 时直接复制。其他起点从首个保留帧重新编码到下一个 IDR，之后直接复制原始 H.264 数据。原片每秒有一个 IDR，常规最多重编码 59 帧。若原片与当前 NVENC 的 SPS/PPS 不一致，重编码整个选区。封装器为新片从零开始生成时间戳。
- 每帧对应 800 个 48 kHz 双声道采样。声音从切点前开始解码，按时间戳保留所需采样并重新编码 AAC。无声片段保持无声，AAC 最后一包可能补齐到 1024 个采样。保存时锁定原片，输出写入同目录独占临时文件，完成后无覆盖发布。取消时清除未完成的片段。

## 复测

需要 Python 和 `av`、`numpy`、`psutil`。独立的 `bench_encoder.py` 还需要 `imageio-ffmpeg` 和 `nvidia-smi`。先用 `.\build.ps1 -Target All -Stage` 构建全部测试程序。以下命令均从源码目录执行。测试不会打开麦克风或保存桌面画面。

`verify_cli.py` 在独立临时目录启动 QA 版与合成测试图，覆盖首帧确认、录制互斥、重复停止、客户端中断、超时保存、参数隔离及帧级裁切。运行前请退出其他 QA 实例，正式版可继续运行。

```powershell
Push-Location .\out\checks
.\ui_check.exe
.\ui_check.exe --offscreen
.\check.exe --controls
.\check.exe --controls --local-drop
.\check.exe 1 --cancel-start --mute
.\ui_check.exe --motion
.\check.exe --probe-overlay
.\check.exe 5 --check-monitor --region --mute
Pop-Location
python -B verify.py
python -B verify_cli.py
python -B verify_clips.py --editor
python -B bench_startup.py --rounds 3 --idle-rounds 1 --report startup
python -B bench_capture.py --seconds 60 --mute --report fc03_60s
python -B bench_capture.py --seconds 18 --bars --half --report timed_60hz
```

`ui_check.exe` 默认用隔离文件验证删除保护和失效记录移除。可选 `--recycle` 会将自建的单个测试文件实际移入 Windows 回收站。`--motion` 检查多种尺寸下的拖动耗时，校验系统窗口的工具栏接缝、边缘与中空区域，统计重建和重绘次数。测得的是窗口移动调用的耗时，不含显示器刷新延迟。

`ui_check.exe --offscreen` 校验设置弹层、控件命中区域、默认快捷键和旧索引读取，跳过需要展示悬浮框的测试。`check.exe --controls` 在独立临时目录里创建隐藏的窗口，调用应用的交互逻辑。它检查右 Alt + F12 的按下与释放、恢复默认、设置弹层的点击与键盘隔离、主窗口尺寸与列表状态、每台显示器上的全屏切换和选区恢复。测试不向系统发送按键，不注册全局输入，也不采集桌面。

控件检查还验证 Enter 默认确认、按键重复、取消、文件被占用、列表变化和拖动阈值。Ctrl + C 测试在内存检查文件列表和复制标志，不打开用户剪贴板。`--local-drop` 让 Windows 文件夹实际接收一份测试文件，检查副本和原文件。可在同目录另开一个终端运行 `check.exe 60 --serve --detail`，再运行 `check.exe --controls --trigger` 检查隐藏主窗口的按钮、首帧和保存流程。

`bench_startup.py` 使用两个进程，持续滚动的 2560 × 1440 测试图与录制进程分开。每组新建进程，连续录制四次，分开统计首次和后续耗时，逐帧解码并检查开头六帧。最后几组可让进程在录制结束后留待采样，记录 CPU 时间、线程、句柄和内存。可选 `--reference 文件名.exe` 在 checks 目录中指定同样支持 `--series`、`--idle-after` 的对照构建，交换先后顺序。可选 `--region` 测框选区域，`--mute` 测关闭声音的情况。首帧统计从录制线程进入录制流程起算，严格保留旧版计时口径。启动阶段停止可用 `--cancel-start` 单独检查。

独立的 `--probe-overlay` 先确认桌面已解锁，在各屏短暂显示一条不透明纯色测试图，覆盖选区与工具栏。仅回读测试图内四条边与工具栏所在的像素线。依次检查默认排除、允许捕获和重新排除三种状态。只输出计数，不编码、不保存图像。

`verify_clips.py` 在 checks 的临时子目录中生成合成录像，调用 `check.exe --cut 文件 宽 高 总帧数 起帧 结束边界`，检查逐帧编号、压缩数据、时间戳和音频脉冲。覆盖最小选区、非对齐尺寸、重名、二次裁切、单帧、关键帧切点、解码路径和编码参数不兼容等情形。可选 `--editor` 还会调用 `check.exe --editor 文件 宽 高 总帧数`，静音离屏验证定位、播放、停止、取消和保存。结果写入 `checks/clip-tests.json`。

`--check-monitor` 会构造并关闭本机显示器的捕获会话，实际开始采集的只有合成测试窗。`--probe-output` 打开系统回环来检查时序和包计数，用定时测试脉冲替换输出声音。`--mute` 只写视频轨。`bench_capture.py` 在单独进程绘制测试图，测录制进程的 CPU、工作集、专用提交量和整卡的引擎占用。`verify.py` 用 PyAV 解码检查帧号、时间戳、四色基准和声音脉冲。`compare_quality.py` 按源帧编号配对两份合成录像，比较中心区域的亮度误差。

`%LOCALAPPDATA%\FrameCapture\recordings.tsv` 中 `no_new_capture` 表示这次取样没有更新可用的桌面画面，静止桌面也计入。`late_intervals` 表示调度延迟超过一个输出帧间隔的次数。两者都不能单独证明录制发生了可见掉帧。
