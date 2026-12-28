# PBZ × Minecraft · MCStageBridge

在同一台 Windows PC 上，把隔离 Minecraft Forge 客户端中的 Steve 实时显示在《影之刃零》（PBZ）场景中。PBZ 保持前台，提供镜头和操作；Minecraft 负责 Steve 的模型、动作及移动。两端通过本机文件消息与 GPU 共享纹理同步，不是换皮、屏幕贴图或联网插件。

**当前状态：实验性源码，限单机离线测试。** PBZ `0.0.49` 修复了同一进程内再次按 F6 后共享表面不再被接受的问题（实机日志已见连续多次 F6 会话继续提交画面）；`0.0.50` 修复 F6 会话内角色朝向被冻结（已编译并完成只读预检，尚未实机复测）。快速转镜时仍可能看到 Steve 短暂消失。本仓库不提供两款游戏、第三方 Mod、私人启动参数、存档或预编译成品。

## 从哪里开始

- **从源码构建、启动并验证：** [复现指南](docs/REPRODUCE.md)
- **了解数据流、协议与代码入口：** [项目说明](docs/PROJECT.md)
- **复测频闪和输入：** [实机验收与诊断](docs/VALIDATION.md)

| 路径 | 内容 |
|---|---|
| `MCStageBridge/pbz/` | PBZ UE4SS C++ Mod、F10 锚点 Lua、离线诊断工具与夹具 |
| `MCStageBridge/forge/` | Minecraft 1.20.1 / Forge 47.4.29 Java Mod、Shader、构建与测试入口 |
| `MCStageBridge/pbz-*-build-recipe.json` | PBZ Live、帧诊断、IPC 诊断参数 |
| `tools/windows/` | Windows 离线双端启动、D3D12 共享槽和诊断工具源码 |

本项目保留现有 `All rights reserved` 声明；公开仓库不等于采用开源许可证。第三方工具、游戏及 Mod 仍遵从各自条款。
