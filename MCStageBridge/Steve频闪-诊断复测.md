# MCStageBridge：Steve 闪烁诊断（0.0.46-frame-trace）

这不是渲染修复版。它在按住 **F5** 并按 **F6** 时采集限量 CPU 诊断，使用 PBZ 本来就有的异步遮挡查询；不额外做 GPU 回读、等待或拷贝，不改输入、武器、画质和 Forge。普通 F6 不启用本诊断。源码在本项目的 `MCStageBridge/`；交接上传件未改动。

## 先核对双端环境

- 继续用已配套的 PBZ 专用 UE4SS 4.0 r1、`MCStageAnchor`、隔离 `MStageMC` 和已知可用的 Forge/JAR。游戏目录的 `Launch-PBZMC.ps1` 只是 PBZ 启动入口，不会启动隔离 Forge 或建共享槽。
- 已有配套启动器时，记录其版本、原 DLL 与固定 Forge JAR 的 SHA-256。关闭两端，备份 `platform\steam\ue4ss\Mods\MCStageBridge` 到游戏目录之外，手动替换同名 Mod 目录；不要覆盖 `MCStageAnchor` 或 UE4SS。如果启动器校验 DLL，传入新 DLL 的 SHA-256（`Get-FileHash -Algorithm SHA256`），不要绕过校验。测试结束后恢复原目录和校验值。
- 已核对上传的 `Start-SteveLive-Follow011.ps1`：六共享槽、`MCSP2` 握手、相机文件名及 F6 启停日志标记与诊断版源码匹配；当前 PBZ 已装的 `MCStageAnchor\Scripts\main.lua` 也通过脚本要求的哈希核对。已上传的只是脚本副本，未核实原位置的 JAR、Java、参数文件或共享槽 helper；请先在原位置跑只读预检。
- 启动器依赖原目录下的 `forge-fight-011\srg.jar` 和原有工作区布局。**不要运行从当前聊天另存的副本**，用原目录里的脚本。`-PbzRoot` 若要传，应指向 `PBZ.exe` 的同目录（通常是 `platform\steam`），不是游戏根目录。

### 原目录 PowerShell 预检

在原启动器所在目录打开 PowerShell，把下面第一行改成**从诊断包解压出来**的 `main.dll` 路径。安装后用这个独立计算的哈希校验游戏里实际安装的 DLL，而不是先对游戏里的 DLL 算哈希、再拿它验证自己。

```powershell
$verifiedDll = '填入解压后的 MCStageBridge\dlls\main.dll 的完整路径'
$sha = (Get-FileHash -Algorithm SHA256 -LiteralPath $verifiedDll).Hash
.\Start-SteveLive-Follow011.ps1 -CheckOnly -PbzDllSha256 $sha
```

如果 `PBZ.exe` 不在脚本默认位置，给两条启动命令都加 `-PbzRoot '<PBZ.exe 所在目录>'`；如果原来的运行方式有 `-WorkspaceRoot`，沿用原值。预检返回 `STEVE_LIVE_DEPENDENCIES_OK` 后，启动 PBZ 进离线测试场，**在新的 PBZ 进程里只按一次 F10**。在原 PowerShell 窗口运行 ` .\Start-SteveLive-Follow011.ps1 -PbzDllSha256 $sha`（不带 `-CheckOnly`），等待隔离 Forge 就绪。单次脚本调用只服务一个 F6 会话；第二次 F6 后，核对 `STEVE_LIVE_ISOLATED_JAR_RESTORED` 再开下一段。如果恢复被拒绝，保留原 JAR 备份，先记录提示，不跳过校验或手动清扫 IPC。

## 采集一段 10–15 秒的有效样本

1. 进专用离线测试场，按 **F10** 采锚点；确认配套启动器和隔离 Forge 已就绪、共享槽可用。固定 2560×1440、场景、镜头起点、超分与画质。录制 **PBZ 最终窗口画面**，最好使用足够高帧率、能看出短暂漏帧的捕获方式；不要仅截单图。可在录屏开头拍摄一次带毫秒的系统时钟或记录录制起始时间，方便与 `present_ms` 对齐；对不齐时请标明约略时间，不做帧级断言。
2. 在 PBZ 前台，按住 **F5** 再点按 **F6** 开始，然后放开。在 `platform\steam\ue4ss\UE4SS.log` 中应看到 `[MCStageFrameTrace] armed`。静止测试时保持 10 秒；另起一次会话做慢转并快速左右各 90°、再快速约 180°，或跑跳、攻击及墙边/水面遮挡。每段单独开始和结束，单段约 10–15 秒。
3. 再按一次 **F6** 停止。先看日志的 `[MCStageFrameTrace] saved`，再退出游戏。CSV 在 `%LOCALAPPDATA%\MCStageBridge\FrameAudit-*.csv`，每次最多 4096 个已观测的 Present；不要强退后才找记录。若日志显示 `capacityReached=true`，缩短该段。将录屏、CSV 和隔离 Forge 的 `MStageMC\logs\latest.log` 同时段 `[MCStageSurface]` / `[MCStageCamera]` 片段一起留存。记录坏帧的触发动作和视频时间码。
4. 需要区分帧生成时，用同一场景、同一版本再分别录关帧生成与原生 2×，仅作测试对照，最后恢复原设置。确认停止同步、失焦、换场和退出后没有留影或卡键。

## 如何读 CSV

- 同一份 CSV 内按 `capture_ms`、`scene_frame` 配对。`scene_work` 只表示观察到场景提交证据，`display_only_candidate` 是原生 2× 下的额外调用候选，借用最近一次场景帧的编号以便对照；它不是 GPU 插帧或显示成功的证明。`uncertain` 和 `unpresented` 都不要算作最终可见帧。`present_ms` 是 PBZ 调用 Present 前在钩子里量到的 UTC 毫秒，不是显示器扫描时间。
- `session/view/surface/source_slot/odd_fence` 是 **PBZ 已接收**的源标识。`request_ms` 是采样 PBZ 源相机的时间，`accepted_ms` 是 PBZ 接收时间，不是 Forge 截图或出图的真实时间。`no_source` 不能断言 Forge 没画；需对照源端日志。`velocity_unknown` 表示速度目标状态没有得到证明，不表示速度值为 0。
- `draws` 表示确实注入过命令列表；`samples` 只有已读到查询结果才填。空值可能是尚未回读或没有提交，不等于 0。`samples > 0` 不代表四肢完整，也不能替代录像。一个场景区间多次尝试时，`attempts` 是次数，其他诊断字段保留最后一次成功提交；若全部失败，则保留最后一次失败。

## 当前证据

已有旧日志显示原生 2× 会话中 675 次提交并读回正样本。同期汇总记录 70 次目标拒绝、15 次边界拒绝、5 次视图拒绝；打印的 30 次目标拒绝样本都显示速度状态未知。这证明至少存在 PBZ 拒绝提交的路径，但没有当次逐帧录像，不能认定它就是静止和甩镜闪烁的共同根因。0.0.46 已正式编译，帧归属及容量编译期夹具通过，未安装或在游戏内复测。
