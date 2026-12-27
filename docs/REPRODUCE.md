# 构建与离线复现

## 1. 准备

- Windows x64，两款游戏同一台机器。PBZ 为 Steam 的 D3D12 版本，使用 [PBZ 专用 UE4SS 4.0 r1](https://www.modcraft.games/games/phantom-blade-zero/mods/1)，不要用通用版代替。PBZ 的绘制边界依赖游戏版本；不要把其他版本当成已验证兼容。
- 单独准备 Minecraft Java 1.20.1、[Forge 47.4.29](https://files.minecraftforge.net/net/minecraftforge/forge/index_1.20.1.html)、Java 17 x64；编译用完整 JDK。历史实测用 Epic Fight 20.15.4。其他内容／粒子扩展不属于此仓库；没有声称所有第三方组合可复现同一效果。
- Minecraft 使用独立游戏目录，不共享普通存档。先用正常启动器成功进入一次这个 Forge 实例，创建名为 `MCStage_Studio` 的单人测试世界，确认存在 `<MinecraftRoot>\saves\MCStage_Studio\level.dat`，正常退出。
- 两游戏保持 2560×1440 客户区；Windows GPU 驱动须支持 D3D12 以及 `GL_EXT_memory_object_win32` 和 `GL_EXT_semaphore_win32`。不要同时运行会抢占渲染钩子的抓帧工具。

## 2. 复编 PBZ

在目标为 `phantom-blade-zero` 的 ModCraft 项目中保留 `MCStageBridge/pbz/src` 的路径。PBZ Live 使用 `MCStageBridge/pbz-live-build-recipe.json`；帧诊断用 `pbz-frame-trace-build-recipe.json`，IPC 双线程诊断用 `pbz-ipc-trace-build-recipe.json`。这些 JSON 是构建参数，不是终端命令。用 PBZ 配套的 `ue4ss-cpp/v1` 构建 `src`，不改工具包版本；不带宏的空白构建并不是 Live 版。仓库不包含独立的 UE4SS 工具链，因此不承诺脱离该工具链可直接 CMake 构建。

成功后得到 `MCStageBridge/dlls/main.dll`。通过 ModCraft 安装桥接包或按专用加载器文档放置自己构建的文件；以下均相对**真正的 `PBZ.exe` 所在目录** `<PbzRoot>`（一般是 `platform\steam`）：

```text
ue4ss/Mods/MCStageBridge/enabled.txt     ← pbz/activation/enabled.txt
ue4ss/Mods/MCStageBridge/dlls/main.dll   ← 当前构建产出
ue4ss/Mods/MCStageAnchor/enabled.txt     ← pbz/anchor_diag/enabled.txt
ue4ss/Mods/MCStageAnchor/Scripts/main.lua ← pbz/anchor_diag/Scripts/main.lua
```

在安装的 `ue4ss/UE4SS-settings.ini` 中开启 `[Debug]` 的 `FileLoggingEnabled = 1`，启动器需要本次的锚点和会话日志。不要覆盖旧 `mods.txt` 或把 `graphics_diag` 装进 Live 包。锚点脚本须保持 LF 原字节；仓库提供校验值。

## 3. 复编 Forge

源码包含供复现使用的 Gradle 定义和原实测路径使用的命令式构建脚本。Gradle 定义采用历史工程同系的 ForgeGradle 7.0.42 和 Renamer 1.1.8（Gradle 9.3+），目标依赖固定为 `1.20.1-47.4.29`；需要 Maven 依赖能访问且带 JDK 17 工具链。公开版未完成全新环境的 Gradle 依赖下载与编译验证。运行：

```powershell
# 从仓库根目录；使用本机的 Gradle，不把第三方 wrapper JAR 入库
gradle -p MCStageBridge/forge clean build
```

选**已 remap 的 SRG JAR**，不是名称含 `unobfuscated` 的 named JAR。若 Gradle 依赖不可用，用已有的官方 named 依赖、named→SRG 映射与 Renamer：

```powershell
New-Item -ItemType Directory -Force .\out | Out-Null
python MCStageBridge/forge/tools/build_world_jar.py --jdk '<JDK17目录>' --classpath-file '<named-classpath.txt>' --mappings '<toSRG映射>' --renamer '<Renamer.jar>' --output '.\out\mcstagebridge-live.jar'
```

classpath 文件只放一行，Windows 用 `;`、Linux 用 `:`，包含 Forge 47.4.29 的 named 编译依赖（脚本要求其中有 `forge-1.20.1-47.4.29.jar`），而非运行时 SRG 类路径。脚本检查输出 Java 17 字节码、Mixin 清单和几个关键的 SRG 调用。将结果命名为 `mcstagebridge-live.jar` 放到**隔离实例** `mods` 中，保持同一实例只有这一份 `mcstagebridge`。计算此成品和 PBZ 成品的 SHA-256：

```powershell
(Get-FileHash -Algorithm SHA256 -LiteralPath '<构建的 main.dll>').Hash
(Get-FileHash -Algorithm SHA256 -LiteralPath '<构建的 mcstagebridge-live.jar>').Hash
```

## 4. 本机 Forge 参数

从你自己的合法 Forge 启动器获取这个实例的 **Java 17 客户端参数**（不要把 `java.exe` 本身写进去）。保留该启动器生成的 classpath、module-path、natives、assets 及正常认证参数，不要使用他人的会话或从日志复制其凭据。把 Java 参数转换为本地文件 `forge.local.args`：每行一个参数，带空格的整个参数用双引号，路径使用 `/`。文件只留在本机、不要上传。不要使用嵌套 `@file`、联机参数或任何 `-Dmcstage.*`；桥接启动器会自行加参数。

在 Forge 主类 `cpw.mods.bootstraplauncher.BootstrapLauncher` 之后，原参数应含下列值；已有字段须改原值，不能重复增加。其他由启动器生成的合法参数**不可省略**：

```text
--gameDir
"<MinecraftRoot 的绝对路径，斜杠为 />"
--launchTarget
forgeclient
--fml.mcVersion
1.20.1
--fml.forgeVersion
47.4.29
--quickPlaySingleplayer
MCStage_Studio
```

`--quickPlaySingleplayer` 是要进入的**存档目录名**，不是屏幕显示的世界名。此步骤依赖启动器能导出或查看本地 Java 参数；本仓库不含替代认证或跨启动器配置导出器。对旧账号凭据或过期会话，用原启动器重新登录，不将这些字段发给他人。

## 5. 首次联动

在 64 位 Windows PowerShell 中，从仓库根目录调用。先做两个独立检查，不启动游戏：

```powershell
.\tools\windows\Start-MCStageLive.ps1 -TestSlots

$live = @{
  PbzRoot          = '<真正的 PBZ.exe 所在目录>'
  MinecraftRoot    = '<隔离实例绝对路径>'
  JavaExe          = '<Java 17 bin\java.exe>'
  MinecraftArgFile = '<本机 forge.local.args>'
  PbzDllSha256     = '<由 PBZ 构建成品求得的 SHA-256>'
  ForgeJarSha256   = '<由 Forge 构建成品求得的 SHA-256>'
}
.\tools\windows\Start-MCStageLive.ps1 @live -CheckOnly
```

应分别看到 `STEVE_LIVE_SIX_D3D12_SLOTS_CREATED` 与 `STEVE_LIVE_DEPENDENCIES_OK`。预检能核对路径、锚点版本、安装成品哈希与核心参数，**不能**证明依赖已能实际加载。

1. 开 PBZ 到离线庭院，站稳，按 **F10** 一次。在当前 `UE4SS.log` 中确认 `[MCStageAnchor] PBZ_ANCHOR`。
2. 在 PowerShell 运行 `.\tools\windows\Start-MCStageLive.ps1 @live`。等 Forge 进测试世界并输出 `MC_ANCHOR`、启动器提示就绪。此启动器不会替换 Forge JAR，且只看隔离实例。
3. Minecraft 保持第三人称，在 PBZ 窗口前台按 **F6**。确认有 Steve 场景绘制、走动或转向。再按 **F6** 停止；启动器退出由它启动的 Forge 客户端并撤销本会话。若关闭未完成，请手动正常退出该 Forge 窗口；不要清空整个 `%LOCALAPPDATA%\MCStageBridge`。
4. 同一 PBZ 进程内如需新会话，在上一次已正常结束后重跑启动器，不重复 F10。遇到旧校准／邮箱残留，先退出两端并核对会话归属；启动器会拒绝擅自覆盖。

这不是一键安装包。详见 [实机验收与诊断](VALIDATION.md) 和 [项目说明](PROJECT.md)。
