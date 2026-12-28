# Ready or Not (v1.6.1) P2P 架构与 RPC 速查笔记

> 数据来源：`ReadyOrNot/ReadyOrNot_SDK/SDK/ReadyOrNot_classes.hpp`（统计共 **67 个类、481 个 `Server_` / `Client_` / `Multicast_` RPC**）。  
> 本文档用于记录多人联机权威模型、核心 RPC 签名及后续可做的娱乐/实用功能创意。

---

## 1. P2P 网络与复制架构

Ready or Not 采用 **UE5 Listen-Server（房主即服务器）+ EOS / Steam P2P 转发** 架构：

```mermaid
flowchart LR
    Client["Client (HasAuthority == false)"]
    Host["Host / Listen Server (HasAuthority == true)"]
    Other["Other Clients"]

    Client -- "Server_* RPC (仅限自身 Owned Actor)" --> Host
    Host -- "Net 属性单向复制 / Client_* RPC" --> Client
    Host -- "Multicast_* RPC / 属性复制" --> Other
```

### 权限边界
| 角色 | `HasAuthority()` | 可直接操作范围 | 说明 |
| --- | --- | --- | --- |
| **房主 / 单人** | `true` | 全局 `UWorld`、`AScoringManager`、`ADoor`、`ACyberneticCharacter`、`ADestructibleVehicle` 等 | 修改复制属性或调用 `Multicast_*` 会广播给所有客户端 |
| **客户机** | `false` | 仅归属于自身 `UNetConnection` 的 Actor（`PlayerController`、`PlayerCharacter`、`PlayerState`、自身武器/装备组件） | 对非 Owned Actor 调 `Server_*` 会被 UE5 网络层直接丢弃；`Net` 标记属性（如 `AScoringManager::ObjectiveScoreGroups`）在本地改会被房主同步覆盖 |

### 关键结论
- 任何**无 `Server_` RPC 入口的服务端权威状态**（例如 `AScoringManager::GiveAllScores` / `RevokeAllPenalties`、`UpdateFullScoreOnKill`）均**仅单人 / 房主有效**。
- 客户机若想影响全队/服务器状态，必须走**自有 Actor 的 `Server_*` RPC**，且取决于房主端 `*_Implementation` 在 Shipping 版中是否做了权限/距离/状态校验。

---

## 2. 核心 RPC 目录（按归属分类）

### 2.1 玩家自有 Actor（客户机理论可调用 `Server_*`）

#### `AReadyOrNotCharacter`（角色基类）
| RPC 签名 | 用途 / 备注 |
| --- | --- |
| `Server_ReportToTOC(AActor* Actor, bool bPlayAnimation, bool bTocResponse)` | 远程上报目标/证据/尸体至 TOC |
| `Server_ReportTarget(AActor* Character)` | 上报目标角色 |
| `Server_ApplyPointDamage(AActor* DamagedActor, float BaseDamage, const FVector& HitFromDirection, const FHitResult& HitInfo, AController* EventInstigator, AActor* DamageCauser, TSubclassOf<UDamageType> DamageTypeClass)` | 点伤害提交（项目 `NonLethalBullets` / `KindGun` 已拦截） |
| `Server_Kill()` / `Server_Incapacitate()` | 自身击杀 / 失能 |
| `Server_CarryArrestedTarget(AReadyOrNotCharacter*)` / `Server_DropArrestedTarget(...)` / `Server_ThrowArrestedTarget(...)` | 搬运 / 放下 / 丢出已逮捕目标 |
| `Server_Interact(UObject*, UInteractableComponent*)` / `Server_DoubleTapInteract(...)` / `Server_MeleeInteract(...)` | 交互入口 |
| `Server_KickQueuedDoor()` / `Server_KickBreakQueuedDoor()` / `Server_KickFailQueuedDoor()` | 踢门系列 |
| `Server_Play3PMontage(UAnimMontage*, float StartTime, float PlayRate, bool bFromClient)` | 播放第三人称动作 |
| `Server_VoiceLine(const FString& VO, const FString& SpeakersName, bool bTeamPrefix)` | 播放角色语音台词 |
| `Server_Yell()` / `Server_PlayTOCConversation()` | 喊话 / 触发 TOC 对话 |
| `Server_RepNVGOn(bool bIsOn)` | 同步夜视仪开关 |
| `Server_ChangeTPMesh(USkeletalMesh* Body, USkeletalMesh* Face)` | 更换第三人称模型 |

