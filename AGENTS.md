# AGENTS.md — ReadyOrNot_Enhanced

> 本文件面向后续接手的 AI Agent / 开发者，提供项目结构、构建与热重载流程、线程安全红线与历史踩坑记录。  
> `README.md` 和 `HANDOVER.md` 含早期版本描述（例如早期 `PIN` 卸载策略、旧 `Insert` 快捷键描述等），**最新实现以本文件和源码为准**。

---

## 1. 项目概览与目标环境

| 项目 | 说明 |
| --- | --- |
| 目标游戏 | Ready or Not **v1.6.1**（Steam build `27084019`，`ReadyOrNotSteam-Win64-Shipping.exe`） |
| 项目形态 | C++ internal DLL，统一 **DX11 / DX12** 自动识别 + ImGui (`1.92.6 WIP`) + MinHook + Dumper-7 SDK |
| 构建工具 | VS 2022 Community MSBuild，工具集 `v143`，目标 `Release\|x64` |
| 输出 DLL | `x64\Release\ReadyOrNot.dll` |
| 配置文件 | `x64\Release\ReadyOrNot_Settings.ini`（位于 DLL 同目录；若 DLL 位于 `hotload\` 子目录则共享父目录配置） |
| 运行日志 | `G:\SteamLibrary\steamapps\common\Ready Or Not\ReadyOrNot\Binaries\Win64\ReadyOrNot_dx12.log`（进程工作目录） |
| 崩溃报告 | `%LOCALAPPDATA%\ReadyOrNot\Saved\Crashes\UECC-*\CrashContext.runtime-xml` |
| 依赖目录 | `ReadyOrNot/ImGui`、`ReadyOrNot/minhook`、`ReadyOrNot/ReadyOrNot_SDK/SDK`（勿随意改动 SDK 生成文件） |

**当前 SDK 关键偏移**（`ReadyOrNot/ReadyOrNot_SDK/SDK/Basic.hpp`）：
- `GObjects`: `0x08C63830`
- `GNames`: `0x08B61F78`
- `GWorld`: `0x08DD1B48`
- `AppendString`: `0x00C99BA0`
- `ProcessEvent`: `0x00E54E80`（`ProcessEventIdx`: `0x4D`）

---

## 2. 构建与热重载工作流（必读）

### 首选：一键卸载 + 零锁编译脚本
```powershell
# 游戏运行中或未运行均可直接执行（Windows PowerShell 5.1）
.\hotreload.ps1

# 仅卸载运行中游戏里的 DLL（释放文件锁）
.\hotreload.ps1 -UnloadOnly

