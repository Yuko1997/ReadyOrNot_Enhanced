#include "pch.h"
#include "Localization.h"

namespace Localization
{
    Language CurrentLanguage = Language::English;
    
    // Using unordered_map for performance, string -> {Language -> string}
    static std::unordered_map<std::string, std::unordered_map<Language, std::string>> Dictionary;

    Language GetSystemLanguage()
    {
        LANGID LangID = GetUserDefaultUILanguage();
        if (PRIMARYLANGID(LangID) == LANG_CHINESE)
        {
            return Language::Chinese;
        }
        return Language::English;
    }

    void AddString(const std::string& key, const std::string& en, const std::string& zh)
    {
        Dictionary[key][Language::English] = en;
        Dictionary[key][Language::Chinese] = zh;
    }

    const char* T(const std::string& key)
    {
        auto it = Dictionary.find(key);
        if (it != Dictionary.end())
        {
            return it->second[CurrentLanguage].c_str();
        }
        return key.c_str(); // Fallback to key itself
    }

    void Initialize()
    {
        CurrentLanguage = GetSystemLanguage();
        
        // Populate dictionary with some core strings as examples
        AddString("MENU_TITLE", "Ready or Not Free Cheat - PeachMarrow12 / Yuko1997", (const char*)u8"Ready or Not 免费辅助 - PeachMarrow12 / Yuko1997");
        AddString("TAB_ABOUT", "About", (const char*)u8"关于");
        AddString("TAB_PLAYER", "Player", (const char*)u8"玩家");
        AddString("TAB_WEAPON", "Weapon", (const char*)u8"武器");
        AddString("TAB_WORLD", "World", (const char*)u8"世界");
        AddString("TAB_NETWORK", "Network", (const char*)u8"网络");
        AddString("TAB_MISC", "Misc", (const char*)u8"杂项");
        AddString("TAB_CONFIG", "Config", (const char*)u8"配置");
    
        AddString("UNKNOWN_TRAP", "Unknown Trap", (const char*)u8"未知陷阱");
        AddString("EXPLOSIVE_TRAP", "Explosive Trap", (const char*)u8"爆炸陷阱");
        AddString("FLASHBANG_TRAP", "Flashbang Trap", (const char*)u8"闪光弹陷阱");
        AddString("ALARM_TRAP", "Alarm Trap", (const char*)u8"报警器陷阱");
        AddString("ACTIVE_FEATURES_LIST", "Active Features List", (const char*)u8"已开启功能列表");
        AddString("ACTIVE_FEATURES", "Active Features:", (const char*)u8"已开启功能:");
        AddString("GODMODE", "GodMode", (const char*)u8"无敌模式");
        AddString("INF_AMMO", "Inf Ammo", (const char*)u8"无限弹药");
        AddString("AIMBOT", "Aimbot", (const char*)u8"自瞄");
        AddString("ESP", "ESP", (const char*)u8"透视");
        AddString("SPEED_X_1F", "Speed x%.1f", (const char*)u8"速度修改 x%.1f");
        AddString("SILENT_AIM", "Silent Aim", (const char*)u8"静默自瞄");
        AddString("NOCLIP", "NoClip", (const char*)u8"穿墙模式");
        AddString("CUSTOM_RETICLE", "Custom Reticle", (const char*)u8"自定义准星");
        AddString("TRIGGERBOT", "TriggerBot", (const char*)u8"自动射击");
        AddString("PLAYER_LIST", "Player List", (const char*)u8"玩家列表");
        AddString("CURRENT_PLAYERS", "Current Players:", (const char*)u8"当前玩家:");
        AddString("GODMODE", "GodMode", (const char*)u8"无敌");
        AddString("TELEPORT_TO_ME", "Teleport to Me", (const char*)u8"传送到我这");
        AddString("GIVE_SUPER_SPEED", "Give Super Speed", (const char*)u8"赋予极速");
        AddString("HOST_ONLY_IF_YOU_ARE_NOT_THE_HOST_THIS_FEATURE_WILL_NOT_FUNCTION", "Host Only - If you are not the host, this feature will not function.", (const char*)u8"仅限房主 (Host Only) - 如果你不是房主，此功能将不起作用。");
        AddString("LANGUAGE", "Language", (const char*)u8"语言 (Language)");
        AddString("VERSION_D_D_D", "Version %d.%d.%d", (const char*)u8"版本 %d.%d.%d");
        AddString("THANKS_FOR_USING_THIS_CHEAT_S", "Thanks for using this cheat, %s!", (const char*)u8"感谢使用此辅助, %s!");
        AddString("USERNAME_NOT_FOUND_BUT_THANKS_FOR_USING_ANYWAY", "Username not found, but thanks for using anyway!", (const char*)u8"未找到用户名，但仍感谢使用！");
        AddString("CURRENT_AUTH_HOST_AUTHORITY", "Current Auth: Host (Authority)", (const char*)u8"当前权限: 主机 (Authority/Host)");
        AddString("CURRENT_AUTH_CLIENT", "Current Auth: Client", (const char*)u8"当前权限: 客户机 (Client)");
        AddString("CURRENT_AUTH_WAITING_FOR_CONTROLLER", "Current Auth: Waiting for controller...", (const char*)u8"当前权限: 等待控制器初始化...");
        AddString("GODMODE", "GodMode", (const char*)u8"无敌模式 (GodMode)");
        AddString("AUTO_HEAL", "Auto Heal & Revive (Online)", (const char*)u8"自动满血与防倒地 (联机可用)");
        AddString("AUTO_HEAL_TOOLTIP", "Uses server health RPCs to automatically refill HP, restore broken limbs, keep status healthy, and maintain revives. Works as Host or Client with zero RPCs while full HP.", (const char*)u8"通过服务端健康 RPC 自动回满血量、复位四肢与票据、维持健康状态并保持复活次数。房主与联机客机均可生效，满血健康时零发包。");
        AddString("HEAL_AND_RESTORE", "Heal & Restore Limbs", (const char*)u8"一键满血与四肢复位");
        AddString("HEAL_AND_RESTORE_TOOLTIP", "Immediately restores full HP, resets all limb health/tickets, clears injured/downed status, and refills revives via server RPCs.", (const char*)u8"立即通过服务端 RPC 回满血量、复位全部四肢血量与票据、恢复健康状态并补满复活次数。");
        AddString("INSTANT_TOOL", "Instant Tool (Lockpick/Defuse)", (const char*)u8"秒开锁 / 秒拆弹 (联机可用)");
        AddString("INSTANT_TOOL_TOOLTIP", "Instantly completes lockpicking, trap defusing, and bomb defusing via ATool::Server_ToolComplete(). Works as Host or Client.", (const char*)u8"通过 ATool::Server_ToolComplete() 瞬间完成撬锁、拆绊雷与拆弹读条，房主与联机客机均可生效。");
        AddString("INSTANT_ARREST", "Instant Arrest (Online)", (const char*)u8"秒捆绑 (联机可用)");
        AddString("INSTANT_ARREST_TOOLTIP", "Instantly completes zipcuff arrest via AZipcuffs::Server_ArrestComplete() as soon as you start arresting. Works as Host or Client.", (const char*)u8"开始捆绑时通过 AZipcuffs::Server_ArrestComplete() 瞬间完成逮捕读条，房主与联机客机均可生效。");
        AddString("THIRD_PERSON", "Third-Person Camera", (const char*)u8"第三人称视角");
        AddString("THIRD_PERSON_TOOLTIP", "Switches to the built-in third-person camera with decoupled orbit rotation so your view stays steady even while SpinBot is active.", (const char*)u8"切换为游戏内置第三人称视角，并与角色朝向解耦，开启大陀螺时镜头依然稳如泰山。");
        AddString("THIRD_PERSON_DISTANCE", "Camera Distance", (const char*)u8"第三人称镜头距离");
        AddString("SPINBOT", "Full-Body SpinBot", (const char*)u8"真·全身大陀螺 (SpinBot)");
        AddString("SPINBOT_TOOLTIP", "Spins your entire 3D character 360 deg/s with CS-style head-down & lean sync to teammates while keeping your camera and WASD movement steady. Best paired with Third-Person + Silent Aim.", (const char*)u8"全身 360° 高速旋转并同步 CS 式低头与歪身给全队，自身镜头和 WASD 走位完全不受影响；建议搭配第三人称视角 + 静默自瞄使用。");
        AddString("SPINBOT_SPEED", "Spin Speed", (const char*)u8"陀螺转速");
        AddString("AIMBOT", "Aimbot", (const char*)u8"自瞄 (Aimbot)");
        AddString("SILENT_AIM", "Silent Aim", (const char*)u8"静默自瞄 (Silent Aim)");
        AddString("SILENT_AIM_WARNING", "Overly violent, use with caution.", (const char*)u8"过于暴力，请谨慎使用");
        AddString("ESP", "ESP", (const char*)u8"透视 (ESP)");
        AddString("SPEED", "Speed", (const char*)u8"移动速度");
        AddString("ENABLE_SPEED", "Enable Speed", (const char*)u8"开启速度修改");
        AddString("FOV", "FOV", (const char*)u8"视野 (FOV)");
        AddString("CUSTOM_PLAYER_NAME", "Custom In-Game ID", (const char*)u8"自定义游戏中ID");
        AddString("CUSTOM_PLAYER_NAME_TOOLTIP", "Overrides your in-game display name (PlayerState name) and syncs to teammates in multiplayer (max 30 characters). Persists across map transitions and restores your original name when disabled.", (const char*)u8"修改你的游戏内显示名称（PlayerState 昵称），联机时会同步给全队（最多 30 个字符）。支持中英文，切图自动保持，关闭后自动恢复原 ID。");
        AddString("CUSTOM_PLAYER_NAME_INPUT", "New ID", (const char*)u8"自定义ID");
        AddString("APPLY_CUSTOM_NAME", "Apply ID", (const char*)u8"应用ID");
        AddString("RESTORE_ORIGINAL_NAME", "Restore Original", (const char*)u8"恢复原ID");
        AddString("CURRENT_INGAME_ID_S", "Current In-Game ID: %s", (const char*)u8"当前游戏中ID: %s");
        AddString("CUSTOM_ARMOUR_SLOTS", "Custom Armour Slots", (const char*)u8"修改装备槽位");
        AddString("CUSTOM_ARMOUR_SLOTS_TOOLTIP", "Overrides TotalSlots on all SWAT armours so you can carry more magazines, grenades, and tactical gear in the loadout workbench. Restores originals when disabled.", (const char*)u8"修改所有护甲（无甲/防刺/轻甲/重甲）的总装备槽位上限，可在装备台携带更多弹匣、手雷与战术道具；关闭后自动恢复原槽位。");
        AddString("ARMOUR_SLOTS_COUNT", "Total Slots", (const char*)u8"总装备槽位");
        AddString("WEAPON", "Weapon", (const char*)u8"武器");
        AddString("INFINITE_AMMO", "Infinite Ammo", (const char*)u8"无限弹药");
        AddString("AUTO_RELOAD", "Auto Reload", (const char*)u8"自动换弹");
        AddString("AUTO_RELOAD_TOOLTIP", "Automatically reloads when the current magazine is empty and spare ammo is available", (const char*)u8"当前弹匣打空且有备用弹匣时自动换弹");
        AddString("REMOVE_RECOIL", "Remove Recoil", (const char*)u8"移除后坐力");
        AddString("REMOVE_SPREAD", "Remove Spread", (const char*)u8"移除扩散");
        AddString("ADD_FULLAUTO", "Add FullAuto", (const char*)u8"添加全自动");
        AddString("ADD_PENETRATION", "Add Penetration", (const char*)u8"添加穿墙");
        AddString("INSTAKILL", "InstaKill", (const char*)u8"秒杀");
        AddString("NON_LETHAL_BULLETS", "Non-Lethal Bullets", (const char*)u8"非致命子弹 (射击改失能)");
        AddString("NON_LETHAL_BULLETS_TOOLTIP", "Prevents lethal weapon hits from killing NPCs; targets enter the incapacitated state instead and follow-up hits deal no damage.", (const char*)u8"防止武器射击直接击杀 NPC，改为进入失能状态，后续命中不再补刀致死。");
        AddString("KIND_GUN", "Kind Gun (Hit to Surrender)", (const char*)u8"善良之枪 (射击改投降)");
        AddString("KIND_GUN_TOOLTIP", "Prevents lethal weapon hits from killing NPCs; targets surrender instead and follow-up hits deal no damage.", (const char*)u8"防止武器射击直接击杀 NPC，改为进入投降状态，后续命中不再补刀致死。");
        AddString("INCREASE_FIRERATE", "Increase FireRate", (const char*)u8"增加射速");
        AddString("SHOOT_FROM_RETICLE", "Shoot from Reticle", (const char*)u8"准星处射击");
        AddString("ADD_MAGAZINE", "Add Magazine", (const char*)u8"添加弹匣");
        AddString("REFILL_LOADOUT", "Refill Loadout (Tactical)", (const char*)u8"重刷配装 (补充战术道具)");
        AddString("REFILL_LOADOUT_TOOLTIP", "Calls Server_AttemptEquipNewLoadout with your current loadout to refill grenades, C2, wedges, and tactical items.", (const char*)u8"调用 Server_AttemptEquipNewLoadout 重刷当前配装以补充手雷、C2、门楔与战术道具（联机客户机实验性功能）。");
        AddString("TRIGGERBOT", "TriggerBot", (const char*)u8"自动射击 (TriggerBot)");
        AddString("WORLD", "World", (const char*)u8"世界");
        AddString("KILL_ALL_SUSPECTS", "Kill All Suspects", (const char*)u8"杀死所有嫌疑人");
        AddString("SURRENDER_ALL_SUSPECTS", "Surrender All Suspects", (const char*)u8"降伏所有嫌疑人");
        AddString("ARREST_ALL_SUSPECTS", "Arrest All Suspects", (const char*)u8"逮捕所有嫌疑人");
        AddString("KILL_ALL_CIVILIANS", "Kill All Civilians", (const char*)u8"杀死所有平民");
        AddString("SURRENDER_ALL_CIVILIANS", "Surrender All Civilians", (const char*)u8"降伏所有平民");
        AddString("ARREST_ALL_CIVILIANS", "Arrest All Civilians", (const char*)u8"逮捕所有平民");
        AddString("COLLECT_ALL_EVIDENCE", "Collect All Evidence", (const char*)u8"收集所有证据");
        AddString("COLLECT_ALL_EVIDENCE_TOOLTIP", "Host directly marks dropped weapon evidence as collected; Client submits Server_Interact RPCs one by one (pending server distance check).", (const char*)u8"房主直接安全标记掉落武器证据为已收集；客户机会逐个发送 Server_Interact RPC（是否生效取决于房主端校验，请结合日志实测）。");
        AddString("REPORT_ALL_TO_TOC", "Report All to TOC", (const char*)u8"一键远程上报 TOC");
        AddString("REPORT_ALL_TO_TOC_TOOLTIP", "Remotely reports all unreported downed/arrested characters and active mission reportables to TOC in throttled batches via Server_ReportToTOC (works for host; client pending server check).", (const char*)u8"通过 Server_ReportToTOC 分帧远程上报所有未上报的失能/死亡/已逮捕角色与可上报任务目标（房主可用，客户机待实测）。");
        AddString("FORCE_ALL_READY", "Force All Ready", (const char*)u8"强制全员就绪");
        AddString("FORCE_ALL_READY_TOOLTIP", "Sets every lobby player's ready state to true via Server_SetReadyState. (Solo / Host only)", (const char*)u8"通过 Server_SetReadyState 把大厅内所有玩家的准备状态设为已就绪。（仅单人/房主有效）");
        AddString("AUTO_WIN", "Auto Win", (const char*)u8"自动获胜");
        AddString("UNLOCK_ALL_DOORS", "Unlock All Doors", (const char*)u8"解锁所有门");
        AddString("BULLET_TIME", "Bullet Time", (const char*)u8"子弹时间");
        AddString("FORCE_OFFICIAL_SCORE", "Official Score Patch", (const char*)u8"官方计分补丁 (绕过Mod标记)");
        AddString("FORCE_OFFICIAL_SCORE_TOOLTIP", "Patches AScoringManager, AReadyOrNotPlayerController, UCommanderProfile, and ModdedLevelDataAssets to bypass Modded session flags. Level end screen might still show modded, but it counts as official.", (const char*)u8"修补 AScoringManager、AReadyOrNotPlayerController、UCommanderProfile 与 ModdedLevelDataAssets 以绕过 Mod 标记。结算界面可能仍显示 Modded，但会按官方成绩计分。");
        AddString("FULL_SCORE_ON_KILL", "Full Score on Suspect Kill", (const char*)u8"击毙嫌疑人满分");
        AddString("FULL_SCORE_ON_KILL_TOOLTIP", "Awards full live-arrest score (35/35) and revokes suspect force penalties even when suspects are killed or incapacitated. (Solo / Host only)", (const char*)u8"击毙或使嫌疑人失能时依然给予活捉满分（35/35），并撤销对该嫌疑人的武力扣分。（仅单人/房主有效）");
        AddString("LOBBY_WEAPONS", "Lobby Weapons", (const char*)u8"警局内使用武器开火");
        AddString("LOBBY_WEAPONS_TOOLTIP", "Unlocks weapon usage and disables forced low-ready volumes inside the police station / lobby.", (const char*)u8"解除警局/大厅内的装备与开火限制，并禁用强制低姿持枪区域。");
        AddString("MISC", "Misc", (const char*)u8"杂项");
        AddString("SAVE_SETTINGS", "Save Settings", (const char*)u8"保存设置");
        AddString("LOAD_SETTINGS", "Load Settings", (const char*)u8"加载设置");
        AddString("THIS_ONLY_SAVES_LOADS_CONFIGURATION_NOT_WHICH_FEATURES_ARE_ENABLED", "This only saves/loads configuration, not which features are enabled.", (const char*)u8"这些只保存和加载配置，而不是哪些功能已启用。");
        AddString("DEBUG", "Debug", (const char*)u8"调试 (Debug)");
        AddString("ENABLE_DEBUG_OPTIONS_USED_FOR_DEVELOPMENT_AND_BUG_FINDING_PROBABLY_USELESS_FOR_YOU", "Enable debug options used for development and bug finding. Probably useless for you.", (const char*)u8"这只是开启了一些我用来查找错误和有用信息的菜单选项。对你来说可能没用。");
        AddString("DEBUG_FUNC_CONTAINS", "Debug Func Contains", (const char*)u8"调试函数名包含");
        AddString("DEBUG_OBJ_CONTAINS", "Debug Obj Contains", (const char*)u8"调试对象名包含");
        AddString("PRINT_ACTORS", "Print Actors", (const char*)u8"打印 Actor");
        AddString("CONFIG", "Config", (const char*)u8"配置");
        AddString("AIMBOT_SETTINGS", "Aimbot Settings", (const char*)u8"自瞄设置 (Aimbot Settings)");
        AddString("AIMBOT_FOV", "Aimbot FOV", (const char*)u8"自瞄视野 (Aimbot FOV)");
        AddString("REQUIRE_LOS", "Require LOS", (const char*)u8"需要可见性 (LOS)");
        AddString("TARGET_MUST_BE_VISIBLE_REQUIRES_LINE_OF_SIGHT_CHECK", "Target must be visible; requires line-of-sight check.", (const char*)u8"目标必须可见；需要视线检查。");
        AddString("TARGET_CIVILIANS", "Target Civilians", (const char*)u8"目标平民");
        AddString("TARGET_DEAD", "Target Dead", (const char*)u8"目标已死亡单位");
        AddString("TARGET_ARRESTED", "Target Arrested", (const char*)u8"目标已逮捕单位");
        AddString("TARGET_ALL", "Target All", (const char*)u8"目标所有单位");
        AddString("MAX_DISTANCE", "Max Distance", (const char*)u8"最大距离");
        AddString("MIN_DISTANCE", "Min Distance", (const char*)u8"最小距离");
        AddString("SMOOTH_AIM", "Smooth Aim", (const char*)u8"平滑自瞄");
        AddString("SMOOTHING", "Smoothing", (const char*)u8"平滑系数");
        AddString("DRAW_ARROW", "Draw Arrow", (const char*)u8"显示指向箭头");
        AddString("DRAW_FOV", "Draw FOV", (const char*)u8"显示视野范围");
        AddString("TARGET_BONE", "Target Bone", (const char*)u8"目标骨骼");
        AddString("BONE_HEAD", "Head", (const char*)u8"头部");
        AddString("BONE_NECK", "Neck", (const char*)u8"颈部");
        AddString("BONE_CHEST", "Chest", (const char*)u8"胸部");
        AddString("BONE_STOMACH", "Stomach", (const char*)u8"腹部");
        AddString("BONE_PELVIS", "Pelvis", (const char*)u8"骨盆");
        AddString("BONE_LEFT_SHOULDER", "Left Shoulder", (const char*)u8"左肩");
        AddString("BONE_LEFT_ELBOW", "Left Elbow", (const char*)u8"左肘");
        AddString("BONE_LEFT_HAND", "Left Hand", (const char*)u8"左手");
        AddString("BONE_RIGHT_SHOULDER", "Right Shoulder", (const char*)u8"右肩");
        AddString("BONE_RIGHT_ELBOW", "Right Elbow", (const char*)u8"右肘");
        AddString("BONE_RIGHT_HAND", "Right Hand", (const char*)u8"右手");
        AddString("REQUIRE_KEY_HELD", "Require Key Held", (const char*)u8"需要热键配合");
        AddString("AIMBOT_KEY", "Aimbot Key", (const char*)u8"选择自瞄按键");
        AddString("AIMBOT_ONLY_ACTIVATES_WHILE_HOLDING_THIS_KEY", "Aimbot only activates while holding this key", (const char*)u8"仅在按住此键时激活自瞄");
        AddString("EXCLUDE_TARGET_SUSPECTS", "Exclude Target Suspects", (const char*)u8"排除任务目标嫌疑人");
        AddString("REGULAR_AIMBOT_WILL_NOT_TARGET_MISSION_CRITICAL_SUSPECTS_THAT_SHOULD_BE_ARRESTED", "Regular aimbot will not target mission-critical suspects that should be arrested.", (const char*)u8"开启后常规自瞄不会瞄准需要逮捕的任务目标嫌疑人。");
        AddString("ESP_SETTINGS", "ESP Settings", (const char*)u8"透视设置");
        AddString("SHOW_TEAM", "Show Team", (const char*)u8"显示队友");
        AddString("SHOW_BOX", "Show Box", (const char*)u8"显示方框");
        AddString("SHOW_TRAPS", "Show Traps", (const char*)u8"显示陷阱");
        AddString("SHOW_DROPPED_WEAPONS", "Show Dropped Weapons", (const char*)u8"显示掉落武器");
        AddString("DROPPED_WEAPON_COLOR", "Dropped Weapon Color", (const char*)u8"掉落武器颜色");
        AddString("SURRENDERED_COLOR", "Surrendered Color", (const char*)u8"已投降(未逮捕)颜色");
        AddString("DROPPED_WEAPON", "Weapon", (const char*)u8"武器");
        AddString("SHOW_DISTANCE", "Show Distance", (const char*)u8"显示敌方距离");
        AddString("SHOW_NAME", "Show Name", (const char*)u8"显示敌方名称");
        AddString("SHOW_BONES", "Show Bones", (const char*)u8"显示骨骼");
        AddString("BULLET_TRACERS", "Bullet Tracers", (const char*)u8"显示子弹弹道");
        AddString("RAINBOW_TRACERS", "Rainbow Tracers", (const char*)u8"彩虹弹道效果");
        AddString("TRACER_DURATION", "Tracer Duration", (const char*)u8"弹道留存时间");
        AddString("TRACER_COLOR", "Tracer Color", (const char*)u8"子弹弹道颜色");
        AddString("SUSPECT_COLOR", "Suspect Color", (const char*)u8"嫌疑人颜色");
        AddString("CIVILIAN_COLOR", "Civilian Color", (const char*)u8"平民颜色");
        AddString("DEAD_COLOR", "Dead/Downed (Secured)", (const char*)u8"死亡/失能(已处理)颜色");
        AddString("DOWNED_UNSECURED_COLOR", "Downed/Dead (Unsecured)", (const char*)u8"失能/死亡(未上报/未捕)颜色");
        AddString("TEAM_COLOR", "Team Color", (const char*)u8"队友颜色");
        AddString("ARRESTED_COLOR", "Arrested Color", (const char*)u8"被捕单位颜色");
        AddString("TARGET_SUSPECT_COLOR", "Target Suspect Color", (const char*)u8"任务目标嫌疑人颜色");
        AddString("ACTIVE_OBJECTIVE_COLOR", "Active Objective Color", (const char*)u8"活跃任务目标颜色");
        AddString("COMPLETED_OBJECTIVE_COLOR", "Completed Objective Color", (const char*)u8"已完成任务目标颜色");
        AddString("ONLY_SHOW_VISIBLE_LOS", "Only Show Visible (LOS)", (const char*)u8"仅显示可见目标 (LOS)");
        AddString("BONE_OPACITY", "Bone Opacity", (const char*)u8"骨骼透明度");
        AddString("SHOW_OBJECTIVES", "Show Objectives", (const char*)u8"显示任务目标");
        AddString("OBJECTIVES_DO_NOT_SHOW_ACTUAL_PHYSICAL_LOCATIONS", "Objectives do not show actual physical locations", (const char*)u8"任务目标不显示实际位置");
        AddString("SILENT_AIM_SETTINGS", "Silent Aim Settings", (const char*)u8"静默自瞄设置 (Silent Aim Settings)");
        AddString("TARGET_SURRENDERED", "Target Surrendered", (const char*)u8"目标已投降单位");
        AddString("SILENT_AIM_FOV", "Silent Aim FOV", (const char*)u8"静默自瞄视野");
        AddString("FOV_THICKNESS", "FOV Thickness", (const char*)u8"视野线粗细");
        AddString("DRAW_ARROW", "Draw Arrow", (const char*)u8"显示追踪线");
        AddString("ARROW_THICKNESS", "Arrow Thickness", (const char*)u8"追踪线粗细");
        AddString("HIT_CHANCE", "Hit Chance", (const char*)u8"命中概率");
        AddString("MAGIC_BULLET", "Magic Bullet", (const char*)u8"魔法子弹 (Magic Bullet)");
        AddString("BULLETS_SPAWN_DIRECTLY_ON_TARGETS_RECOMMENDED_FOR_HOST_ONLY_MAY_BE_UNSTABLE_OR_NON_FUNCTIONAL_FOR_CLIENTS", "Bullets spawn directly on targets. Recommended for Host only; may be unstable or non-functional for Clients.", (const char*)u8"将子弹直接生成在目标身上。建议仅在房主(Host)时开启，客机开启可能无效或不稳定。");
        AddString("SILENT_AIM_WILL_NOT_TARGET_MISSION_CRITICAL_SUSPECTS_THAT_SHOULD_BE_ARRESTED", "Silent aim will not target mission-critical suspects that should be arrested.", (const char*)u8"开启后静默自瞄不会瞄准需要逮捕的任务目标嫌疑人。");
        AddString("MISC_SETTINGS", "Misc Settings", (const char*)u8"杂项设置 (Misc Settings)");
        AddString("RETICLE_SETTINGS", "Reticle Settings", (const char*)u8"准星设置");
        AddString("RETICLE", "Reticle", (const char*)u8"准星");
        AddString("RETICLE_COLOR", "Reticle Color", (const char*)u8"准星颜色");
        AddString("RETICLE_POSITION", "Reticle Position", (const char*)u8"准星位置");
        AddString("RETICLE_SIZE", "Reticle Size", (const char*)u8"准星大小");
        AddString("CROSS_RETICLE", "Cross Reticle", (const char*)u8"使用十字准星");
        AddString("ONLY_SHOW_WHEN_THROWING", "Only Show when Throwing", (const char*)u8"仅在投掷手雷时显示准星");
        AddString("TRIGGERBOT_SETTINGS", "TriggerBot Settings", (const char*)u8"自动射击设置 (TriggerBot)");
        AddString("TARGET_CIVILIANS", "Target Civilians", (const char*)u8"自动射击平民");
        AddString("USE_SILENT_AIM", "Use Silent Aim", (const char*)u8"自动射击使用静默自瞄");
        AddString("ENSURES_HITS_ON_TARGETS", "Ensures hits on targets", (const char*)u8"确保你能命中目标");
        AddString("EXCLUDE_TARGET_SUSPECTS", "Exclude Target Suspects", (const char*)u8"自动射击排除任务目标");
        AddString("TRIGGERBOT_WILL_NOT_SHOOT_MISSION_CRITICAL_SUSPECTS_THAT_SHOULD_BE_ARRESTED", "Triggerbot will not shoot mission-critical suspects that should be arrested.", (const char*)u8"开启后自动射击不会射击需要逮捕的任务目标嫌疑人。");
        AddString("MISC", "Misc", (const char*)u8"其他");
        AddString("DRAW_ACTIVE_FEATURES", "Draw Active Features", (const char*)u8"显示已开启的功能");
        AddString("SHOW_PLAYER_LIST", "Show Player List", (const char*)u8"显示玩家列表");
        AddString("AUTO_SAVE_SETTINGS", "Auto Save Settings", (const char*)u8"自动保存设置");
        AddString("SAVE_ACTIVE_FEATURES_STATE", "Save Active Features State", (const char*)u8"保存已启用的功能状态");
        AddString("KEYBINDS", "Keybinds", (const char*)u8"按键绑定");
        AddString("KEYBIND_PRESS_ANY_KEY", "Press any key...", (const char*)u8"按下任意按键...");
        AddString("KEYBIND_PRESS_ESCAPE_TO_CANCEL", "Press Escape to cancel binding.", (const char*)u8"按 Esc 取消绑定。");
        AddString("KEYBIND_NONE", "None", (const char*)u8"未设置");
        AddString("KEYBIND_CLEAR", "Clear Binding", (const char*)u8"清除绑定");
        AddString("TRIGGERBOT_KEY", "TriggerBot Key", (const char*)u8"选择自动射击按键");
        AddString("ESP_KEY", "ESP Key", (const char*)u8"选择透视按键");
        AddString("REFILL_LOADOUT_KEY", "Refill Loadout Key", (const char*)u8"重刷配装按键");
        AddString("AIM_KEY", "Aim Key", (const char*)u8"选择锁定目标按键");
        AddString("SECRET_FEATURES", "Secret Features", (const char*)u8"秘密功能 (Secret Features)");
        AddString("THIS_OPTION_IS_FOR_DEVELOPMENT_ONLY", "This option is for development only.", (const char*)u8"此选项仅供开发使用。");

        AddString("NETWORK_STABILIZER", "Network Stabilizer", (const char*)u8"联机稳线器 (Network Stabilizer)");
        AddString("NETWORK_STABILIZER_TOOLTIP", "Extends UE5 NetDriver timeouts, sends frequent NAT/EOS keep-alives, lifts client bandwidth caps, and smooths high-ping jitter (also active during map loading).", (const char*)u8"延长 UE5 网络驱动超时阈值、高频发送 NAT/EOS 保活包、放宽客户端带宽上限并平滑高延迟抖动（加载切图期间同样生效）。");
        AddString("NET_PRESET_GLOBAL", "Global Preset", (const char*)u8"全球联机预设");
        AddString("NET_PRESET_EXTREME", "Extreme Preset", (const char*)u8"极限抗断线预设");
        AddString("NET_CONNECTION_TIMEOUT", "Connection Timeout", (const char*)u8"连接超时阈值");
        AddString("NET_INITIAL_CONNECT_TIMEOUT", "Initial Connect Timeout", (const char*)u8"初始握手/加载超时");
        AddString("NET_KEEPALIVE_INTERVAL", "Keep-Alive Interval", (const char*)u8"保活发包间隔");
        AddString("NET_MAX_CLIENT_RATE", "Max Client Rate", (const char*)u8"客户端带宽上限");
        AddString("NET_HIGH_PING_SMOOTHING", "High-Ping Smoothing", (const char*)u8"高延迟平滑防误踢");
        AddString("NET_HIGH_PING_SMOOTHING_TOOLTIP", "Disables standby kick checks and movement discrepancy detection, enlarges smoothing window and bandwidth budget in GameNetworkManager.", (const char*)u8"关闭 GameNetworkManager 中的 Standby 防丢包误踢与移动时间差检测，放大平滑窗口与动态带宽预算。");
        AddString("NET_DISABLE_LOCAL_TIMEOUTS", "Disable Local Timeouts (bNoTimeouts)", (const char*)u8"禁用本地超时断线 (bNoTimeouts)");
        AddString("NET_DISABLE_LOCAL_TIMEOUTS_TOOLTIP", "Prevents your client/host from dropping connections locally when packets stall. Warning: if the remote host actually crashes, you may need to leave manually.", (const char*)u8"阻止本地因收包停滞主动断开连接。注意：若对方房主真的崩溃掉线，可能需要手动退出房间。");
        AddString("NET_HOST_SHIELD", "Host Disconnect Shield (Stay In Match)", (const char*)u8"房主护航盾 (防官方抖动踢回主菜单)");
        AddString("NET_HOST_SHIELD_TOOLTIP", "When hosting an active match, blocks involuntary network/travel error kicks and ReturnToMainMenu calls (for you and connected teammates). You can still leave normally from the ESC pause menu.", (const char*)u8"作为房主进行对局时，拦截官方后端/EOS 抖动触发的强制踢回主菜单事件（同时保护队友不掉出房间）。按 ESC 打开暂停菜单仍可正常手动退出。");
        AddString("NET_HOST_SHIELD_BLOCKED", "Host Shield Blocked", (const char*)u8"护航盾已拦截");
        AddString("NET_HUD_SHIELD", "Shield", (const char*)u8"护航");
        AddString("NET_ENABLE_HOST_GEOIP", "Detect Host Country (EOS / P2P GeoIP)", (const char*)u8"显示房主国家/地区 (EOS / P2P GeoIP)");
        AddString("NET_ENABLE_HOST_GEOIP_TOOLTIP", "Reads EOS host region if present, otherwise captures the dominant active outbound game UDP peer IP and queries ip-api.com (fallback: ipwho.is) asynchronously.", (const char*)u8"优先读取 EOS 房主区域参数；若服务端未提供，则捕获当前活跃的游戏 UDP 对端 IP，通过后台线程异步查询 ip-api.com（备用 ipwho.is）识别国家、城市与是否中转。");
        AddString("NET_EOS_REGION", "EOS Region", (const char*)u8"EOS 区域");
        AddString("NET_HOST_LOCATION", "Host Location", (const char*)u8"房主位置");
        AddString("NET_HOST_ISP", "Host ISP", (const char*)u8"房主运营商");
        AddString("NET_HOST_IP", "Peer IP", (const char*)u8"对端 IP");
        AddString("NET_LINK_RELAY", "[Relay]", (const char*)u8"[中转]");
        AddString("NET_LINK_DIRECT", "[Direct]", (const char*)u8"[直连]");
        AddString("NET_GEO_PENDING", "Looking up...", (const char*)u8"查询中...");
        AddString("NET_GEO_WAITING_PEER", "Waiting for UDP traffic...", (const char*)u8"等待 UDP 流量...");
        AddString("NET_HUD_HOST", "Host", (const char*)u8"房主");
        AddString("ARREST_VIP", "Arrest VIP", (const char*)u8"单独逮捕 VIP / 任务目标");
        AddString("ARREST_VIP_TOOLTIP", "Arrests only mission-objective VIP suspects and VIP civilians (by objective tag), without affecting other NPCs.", (const char*)u8"仅逮捕当前任务的 VIP 嫌疑人与 VIP 平民目标，不影响地图上的其他单位。");
        AddString("NET_SHOW_HUD", "Show Network Overlay HUD", (const char*)u8"显示实时网络悬浮窗");
        AddString("NET_HUD_SHOW_PLAYERS", "Show Room Players & Ping", (const char*)u8"悬浮窗显示房间玩家与延迟");
        AddString("NET_HUD_POSITION", "HUD Position (X, Y)", (const char*)u8"悬浮窗位置 (X, Y)");
        AddString("NET_HUD_RESET_POS", "Reset Pos", (const char*)u8"重置位置");
        AddString("NET_HUD_PLAYERS", "Players", (const char*)u8"房间玩家");
        AddString("NET_TAG_YOU", "[You]", (const char*)u8"[我]");
        AddString("NET_TAG_HOST", "[Host]", (const char*)u8"[房主]");
        AddString("NET_TAG_YOU_HOST", "[You/Host]", (const char*)u8"[我/房主]");
        AddString("NET_TAG_SPECTATING", "[Spec]", (const char*)u8"[观战]");
        AddString("NET_HUD_SPECTATING_ME", "Spectating You", (const char*)u8"正在观战你");
        AddString("NET_DIAGNOSTICS", "Live Network Diagnostics", (const char*)u8"实时网络诊断");
        AddString("NET_HUD_TITLE", "Network Telemetry", (const char*)u8"联机网络监控");
        AddString("NET_STATUS_OFFLINE", "Status: Offline / No Active NetDriver", (const char*)u8"状态: 离线 / 当前无活跃网络驱动");
        AddString("NET_DRIVER", "NetDriver", (const char*)u8"网络驱动");
        AddString("NET_ROLE", "Role", (const char*)u8"角色");
        AddString("NET_ROLE_HOST", "Host", (const char*)u8"房主 (Host)");
        AddString("NET_ROLE_CLIENT", "Client", (const char*)u8"客机 (Client)");
        AddString("NET_ROLE_UNKNOWN", "Connected", (const char*)u8"已连接");
        AddString("NET_PING", "Ping", (const char*)u8"延迟");
        AddString("NET_LOSS_SHORT", "Loss I/O", (const char*)u8"丢包 入/出");
        AddString("NET_PACKET_LOSS", "Packet Loss (In / Out)", (const char*)u8"丢包率 (入 / 出)");
        AddString("NET_SPEED", "NetSpeed", (const char*)u8"当前限速");
        AddString("NET_ACTIVE_TIMEOUTS", "Timeouts (Conn / Init)", (const char*)u8"当前超时 (连接 / 初始)");
        AddString("NET_ACTIVE_KEEPALIVE", "KeepAlive", (const char*)u8"保活");
        AddString("NET_BADGE_ACTIVE", "Stabilizer: ACTIVE", (const char*)u8"稳线器: 已生效");
        AddString("NET_BADGE_STANDBY", "Stabilizer: STANDBY", (const char*)u8"稳线器: 未启用");
        AddString("NET_HOST_SILENCE", "Host Silence", (const char*)u8"房主无响应时长");
        AddString("NET_STEAM_P2P_SECTION", "Steam P2P / SDR Relay Routing (Fallback)", (const char*)u8"Steam P2P / SDR 中转路由优化 (备用)");
        AddString("NET_EOS_P2P_SECTION", "EOS P2P Direct Routing & NAT", (const char*)u8"EOS P2P 直连路由与 NAT (主传输层)");
        AddString("NET_EOS_STATUS", "EOS P2P", (const char*)u8"EOS P2P 状态");
        AddString("NET_EOS_READY", "Ready", (const char*)u8"已捕获会话");
        AddString("NET_EOS_WAITING", "Waiting for online session...", (const char*)u8"等待进入联机会话...");
        AddString("NET_EOS_NAT_TYPE", "NAT", (const char*)u8"NAT 类型");
        AddString("NET_EOS_NAT_UNKNOWN", "Unknown", (const char*)u8"未知");
        AddString("NET_EOS_NAT_OPEN", "Open (NAT1)", (const char*)u8"开放 (NAT1)");
        AddString("NET_EOS_NAT_MODERATE", "Moderate (NAT2)", (const char*)u8"中等 (NAT2)");
        AddString("NET_EOS_NAT_STRICT", "Strict (NAT3/4)", (const char*)u8"严格 (NAT3/4)");
        AddString("NET_EOS_REFRESH_NAT", "Refresh NAT", (const char*)u8"重测 NAT");
        AddString("NET_EOS_LINK_TYPE", "EOS Link", (const char*)u8"EOS 实际链路");
        AddString("NET_EOS_LINK_IDLE", "Idle / Not Connected", (const char*)u8"空闲 / 未建立");
        AddString("NET_EOS_LINK_DIRECT", "Direct (P2P)", (const char*)u8"直连 (P2P)");
        AddString("NET_EOS_LINK_RELAY", "Relay (EOS TURN)", (const char*)u8"中转 (EOS TURN)");
        AddString("NET_EOS_UPGRADES", "Upgraded to Direct", (const char*)u8"已切直连次数");
        AddString("NET_EOS_QUEUE_INFO", "Packet Queue Max (In/Out)", (const char*)u8"收发包队列上限");
        AddString("NET_EOS_RELAY_CONTROL", "EOS Relay Policy", (const char*)u8"EOS 中继策略");
        AddString("NET_EOS_RC_NO_RELAYS", "No Relays (Direct P2P Only)", (const char*)u8"仅 P2P 直连 (禁用中继)");
        AddString("NET_EOS_RC_ALLOW_RELAYS", "Allow Relays (Default)", (const char*)u8"允许中继 (默认 / 推荐)");
        AddString("NET_EOS_RC_FORCE_RELAYS", "Force Relays (Hide IP)", (const char*)u8"强制中继 (隐藏 IP)");
        AddString("NET_EOS_RELAY_CONTROL_TOOLTIP", "Controls EOS_P2P_SetRelayControl.\n- Allow Relays (Default): Connects fast via relay if needed and upgrades to direct P2P when hole-punching succeeds.\n- No Relays: Skips relay-first for instant direct P2P, but cannot connect to peers that enforce relays.\n- Force Relays: Always routes through Epic relays.", (const char*)u8"控制 EOS_P2P_SetRelayControl 底层策略：\n- 允许中继 (默认)：先快通再后台打洞热切直连，兼容性最高。\n- 仅 P2P 直连：跳过“先中转再切直连”，可打通的房直接秒直连；但若对端强制中继将无法连接。\n- 强制中继：始终走 Epic 官方中转节点。");
        AddString("NET_EOS_ENLARGE_QUEUE", "Enlarge EOS Packet Queues (16 MB)", (const char*)u8"扩大 EOS 收发包队列至 16 MB");
        AddString("NET_EOS_ENLARGE_QUEUE_TOOLTIP", "Calls EOS_P2P_SetPacketQueueSize(16MB, 16MB) to reduce internal drops during cross-region jitter.", (const char*)u8"调用 EOS_P2P_SetPacketQueueSize 将收发队列扩容至 16 MB，减少跨国抖动时的内部丢包。");
        AddString("NET_STEAM_FORCE_ICE", "Force ICE P2P Priority & Disable Nagle", (const char*)u8"优先 ICE P2P 直连并关闭 Nagle");
        AddString("NET_STEAM_FORCE_ICE_TOOLTIP", "Enables all ICE candidates, removes ICE penalty, adds 60ms SDR penalty to favor direct P2P hole-punching, and sets NagleTime=0.", (const char*)u8"开启全部 ICE 候选地址、清零 ICE 惩罚、为 SDR 增加 60ms 路由惩罚以优先尝试 P2P 直连打洞，并将 NagleTime 设为 0 降低小包延迟。");
        AddString("NET_STEAM_AUTO_BEST_RELAY", "Auto-Lock Lowest-Ping SDR Relay", (const char*)u8"自动锁定最低延迟 SDR 节点");
        AddString("NET_STEAM_AUTO_BEST_RELAY_TOOLTIP", "Automatically forces Steam Datagram Relay to the lowest-ping POP cluster detected when P2P falls back to relay.", (const char*)u8"当 P2P 无法打洞退回中转时，自动将 Steam SDR 强制锁定到测速最低的节点。");
        AddString("NET_STEAM_RELAY_CLUSTER", "Relay Cluster Lock", (const char*)u8"手动锁定中转节点");
        AddString("NET_STEAM_AUTO_CLUSTER", "Auto", (const char*)u8"自动 (Auto)");
        AddString("NET_STEAM_REFRESH_POPS", "Refresh POP Pings", (const char*)u8"刷新节点测速");
        AddString("NET_STEAM_RESET_AUTO", "Reset to Auto", (const char*)u8"恢复自动选择");
        AddString("NET_STEAM_SDR_STATUS", "Steam SDR", (const char*)u8"Steam SDR 状态");
        AddString("NET_STEAM_UNAVAILABLE", "Unavailable", (const char*)u8"不可用");
        AddString("NET_STEAM_READY", "Ready", (const char*)u8"就绪");
        AddString("NET_STEAM_PROBING", "Probing...", (const char*)u8"测速初始化中...");
        AddString("NET_STEAM_ACTIVE_CLUSTER", "Locked Cluster", (const char*)u8"当前锁定节点");
        AddString("NET_STEAM_TOP_POPS", "Quick-Lock Nearest POPs:", (const char*)u8"一键锁定最近节点:");
    }
}