#### `APlayerCharacter`（玩家角色）
| RPC 签名 | 用途 / 备注 |
| --- | --- |
| `Server_TeleportPlayerToLocation(const FVector& Location, const FVector& Direction)` | 传送至指定位置与朝向（需实测房主校验） |
| `Server_ThrowChemlight()` | 丢出荧光棒 |
| `Server_GiveAIMoveTo(ACyberneticCharacter* AI, const FVector& Location)` | 命令 AI 移动到指定点 |
| `Server_GiveAIMoveToExit(ACyberneticCharacter* AI)` | 命令已投降/已逮捕 AI 自行跑向撤离点 |
| `Server_GiveAITurnAroundOrder(ACyberneticCharacter* AI)` | 命令 AI 转身 |
| `Server_Escort(ACyberneticCharacter*)` / `Server_CancelEscort()` | 护送 / 取消护送 |
| `Server_FinishHealing()` / `Server_PrepareForHeal()` / `Server_GiveBandage(const APlayerCharacter*)` | 治疗 / 给队友绷带 |
| `Server_OnReviveComplete(APlayerCharacter*)` | 救起队友 |
| `Server_ToggleGodMode()` / `Server_ToggleNoTarget()` / `Server_ToggleFastMovement()` | 调试开关类 RPC（Shipping 版可能加了权限校验，待测） |
| `Server_SetWalkSpeed(float newWalkSpeed, float newCrouchWalkSpeed)` | 设置移动速度（项目已使用） |
| `Server_SetLowReady(bool bUp, bool bLowReady, bool bIsUserLowReady)` | 低姿持枪状态（注意勿高频发，会闪装备栏） |
| `Server_InstantSurrenderTarget()` | 使目标立即投降 |
| `Server_InstaStartArrest(APlayerCharacter*)` / `Server_InstaStartFree(APlayerCharacter*)` | 立即开始逮捕 / 解绑玩家（PVP/整活） |
| `Server_PlayPVPSpeech(const FString& SpeechRowName, ETeamType TeamType)` | 播放 PVP 语音 |
| `Server_PlaySound(USoundCue* Cue)` | 播放声音 |
| `Server_ChangeMesh(USkeletalMesh* FPMesh, USkeletalMesh* TPMesh, USkeletalMesh* TPHeadMesh)` | 更换模型 |
| `Server_ApplyPlayerEffect(...)` / `Server_ApplyPlayerEffectFor(...)` / `Server_ResetPlayerEffect(...)` | 玩家状态效果 |
| `Server_SpawnEjectedMagazine(const FTransform&, ABaseMagazineWeapon*)` | 生成抛出的弹匣 |
| `Server_KillfeedMessage(...)` / `Server_ArrestfeedMessage(...)` / `Server_FreefeedMessage(...)` | 播报消息 |
| `Server_Ping()` | 标记点 |

#### `AReadyOrNotPlayerController`（玩家控制器）
| RPC 签名 | 用途 / 备注 |
| --- | --- |
| `Server_SendChatMessage(const FRChatMessage&)` | 发送聊天消息 |
| `Server_RequestLoadoutChange(const FSavedLoadout&)` | 请求切换配装 |
| `Server_Equip(const FString& ItemName)` | 装备指定物品 |
| `Server_SetTeamType(ETeamType)` / `Server_SetSpawn(ETeamType, ESelectedSpawn)` | 切换队伍 / 出生点 |
| `Server_SetReadyState(bool bReady)` | 准备状态 |
| `Server_SetModded(bool bModded)` | Mod 标记上报 |
| `Server_StartReferendum(...)` / `Server_StartMapReferendum(...)` / `Server_StartPlayerReferendum(...)` | 发起投票 |
| `Server_LoginAsAdmin(const FString& Password)` / `Server_Admin*` | 管理员命令（通常受密码/权限限制） |
| `Server_AddMarker(...)` / `Server_AddLine(...)` / `Server_RemoveMarker(int32)` / `Server_RemoveLine(int32)` | 规划板标注 |