# 跳过编译，仅卸载/检查 DLL 是否就绪
.\hotreload.ps1 -NoBuild
```
- `hotreload.ps1` 会向命名事件 `Local\ReadyOrNot_Enhanced_Unload` 发信号，轮询等待游戏进程内的 DLL 安全卸载并释放 `x64\Release\ReadyOrNot.dll` 文件锁，然后直接调用 MSBuild 编译。
- **注入方式**：编译完成后，在 `Extreme Injector v3.exe`（`settings.xml` 已指向 `x64\Release\ReadyOrNot.dll`）里点击 **Inject** 即可，**无需重启游戏**。
- **不要**在 PowerShell 脚本里用 `Add-Type` 内嵌 `OpenProcess`/`CreateRemoteThread` 自动注入：Windows Defender 会拦截临时动态编译的 DLL。

### 手动 MSBuild 命令（PowerShell 5.1）
```powershell
& "D:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe" "D:\Trainer\Ready or Not\ReadyOrNot_Enhanced\ReadyOrNot.sln" -p:Configuration=Release -p:Platform=x64 -m -nologo -v:m
```
（注：当前 Shell 是 Windows PowerShell 5.1，**不要**使用 `&&` / `||`。）

### 游戏内快捷键
- **`Delete`**：开关菜单（`Hooks/EngineHooks.cpp` 中 `VK_DELETE`）
- **`End`**：手动触发安全卸载（`WM_KEYUP && wParam == VK_END`）

---

## 3. 代码目录与职责导航

| 文件路径 | 职责 |
| --- | --- |
| `ReadyOrNot/DLLMain.cpp` | DLL 入口；不再永久 `PIN`，仅启动 `MainThread` 并关闭线程句柄 |
| `ReadyOrNot/Engine.h` | `Engine`（Present/Resize/ImGui）与 `Hooks`（`HookProcessEvent`、`HookLobbyFiringRange`）声明 |
| `ReadyOrNot/Cheats.h` | 全局开关 `CVars`、各模块配置结构体（`ESPSettings`、`AimbotSettings`、`SilentAimSettings`、`MiscSettings`、`TextVars`）、跨线程队列原子标志及 `Cheats` 接口 |
| `ReadyOrNot/Hooks/Init.cpp` | 创建临时窗口获取 SwapChain VTable 并 Hook `Present` / `ResizeBuffers`，`ImGui` 初始化与中文字体加载（`msyh.ttc`）；退出分支清理 `DummyWindowClass` |
| `ReadyOrNot/Hooks/DX12Backend.cpp/.hpp` | DX12 后端、通过临时队列一次性 Hook `ExecuteCommandLists` 捕获队列后即摘钩、3 帧 in-flight 回收、`DX12::Log` / `ResetLog`、`Shutdown()` 全量复位 |
| `ReadyOrNot/Hooks/EngineHooks.cpp` | `hkPresent`、`hkResizeBuffers`、`WndProc`、分段耗时日志 `[perf]`、命名事件 `Local\ReadyOrNot_Enhanced_Unload` 监听、安全排空与 `FreeLibraryAndExitThread` 卸载逻辑 |
| `ReadyOrNot/Hooks/ProcessEventHook.cpp` | `hkProcessEvent`（刷新 GameThread 队列、`AHUD::ReceiveDrawHUD` 触发 ESP 抓帧、`NonLethalBullets` 伤害钳制、`LobbyWeapons` 拦截、`SilentAim` / `BulletTracers` 拦截）与 `HookLobbyFiringRange()` PE 特征码 Hook |
| `ReadyOrNot/Cheats/ESP.cpp` | 双线程 ESP：GameThread 构建快照（掉落武器、骨架 + 空心圆头部、纯颜色 NPC 状态、布娃娃刷新），Render Thread 纯 ImGui 绘制 |
| `ReadyOrNot/Cheats/Aimbot.cpp` | 常规自瞄逻辑 |
| `ReadyOrNot/Cheats/SilentAim.cpp` | 静默自瞄与 `MagicBullet`（目标骨骼外侧偏移生成 + 同步修正 `Direction`） |
| `ReadyOrNot/Cheats/Misc.cpp` | 队列调度（`EnqueueGameThreadAction` / `FlushGameThreadActions` / `ClearPendingWorldQueues`）、分帧逮捕（`ArrestAll` / `TickPendingArrests`）、安全证据收集（`GetAllEvidence` / `TickPendingEvidence`）、`LobbyWeapons`、`NonLethalBullets` 备份与即时还原、`UpdateOfficialScore` 等 |
| `ReadyOrNot/Cheats/GodMode.cpp` | 无敌模式相关 |
| `ReadyOrNot/GUI/Menu.cpp` | ImGui 菜单、中英文骨骼显示名映射 `GetBoneDisplayName()` |
| `ReadyOrNot/Config/ConfigManager.cpp/.h` | `ReadyOrNot_Settings.ini` 文本读写与 `SanitizeSettings()` 合法性夹取 |
| `ReadyOrNot/Utils/Utils.cpp/.h` | `IsValidActor`（纯字段零 `ProcessEvent`）、`GetActorsSnapshot()`（10Hz 互斥副本）、`GetBestTarget`、`Utils::bIsLoading`（`std::atomic<bool>`）等 |
| `ReadyOrNot/Utils/Localization.cpp/.h` | 中英文字典（`u8` UTF-8 字面量），按系统语言初始化 |
| `hotreload.ps1` | 自动卸载运行中旧 DLL → 释放锁 → MSBuild 编译 |

---

## 4. 核心架构与线程安全红线（必守）

1. **严禁在渲染线程 (`hkPresent`) 操作 UE5 游戏对象**  
   - 任何会触发 `ProcessEvent`、修改 `UObject` / Actor / Volume 属性、调用 RPC 或触发 `FMallocBinned2` 分配的操作（例如 `GetEquippedWeapon()`、`PickupEvidence()`、`Server_SetLowReady()`），**必须**通过 `Cheats::EnqueueGameThreadAction(...)` 投递到 GameThread，由 `hkProcessEvent` 调用 `FlushGameThreadActions()` 执行。
   - GameThread 动作与定时队列执行前必须校验：`UWorld::GetWorld() == GVars.World && !Utils::bIsLoading.load()`。
   - 若直接从渲染线程改 UObject，会导致 HUD 闪烁甚至 `FMallocBinned2` 堆损坏崩溃。

2. **ESP 双线程快照模型**  
   - GameThread 在 `AHUD::ReceiveDrawHUD` 中调用 `Cheats::CaptureESPOnGameThread()`，构建 `EspFrameSnapshot`（`Lines` / `Rects` / `Circles` / `Texts`）。
   - Render Thread 在 `Cheats::RenderESP()` 中仅读取快照并用 ImGui 绘制（仅当快照超过 `100ms` 未更新时才兜底重建）。

3. **切图 / 卸载必须清理队列与备份表**  
   - `Cheats::ClearPendingWorldQueues()` 负责清空待执行动作、证据队列、逮捕队列以及 `NonLethalBullets` 的备份映射（`g_SavedNonLethalWeapons` / `g_SavedNonLethalNpcs`），避免跨关卡持悬空指针。

4. **SEH 与 MSVC `C2712` 限制**  
   - 对可能正在销毁的 UE 指针建议使用 `__try / __except` 保护。
   - 包含 `__try` 的函数**不能**存在带析构函数的局部 C++ 对象（如 `std::string`、`std::vector`、`std::unordered_map`），否则触发 `C2712`。必须把 `__try` 抽成纯 POD 参数的独立 helper 函数。

5. **安全热卸载契约（新增 MinHook 必看）**  
   - 新增任何 MinHook 钩子时，**必须**：
     1. 配一个全局 `std::atomic<int>` 活跃计数器，在钩子函数入口用 `ProcessEventScope`（RAII）自增/自减。
     2. 把该计数器加入 `ReadyOrNot/Hooks/EngineHooks.cpp` `Cleanup()` 里的 `AreAllHooksDrained()` 检查。
   - `Cleanup()` 在 `WndProc` 被其他覆盖层套娃或任一计数器未归零时会放弃 `FreeLibraryAndExitThread` 并回退 `PIN` 保护，避免卸载瞬间崩溃。

---

## 5. 关键功能实现与历史踩坑记录

### 5.1 证据收集与 `TransitionMap` 无限卡加载
- **红线**：**绝不要**调用 `LocalChar->PickupEvidence(Weapon)`。它会在世界里泄漏 `BP_CollectedEvidenceActor_C` 引用，导致下次切图或回警局永久卡在 `TransitionMap` 转圈。
- **正确做法**：沿用 `Misc.cpp` 中的 `SafeCollectWeaponEvidence`（直接修改 `UEvidenceComponent` 状态 + `OnRep_EvidenceState()` + `Weapon->OnEvidenceStateChanged(Collected)` + 计分），配合 `CanSafelyPickupWeaponEvidence` 严格过滤（`!bInInventory`、`Owner == nullptr`、`GetAttachParentActor() == nullptr`、`CollectingCharacter == nullptr`、状态为 `Unclaimed`/`Dropped`）。
- `ArrestAll` 保持每 150ms 处理 1 个目标，且 `ArrestComplete` 的 `Zipcuffs` 传 `nullptr`。

### 5.2 警局内开火 (`CVars.LobbyWeapons`)
- 原生 C++ 的 `ALobbyGS::Tick`（RVA `0x4c6ca20`，不走 `ProcessEvent`）每帧调用 `IsInLobbyFiringRange(AActor*)`（RVA `0x4a763c0`），并直接覆盖 `PlayerChar->bForceLowReady`（偏移 `0x2116`）。左键开火函数（RVA `0x4b74636`）会检查该标志。
- **根治方式**：`ProcessEventHook.cpp` 中 `Hooks::HookLobbyFiringRange()` 在 PE `.text` 段用 43 字节唯一调用特征定位并 Hook `IsInLobbyFiringRange`，在 `CVars.LobbyWeapons` 开启时直接返回 `true`，配合 `Misc.cpp` 中禁用 `AForceLowReadyVolume`、清除 `bDisableEquipment` 和 `FM_Safe`/`bHasSafeMode`。
- **注意**：不要在循环里高频发送 `Server_SetLowReady` RPC（会导致装备栏闪烁）。

### 5.3 非致命子弹 (`CVars.NonLethalBullets`)
- **反汇编确认的失能阈值公式**（RVA `0x4bab051`）：
  `Threshold = MaxHealth / IncapacitationHealthMultiplier`（**是除法，不是乘法！**）。
  曾误设为 `1.05f`，导致阈值变成 `95.2% * MaxHealth`，打一枪就躺下。
- **正确做法**：**不要**改动 `IncapacitationHealthMultiplier` 和武器伤害/部位倍率（仅置零 `DismembermentDamage` 和 `ArteryHitChance`）；仅在 `Server_ApplyPointDamage` 检测到本次伤害会致死（`CurHealth - BaseDamage <= 1.0f`）时钳制到 `CurHealth - 1.0f`（或 `<= 2.0f` 时归零并调用 `Incapacitate` + `bGodMode = true`），保留原版躯干/四肢枪数手感。
- **实时开关**：`EngineHooks.cpp` 每帧无条件调用 `Cheats::UpdateNonLethalBullets()`。首次修补前在 `g_SavedNonLethalWeapons` / `g_SavedNonLethalNpcs` 备份原值，开关切换时跳过 250ms 节流立即投递应用/还原。

### 5.4 静默自瞄与 `MagicBullet`
- `SilentAim.cpp` 不修改伤害；之前一枪死主要因为默认 `text.SilentAimBone=Head`，以及旧版 `MagicBullet` 把 `SpawnLoc` 直接塞进骨骼中心且不改 `Direction`。
- 现已改为标准实现：计算 `MuzzleLocation -> TargetLocation` 的单位方向 `DirUnit`，`MagicBullet` 在目标骨骼外侧偏移 `min(Dist * 0.5, 12.0)` cm 生成，并同步把 `Direction` 设为 `AimRot` 精确指向目标骨骼。
- 菜单中两处 `TARGET_BONE` 下拉框通过 `GetBoneDisplayName()` 显示本地化中文部位名，底层仍保存内部骨骼名（如 `spine_2`）。

### 5.5 ESP 设计约定
- **掉落武器**：扫描 `ABaseWeapon`，过滤背包内 / 有 `Owner` 或父附着 / 已收集证据的武器，150m 内绘制圆点 + `武器名 (距离m)`（`ItemName.TextData` 为空时兜底本地化名）。
- **骨架头部**：利用第 0 对骨骼（`neck_1 -> Head`）屏幕距离按透视比例计算半径（`3.5 ~ 30.0` px）绘制空心圆，并同步扩展 `ShowBox`。
- **NPC 状态区分**：**纯颜色 + 透明度 + 线宽区分（不画状态文字标签）**：
  - 未逮捕：嫌疑人/任务目标/平民原色，线宽 `1.6f`
  - 已投降未捆绑：`SurrenderedColor`（橙），线宽 `1.6f`
  - 失能/死亡未上报或未捆绑：`DownedUnsecuredColor`（亮粉），线宽 `1.6f`
  - 已逮捕（存活）：`ArrestColor`（黄，`w * 0.55`），线宽 `1.0f`
  - 死亡/失能（已上报且已捆绑）：`DeadColor`（默认灰 `0.55`，`w * 0.55`），线宽 `1.0f`
- 失能/死亡布娃娃同样需要开启 `AlwaysTickPoseAndRefreshBones` 刷新骨骼（跳过对 `ActorTickInterval` / `CharacterMovement` 的修改），且不要因 `ActorLocation` 投影失败提前 `continue`。

---

## 6. 新增配置项与修改清单

每当新增一个开关、滑条或颜色配置项时，同步更新以下 4 处：
1. `ReadyOrNot/Cheats.h`（对应结构体成员及默认值）
2. `ReadyOrNot/Config/ConfigManager.cpp`（`SanitizeSettings`、`SerializeSettings`、`LoadSettings`）
3. `ReadyOrNot/GUI/Menu.cpp`（ImGui 控件）
4. `ReadyOrNot/Utils/Localization.cpp`（中英文词条）

> 提示：修改默认值后，已有的 `x64\Release\ReadyOrNot_Settings.ini` 中的旧值会覆盖新默认值，验证时注意检查 INI。

---

## 7. 常用排查入口

- 查功能/初始化/性能日志：`G:\SteamLibrary\steamapps\common\Ready Or Not\ReadyOrNot\Binaries\Win64\ReadyOrNot_dx12.log`
- 查 UE 崩溃调用栈：`%LOCALAPPDATA%\ReadyOrNot\Saved\Crashes\UECC-*\CrashContext.runtime-xml`
- 游戏升级后若 `ProcessEvent` 或 `HookLobbyFiringRange` 失效：
  1. 用 Dumper-7 重新导出并替换 `ReadyOrNot/ReadyOrNot_SDK/SDK`。
  2. 对照 `ReadyOrNotSteam-Win64-Shipping.exe` 验证 `HookLobbyFiringRange` 43 字节特征及 `0x2116`（`bForceLowReady`）偏移。
