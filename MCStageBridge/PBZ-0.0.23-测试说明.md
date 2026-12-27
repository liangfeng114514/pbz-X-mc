# MCStageBridge 0.0.23：PBZ 端恢复测试候选

这不是双端完整版。仅更新原 `MCStageBridge` 的 PBZ DLL，继续使用现有 PBZ 专用 UE4SS 4.0 r1、`MCStageAnchor`、0.0.21c 实时 Forge JAR 和 `Start-SteveLive.ps1`。不使用 0.0.20 定格预览入口。测试包不含 Minecraft 源端、Epic Fight 资产或存档。

## 本版变化

- 隐藏本地玩家网格前，需要同一会话、同一角色的新鲜 Steve 绘制证据；仅有旧表面或零可见样本不会延长隐藏。只记录原本可见、由该玩家直接拥有的网格。
- 角色无效、PBZ 失焦、暂停或关闭同步时恢复记录的网格；卸载如发生在其他线程，需要游戏线程下一次 Tick 执行恢复。暂停或切换角色结束当前已建立的会话，回到离线场景后需重新开启。
- 没有有效角色姿态或可靠镜头时，不采集作为有效攻击的新左键；情形恢复后须先松开再点。该保护不改变原游戏自身对左键的处理，也不保证 Minecraft 的武器或刀光已经出现在 PBZ。

## 手动复测

1. 只用专用离线测试场。备份原 `MCStageBridge` 目录。游戏关闭时，将 ZIP 内同名目录放入 `<游戏根目录>\platform\steam\ue4ss\Mods\`，保持 `MCStageAnchor` 在位。此版本未自动部署。
2. 取新 `dlls\main.dll` 的 SHA-256，传给原 `Start-SteveLive.ps1` 的 `-PbzDllSha256`；不要继续用 0.0.22 的值，也不要绕过校验。PowerShell 可用 `Get-FileHash -Algorithm SHA256 'main.dll 的实际路径'`。
3. 进场站稳，按一次 `F10` 采样；等待隔离 Forge 和启动器就绪后再按 `F6`。确认 Steve 能走、跳、落地和转向，并观察原角色有没有完全重叠或闪烁。
4. 用单独会话测试：再次 `F6`、失焦、暂停、换场、源帧过期。每次记录 Steve 是否停止绘制、原角色是否恢复、按键是否释放，再检查能否重新开启。暂停或换场后不要把旧会话留下的画面当成功。攻击测试须分别看 Steve 挥击、手持武器、刀光，不能用源端收到左键来替代画面证据。
5. 测完退出隔离 Forge 和游戏，并按旧项目的约定回退到 0.0.20。异常时请记下触发动作和时间，并提供 `platform\steam\ue4ss\UE4SS.log` 的对应片段；若是攻击画面问题，再附一段 PBZ 窗口录屏或 `MStageMC\logs\latest.log` 的相关片段，不附存档和启动参数。