#### `AReadyOrNotPlayerState`（玩家状态）
| RPC 签名 | 用途 / 备注 |
| --- | --- |
| `Server_SetCustomization(const FSavedCustomization&, bool bForceLiveUpdate)` | 局内实时换装 |
| `Server_SetLoadout(const FSavedLoadout&)` | 设置配装 |
| `Server_SetReady2(bool bIsReady, const FSavedLoadout&, const FSavedCustomization&)` | 准备并同步配装/外观 |
| `Server_SetPlayerName(FName NewPlayerName)` | 设置玩家名称（联机有效：`_Validate` 恒为 `true`，服务端截断至 30 UTF-16 字符并写入 `Net`/`RepNotify` 的 `PlayerNamePrivate` 同步全队） |
| `Server_SetVoiceType(EVoiceType)` | 切换角色声线 |
| `Server_SendUnlockedDLC(EGameVersionRestriction Dlc)` | 同步已解锁 DLC 标志 |
| `Server_PushToTalk(bool)` | 按键说话状态 |

#### 装备 / 道具类（自有）
- **`AZipcuffs`**：`Server_ArrestStart(AReadyOrNotCharacter*)`、`Server_ArrestComplete()`、`Server_ArrestManualComplete()`、`Server_ArrestCancelled()`
- **`UInventoryComponent`**：`Server_AttemptEquipNewLoadout(const FSavedLoadout&)`、`Server_ChangeEquippedItem(const FItemChangeRequest&)`
- **`ABaseGrenade`**：`Server_ThrowGrenade(bool bOverarmThrow, const FVector& ThrowDirection, const FVector& ThrowStart)`、`Server_StartFastThrow()`、`Server_UpdateThrowPosition(...)`
- **`AC2Explosive`**：`Server_StartC2Placement(AActor*)`、`Server_FinishC2Placement()`

---

### 2.2 世界对象 & 房主广播 RPC（主要供房主 / 单人使用）

#### `ADoor`
- `Multicast_ExplodeDoor(AReadyOrNotCharacter* DoorBreacherCharacter, AActor* ExplosionCauser, bool bKeepHinges)`
- `Multicast_SetLocked(bool bShouldLocked)`
- `Multicast_DisableDoorInteraction(bool bSetClosed)`
- `Multicast_PlayDoorKickEffects(bool bBreakLock, bool bInFront)`
- `Multicast_PlayDoorSound(...)` / `Multicast_PlayDoorDamageSound(...)` / `Multicast_PlayElectronicDoorSound(...)`

#### `AReadyOrNotCharacter`（`Multicast_*`）
- `Multicast_PauseAllAnims(bool bPaused)`：动画定格
- `Multicast_EnableRagdoll(float Duration, bool bClearBodyVelocities)` / `Multicast_DisableRagdoll()`：临时布娃娃倒地与恢复
- `Multicast_ChangeFaceEmotion(ECharacterEmotion, float OverrideTime, float Blend, float BlendDecay, int32 Priority)`：强制表情
- `Multicast_InflictSuppression(...)`：压制效果
- `Multicast_OnExplosiveVestDetonation()`：爆炸背心引爆效果

#### `ADestructibleVehicle`
- `Multicast_DeployCarFeatures(bool bAirbag, bool bCarAlarm, bool bDisableLeftLight, bool bDisableRightLight)`
- `Multicast_BreakGlass(...)` / `Multicast_ShatterGlass(...)` / `Multicast_BreakBodyPart(...)`
- `Multicast_PlayTireDestroyedEffects(UStaticMeshComponent*)`
- `Multicast_PlayAudioEvent(UFMODEvent*, const FVector_NetQuantize&)`

