---
name: framecapture
description: 在 Windows 上通过 FrameCapture 0.6+ 命令行列出显示器、录制全屏或选区、配合自动化操作分段录屏、查询与停止本次任务，或逐帧裁切 FrameCapture 生成的 MP4。用户需要实际录屏、批量录制演示或裁切这类录像时使用。
---

# FrameCapture

## 找到程序

优先使用用户指定的程序。否则检查环境变量 `FRAMECAPTURE_EXE`、本技能目录的 `executable.local`（可选的单行路径文件）、发行包根目录的 `FrameCapture.exe` 或 PATH。源码构建的默认位置是项目下的 `out\FrameCapture.exe`，若有 `.framecapture-output.local` 则按该文件指定的输出目录查找。

Windows 先检查文件版本 ≥ 0.6，再调用命令。旧版会把命令行当作打开主窗口。不要调用 `FrameCaptureQA.exe` 或 `check.exe` 录制桌面。

把真实路径赋给 PowerShell 的 `$fc`。用管道等待 GUI 程序退出并接收 JSON。每条命令读取 `$LASTEXITCODE` 和返回对象。Python 使用参数列表和 `subprocess.run(..., capture_output=True)`，从 stdout 解析 JSON。

```powershell
& $fc displays | ConvertFrom-Json
& $fc status | ConvertFrom-Json
```

## 选择范围与命令

- 确认用户希望录制的内容和时段。用 `displays` 返回的 `id`、`name`、`primary`、`x/y`、`width/height` 匹配目标。不同显示器可能同名，桌面原点可能为负。目标不明确时先确认，避免录到其他屏幕。
- `--monitor 2` 单独使用会录整块 2 号屏。`--monitor 2 --region 100 80 1280 720` 以该屏左上角为原点，单位是物理像素。给定桌面坐标时先减该屏的 x、y。宽高须为偶数，最小 146 × 50，最大 4096 × 4096，不能跨屏。省略范围就沿用软件当前选择。
- `--name` 填文件名主体，`--output` 填目录。`--audio`（系统声音）、`--mic`、`--cursor`、`--clicks` 各接 `on` 或 `off`。省略即沿用设置。只需要画面时明确关闭两路声音。CLI 覆盖只对本次录制有效。
- 固定时长用 `record`，它会等到写完文件才返回。调用方的超时时间要覆盖全部录制和保存时间。`start` 和 `record` 默认上限 300 秒，确需更长时显式传入足够的 `--max-duration`。使用与任务相符的有限时长。

```powershell
$r = & $fc record --monitor 2 --duration 10 --name Demo --audio off --mic off | ConvertFrom-Json
if ($LASTEXITCODE -ne 0 -or !$r.success) { throw ($r | ConvertTo-Json -Compress) }
$r.file
```

## 配合其他操作

每段单独启动，确认 `state` 为 `recording`、拿到 `id` 后再触发演示。此时已经收到首帧。将 ID 保存在任务上下文中，失败也应收尾。以下示例只展示调用顺序，先替换目标屏幕、文件名和演示步骤。

```powershell
$job = & $fc start --monitor 2 --name Demo --max-duration 45 --mic off | ConvertFrom-Json
if ($LASTEXITCODE -ne 0 -or !$job.success -or $job.state -ne 'recording' -or !$job.id) {
    throw ($job | ConvertTo-Json -Compress)
}
try {
    # 在这里执行已获授权的操作，等待演示结束
} finally {
    $result = & $fc stop --id $job.id | ConvertFrom-Json
    if ($LASTEXITCODE -ne 0 -or !$result.success) { throw ($result | ConvertTo-Json -Compress) }
}
$result.file
```

只停止本次 `start` 返回的 ID。不要从 `status` 取陌生任务的 ID 去停录。遇到 `ALREADY_RECORDING`、`MANUAL_RECORDING` 或 `BUSY` 保留现有任务。准备、录制和保存状态分别为 `starting`、`recording` 和 `saving`。超时或断开先查询状态，避免盲目重新录制。可用原 ID 重试 `stop`，同一托盘进程保留最近 64 次结果。遇到 `INSTANCE_NOT_READY` 先稍后重试，确认旧版仍在运行时提醒用户从托盘退出旧版。

## 裁切与交付

```powershell
& $fc trim $result.file --from 1.2 --to 8.5 | ConvertFrom-Json
& $fc trim $result.file --from-frame 72 --to-frame 510 | ConvertFrom-Json
```

两种写法选一种。只处理 FrameCapture 的 H.264 60 fps MP4。按零基帧区间 [首帧, 结束帧) 保留，可只给一个端点。原片保留，新文件带 `_clip` 后缀。

保存成功后用返回的 `file` 绝对路径核对文件、`frames` 和 `duration`。同名会自动编号。`repeated_frames` 包含静止画面延续的帧，不能直接当作性能丢帧。出现 `success: false` 时即使有路径，也要说明错误及可能保留的部分录像。只交付本次任务的结果。
