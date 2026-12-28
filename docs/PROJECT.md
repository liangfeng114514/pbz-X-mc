# 项目说明

## 目标与非目标

让两款合法安装的游戏在单机试验场配合运行：PBZ 玩家输入驱动 Minecraft 里的真实 Steve，Minecraft 回传位移和渲染表面，PBZ 在自己的场景中绘制他。项目不替换 PBZ 原资源，不扩展联网、存档、背包、伤害或碰撞机制。动作控制、武器可见性和刀光可见性是不同验收项。

## 数据流

1. PBZ 用 F10 采站立锚点。隔离 Forge 进入 `MCStage_Studio` 并采自己的锚点，启动器按两端朝向和厘米／方块比例生成校准信息。
2. 启动器建立六个 D3D12 槽位，每个槽传底色/覆盖、法线、深度和 fence。两端须使用支持相应 Windows OpenGL 外部内存/信号量扩展的兼容 GPU；双显卡机器优先让两端在同一适配器。
3. PBZ 用 `camera.v1.mcb` 发布相机；Forge 只在正确的隔离世界和会话下渲染。返回值按会话、视图、表面、姿态、尺寸和 fence 验证，不使用过期的表面强行补画。源完成使用奇数 fence，归还使用偶数 fence。
4. PBZ 的真实场景提交将共享表面写回当前场景，处理深度、运动向量和水面遮挡。额外 Present 候选不等同于真实场景帧，也不代表画面已显示。
5. `MCI2` 回传输入（含松键、攻击计数和原时戳）。`0.0.48` 将输入文件写入放在独立线程，保留原有会话和时效守卫；相机文件替换及回执扫描自身仍可能阻塞。
6. `0.0.49` 让同一 Forge 进程（同一宿主 token）的共享槽在 F6 会话结束后保留纹理、fence 和奇偶时序，只有换新 Forge 进程或新 token 才整体重置，修复同一进程内再次按 F6 后表面不再被接受。`0.0.50` 在 F6 会话内维护 `MCI2` 的 `facing`：按住 WASD 时跟随镜头 yaw，松开后保持最后朝向，不再读取被冻结的 PBZ 前台角色前向向量。

## 阅读顺序

| 链路 | 入口（均相对 `MCStageBridge/`） |
|---|---|
| PBZ 初始化、热键及 GPU 帧边界 | `pbz/src/Probe.cpp`、`GBufferTrace.inl`、`ViewTrace.inl` |
| 相机、回执、输入线程 | `pbz/src/LocalCameraMailbox.hpp`、`PbzSurfaceInbox.hpp`、`StageLocalInputPublisher.hpp`、`StageIpcTrace.hpp` |
| 会话、渲染和淡出保护 | `pbz/src/StageLiveProtocol.hpp`、`StageSceneSubmit.inl`、`StagePoseTick.hpp`、`StageSurfaceDraw.hpp` |
| Forge 相机和 GPU 导出 | `forge/src/main/java/mcstage/bridge/WorldCameraStage.java`、`WorldSurfaceCapture.java`、`SteveInterop.java` |
| Forge 输入与攻击 | `forge/src/main/java/mcstage/bridge/LiveControl.java`、`EpicFightAttack.java` |

每次改动优先固定一个端的版本，分别验证是否能构建、启动、匹配会话以及上屏，不使用 GPU 正回读替代截图／录像证据。