#### 其他
- **`ACoopGS`**：`Multicast_TriggerActiveShooter()`、`Multicast_BroadcastNewSquadLeader(...)`、`Multicast_OnMissionEnd(...)`、`Multicast_GrantProgressionTags(float ScorePercentage)`
- **`AElevator`**：`Server_SetSelectedFloor(int32)`、`Server_OpenCloseDoors(bool)`
- **`ATelescopicLadder`**：`Server_DeployLadderAtZone(...)`、`Server_PlaceLadder()`、`Server_RemoveLadder()`
- **`UReadyOrNotGameplayEffect`**：`Server_ApplyEffect(...)`、`Server_ApplyEffectFor(...)`、`Server_ResetEffect(...)`

---

## 3. 后续可做的好玩功能 Backlog

### A. 实用类（优先推荐）
1. **全图一键远程上报 TOC**（客户机待实测）
   - 遍历已失能/死亡且未上报的嫌疑人、平民、任务目标，分帧调用 `LocalChar->Server_ReportToTOC(Target, false, true)`。
2. **一键命令人质自己跑去撤离点**（客户机待实测）
   - 遍历已逮捕平民，分帧调用 `LocalChar->Server_GiveAIMoveToExit(AI)`；或准星指哪让 AI 去哪（`Server_GiveAIMoveTo`）。
3. **传送（准星瞬移 / 传送到队友身边 / 脱困）**
   - 调用 `LocalChar->Server_TeleportPlayerToLocation(Loc, Dir)`；若客户机被房主拦截，则仅限房主/单人生效。
4. **局内无缝换装 / 换配装**
   - `PlayerState->Server_SetCustomization(Custom, true)` / `Inventory->Server_AttemptEquipNewLoadout(Loadout)`。
5. **远程包扎 / 瞬时治疗 / 远程拉起队友**
   - `Server_FinishHealing()` / `Server_GiveBandage(Teammate)` / `Server_OnReviveComplete(Teammate)`。
6. **测试客户端 `Server_ToggleGodMode()` / `Server_ToggleNoTarget()`**
   - 需反汇编或实测房主端 `_Implementation` 是否有作弊/权威校验。

### B. 联机整活类
1. **无限荧光棒迪厅（Client 理论可用）**：循环调用 `Server_ThrowChemlight()`。
2. **战术语音盒 / 变声器（Client 理论可用）**：`Server_VoiceLine(...)` / `Server_PlayPVPSpeech(...)` / `Server_SetVoiceType(...)`。
3. **全图 C2 同步炸门（Host）**：遍历 `ADoor` 调用 `Multicast_ExplodeDoor(...)`。
4. **定身术 & 全员平地摔（Host）**：对 NPC 批量 `Multicast_PauseAllAnims(true)` 或 `Multicast_EnableRagdoll(3.0f, false)`。
5. **汽车防盗警报 & 气囊交响乐（Host）**：遍历 `ADestructibleVehicle` 触发 `Multicast_DeployCarFeatures(true, true, ...)` 与 `Multicast_ShatterGlass`。

---

## 4. 实现落地注意事项（遵循 `AGENTS.md`）

1. **严格在 GameThread 调用 RPC**：所有 `Server_*` / `Multicast_*` 调用必须通过 `Cheats::EnqueueGameThreadAction(...)` 投递，执行前校验 `UWorld::GetWorld() == GVars.World && !Utils::bIsLoading.load()`。
2. **批量操作必须分帧节流**：参考 `ArrestAll`（150ms/个），避免短时间触发大量可靠 RPC 导致网络拥塞或踢线。
3. **SEH 防崩溃与 MSVC `C2712`**：包含 `__try / __except` 的函数必须是纯 POD 参数，不可包含 `std::string` / `std::vector` 等局部对象。
4. **区分权威逻辑**：服务端权威功能（如 `AScoringManager`、`Multicast_*`）加上 `GVars.PlayerController->HasAuthority()` 判断，并在本地化提示中标明 `（仅单人/房主有效）`。
5. **新增配置 4 处同步**：`Cheats.h`、`ConfigManager.cpp`、`GUI/Menu.cpp`、`Utils/Localization.cpp`。
6. **避免盲信 SDK 签名**：开工前如涉及客户端可用性，建议先在 `ReadyOrNotSteam-Win64-Shipping.exe` 中确认对应 `Server_*_Implementation` 是否校验 `HasAuthority`、距离、`bAllowCheats` 或 `bIsAdmin`。
