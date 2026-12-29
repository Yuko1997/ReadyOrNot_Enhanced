#include "pch.h"
#include "Engine.h"
#include "Menu.h"
#include "Config/ConfigManager.h"

#define MAJORVERSION 2
#define MINORVERSION 5
#define PATCHVERSION 0

namespace GUI
{
    bool ShowMenu = true;
    ImGuiKey TriggerBotKey = ImGuiKey_None;
    ImGuiKey ESPKey = ImGuiKey_None;
    ImGuiKey RefillLoadoutKey = ImGuiKey_None;
    ImGuiKey AimButton = ImGuiKey_None;
}

static const std::pair<const char*, std::string> BoneOptions[] = {
	{"BONE_HEAD", BoneList.HeadBone},
	{"BONE_NECK", BoneList.NeckBone},
	{"BONE_CHEST", BoneList.ChestBone},
	{"BONE_STOMACH", BoneList.StomachBone},
	{"BONE_PELVIS", BoneList.PelvisBone},
	{"BONE_LEFT_SHOULDER", BoneList.LeftShoulderBone},
	{"BONE_LEFT_ELBOW", BoneList.LeftElbowBone},
	{"BONE_LEFT_HAND", BoneList.LeftHandBone},
	{"BONE_RIGHT_SHOULDER", BoneList.RightShoulderBone},
	{"BONE_RIGHT_ELBOW", BoneList.RightElbowBone},
	{"BONE_RIGHT_HAND", BoneList.RightHandBone}
};

static const char* GetBoneDisplayName(const std::string& BoneName)
{
	for (int i = 0; i < IM_ARRAYSIZE(BoneOptions); i++)
	{
		if (BoneOptions[i].second == BoneName)
			return Localization::T(BoneOptions[i].first);
	}
	return BoneName.c_str();
}

void GUI::AddDefaultTooltip(const char* desc)
{
	if (ImGui::IsItemHovered())
	{
		ImGui::BeginTooltip();
		ImGui::PushTextWrapPos(ImGui::GetFontSize() * 35.0f);
		ImGui::TextUnformatted(desc);
		ImGui::PopTextWrapPos();
		ImGui::EndTooltip();
	}
}

void GUI::HostOnlyTooltip()
{
	AddDefaultTooltip(Localization::T("HOST_ONLY_IF_YOU_ARE_NOT_THE_HOST_THIS_FEATURE_WILL_NOT_FUNCTION"));
}

namespace
{
	struct KeybindCaptureState
	{
		ImGuiKey* Target = nullptr;
		ImGuiKey Previous = ImGuiKey_None;
	};

	KeybindCaptureState g_KeybindCapture;

	void CancelKeybindCapture()
	{
		if (g_KeybindCapture.Target)
			*g_KeybindCapture.Target = g_KeybindCapture.Previous;
		g_KeybindCapture.Target = nullptr;
	}

	ImGuiKey PollPressedKey()
	{
		for (int KeyValue = ImGuiKey_NamedKey_BEGIN; KeyValue < ImGuiKey_NamedKey_END; ++KeyValue)
		{
			const ImGuiKey Candidate = static_cast<ImGuiKey>(KeyValue);
			if (Candidate == ImGuiKey_Escape || Candidate == ImGuiKey_MouseWheelX || Candidate == ImGuiKey_MouseWheelY)
				continue;
			if (ImGui::IsKeyPressed(Candidate, false))
				return Candidate;
		}
		return ImGuiKey_None;
	}

	void RenderKeybindField(const char* Label, ImGuiKey& Key, bool bAllowNone, const char* Tooltip)
	{
		ImGui::PushID(Label);

		if (g_KeybindCapture.Target == &Key)
		{
			if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
				CancelKeybindCapture();
			else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false))
				CancelKeybindCapture();
			else
			{
				const ImGuiKey Captured = PollPressedKey();
				if (Captured != ImGuiKey_None)
				{
					Key = Captured;
					g_KeybindCapture.Target = nullptr;
				}
			}
		}

		const bool bCapturing = g_KeybindCapture.Target == &Key;
		const char* Preview = Localization::T("KEYBIND_PRESS_ANY_KEY");
		if (!bCapturing)
			Preview = (Key == ImGuiKey_None) ? Localization::T("KEYBIND_NONE") : ImGui::GetKeyName(Key);
		if (!Preview || !*Preview)
			Preview = Localization::T("KEYBIND_NONE");

		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(Label);
		ImGui::SameLine();
		if (bCapturing)
			ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.28f, 0.47f, 0.76f, 1.0f));
		const bool bPressed = ImGui::Button("##KeybindValue", ImVec2(180.0f * Engine::UIScale, 0.0f));
		if (bCapturing)
			ImGui::PopStyleColor();

		const ImVec2 ButtonMin = ImGui::GetItemRectMin();
		const ImVec2 ButtonMax = ImGui::GetItemRectMax();
		const ImVec2 TextSize = ImGui::CalcTextSize(Preview);
		ImGui::GetWindowDrawList()->AddText(
			ImVec2(ButtonMin.x + (ButtonMax.x - ButtonMin.x - TextSize.x) * 0.5f, ButtonMin.y + (ButtonMax.y - ButtonMin.y - TextSize.y) * 0.5f),
			ImGui::GetColorU32(ImGuiCol_Text), Preview);

		if (bPressed)
		{
			if (bCapturing)
				CancelKeybindCapture();
			else
			{
				g_KeybindCapture.Target = &Key;
				g_KeybindCapture.Previous = Key;
			}
		}

		if (bAllowNone && !bCapturing)
		{
			if (ImGui::BeginPopupContextItem("##KeybindClear"))
			{
				if (ImGui::MenuItem(Localization::T("KEYBIND_CLEAR")))
					Key = ImGuiKey_None;
				ImGui::EndPopup();
			}
		}

		if (bCapturing)
			GUI::AddDefaultTooltip(Localization::T("KEYBIND_PRESS_ESCAPE_TO_CANCEL"));
		else if (Tooltip)
			GUI::AddDefaultTooltip(Tooltip);

		ImGui::PopID();
	}
}

bool GUI::IsCapturingKeybind()
{
	return g_KeybindCapture.Target != nullptr;
}

void GUI::AbortKeybindCapture()
{
	CancelKeybindCapture();
}


void GUI::RenderMenu()
{
	if (!ShowMenu)
	{
		CancelKeybindCapture();
		return;
	}

	ImGui::SetNextWindowSize(ImVec2(600.0f * Engine::UIScale, 500.0f * Engine::UIScale), ImGuiCond_FirstUseEver);
	ImGui::SetNextWindowSizeConstraints(ImVec2(500.0f * Engine::UIScale, 400.0f * Engine::UIScale), ImVec2(FLT_MAX, FLT_MAX));
	ImGui::Begin(Localization::T("MENU_TITLE"), nullptr, ImGuiWindowFlags_NoCollapse);

	ImGui::SeparatorText("Hello, Have Fun Cheating!");

	if (ImGui::BeginTabBar("MainTabBar"))
	{
		if (ImGui::BeginTabItem(Localization::T("TAB_ABOUT")))
		{
			static const char* HostLangs[] = { "English", "简体中文" };
			int CurrentLangIdx = (int)MiscSettings.CurrentLanguage;
			if (ImGui::Combo(Localization::T("LANGUAGE"), &CurrentLangIdx, HostLangs, IM_ARRAYSIZE(HostLangs)))
			{
				MiscSettings.CurrentLanguage = (Language)CurrentLangIdx;
				Localization::CurrentLanguage = MiscSettings.CurrentLanguage;
			}

			ImGui::Separator();

			ImGui::Text(Localization::T("VERSION_D_D_D"), MAJORVERSION, MINORVERSION, PATCHVERSION);

			const std::string CachedPlayerName = Cheats::GetCachedPlayerName();
			if (!CachedPlayerName.empty())
			{
				ImGui::Text(Localization::T("THANKS_FOR_USING_THIS_CHEAT_S"), CachedPlayerName.c_str());
			}
			else
			{
				ImGui::Text(Localization::T("USERNAME_NOT_FOUND_BUT_THANKS_FOR_USING_ANYWAY"));
			}

			if (Utils::IsValidActor(GVars.PlayerController))
			{
				if (GVars.PlayerController->Role == ENetRole::ROLE_Authority)
					ImGui::TextColored(ImVec4(0, 1, 0, 1), Localization::T("CURRENT_AUTH_HOST_AUTHORITY"));
				else
					ImGui::TextColored(ImVec4(1, 0, 0, 1), Localization::T("CURRENT_AUTH_CLIENT"));
			}
			else
			{
				ImGui::TextColored(ImVec4(1, 1, 0, 1), Localization::T("CURRENT_AUTH_WAITING_FOR_CONTROLLER"));
			}

			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem(Localization::T("TAB_PLAYER")))
		{
			if (ImGui::Checkbox(Localization::T("GODMODE"), &CVars.GodMode))
				Cheats::EnqueueGameThreadAction([]() { Cheats::ToggleGodMode(); });
			HostOnlyTooltip();

			ImGui::Checkbox(Localization::T("AUTO_HEAL"), &CVars.AutoHeal);
			AddDefaultTooltip(Localization::T("AUTO_HEAL_TOOLTIP"));

			if (ImGui::Button(Localization::T("HEAL_AND_RESTORE")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::HealAndRestorePlayer(); });
			AddDefaultTooltip(Localization::T("HEAL_AND_RESTORE_TOOLTIP"));

			ImGui::Checkbox(Localization::T("INSTANT_TOOL"), &CVars.InstantTool);
			AddDefaultTooltip(Localization::T("INSTANT_TOOL_TOOLTIP"));

			ImGui::Checkbox(Localization::T("INSTANT_ARREST"), &CVars.InstantArrest);
			AddDefaultTooltip(Localization::T("INSTANT_ARREST_TOOLTIP"));

			ImGui::Separator();
			ImGui::Checkbox(Localization::T("THIRD_PERSON"), &CVars.ThirdPerson);
			AddDefaultTooltip(Localization::T("THIRD_PERSON_TOOLTIP"));
			if (CVars.ThirdPerson)
				ImGui::SliderFloat(Localization::T("THIRD_PERSON_DISTANCE"), &CVars.ThirdPersonDistance, 80.0f, 450.0f, "%.0f");

			ImGui::Checkbox(Localization::T("SPINBOT"), &CVars.SpinBot);
			AddDefaultTooltip(Localization::T("SPINBOT_TOOLTIP"));
			if (CVars.SpinBot)
				ImGui::SliderFloat(Localization::T("SPINBOT_SPEED"), &CVars.SpinBotSpeed, 90.0f, 2160.0f, "%.0f deg/s");

			ImGui::Checkbox(Localization::T("AIMBOT"), &CVars.Aimbot);

			ImGui::Checkbox(Localization::T("SILENT_AIM"), &CVars.SilentAim);
			AddDefaultTooltip(Localization::T("SILENT_AIM_WARNING"));

			ImGui::Checkbox(Localization::T("ESP"), &CVars.ESP);

			ImGui::SliderFloat(Localization::T("SPEED"), &CVars.Speed, 1, 30, "%.1f");
			ImGui::SameLine();
			ImGui::Checkbox(Localization::T("ENABLE_SPEED"), &CVars.SpeedEnabled);

			if (ImGui::SliderFloat(Localization::T("FOV"), &CVars.FOV, 0.1f, 179.9f))
			{
				Cheats::EnqueueGameThreadAction([]() { Cheats::ChangeFOV(); });
			}

			ImGui::Separator();
			ImGui::Checkbox(Localization::T("CUSTOM_PLAYER_NAME"), &CVars.CustomPlayerName);
			AddDefaultTooltip(Localization::T("CUSTOM_PLAYER_NAME_TOOLTIP"));
			if (ImGui::InputText(Localization::T("CUSTOM_PLAYER_NAME_INPUT"), &TextVars.CustomPlayerName, ImGuiInputTextFlags_EnterReturnsTrue))
			{
				Cheats::ApplyCustomPlayerNameNow();
			}
			if (ImGui::Button(Localization::T("APPLY_CUSTOM_NAME")))
			{
				Cheats::ApplyCustomPlayerNameNow();
			}
			ImGui::SameLine();
			if (ImGui::Button(Localization::T("RESTORE_ORIGINAL_NAME")))
			{
				Cheats::RestoreOriginalPlayerName();
			}
			const std::string CachedPlayerName = Cheats::GetCachedPlayerName();
			if (!CachedPlayerName.empty())
			{
				ImGui::Text(Localization::T("CURRENT_INGAME_ID_S"), CachedPlayerName.c_str());
			}

			ImGui::Separator();
			ImGui::Checkbox(Localization::T("CUSTOM_ARMOUR_SLOTS"), &CVars.CustomArmourSlots);
			AddDefaultTooltip(Localization::T("CUSTOM_ARMOUR_SLOTS_TOOLTIP"));
			ImGui::SliderInt(Localization::T("ARMOUR_SLOTS_COUNT"), &CVars.ArmourSlots, 1, 50);

			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem(Localization::T("WEAPON")))
		{
			if (ImGui::Checkbox(Localization::T("INFINITE_AMMO"), &CVars.InfAmmo))
				Cheats::ToggleInfAmmo();
			HostOnlyTooltip();

			ImGui::Checkbox(Localization::T("AUTO_RELOAD"), &CVars.AutoReload);
			AddDefaultTooltip(Localization::T("AUTO_RELOAD_TOOLTIP"));

			if (ImGui::Button(Localization::T("REMOVE_RECOIL")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::RemoveRecoil(); });

			if (ImGui::Button(Localization::T("REMOVE_SPREAD")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::RemoveSpread(); });

			if (ImGui::Button(Localization::T("ADD_FULLAUTO")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::AddAutoFire(); });

			if (ImGui::Button(Localization::T("ADD_PENETRATION")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::PenetrateWalls(); });

			if (ImGui::Button(Localization::T("INSTAKILL")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::InstaKill(); });

			if (ImGui::Button(Localization::T("INCREASE_FIRERATE")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::SetFireRate(0.001f); });

			ImGui::Checkbox(Localization::T("SHOOT_FROM_RETICLE"), &CVars.ShootFromReticle);

			if (ImGui::Button(Localization::T("ADD_MAGAZINE")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::AddMag(); });

			if (ImGui::Button(Localization::T("REFILL_LOADOUT")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::RefillLoadout(); });
			AddDefaultTooltip(Localization::T("REFILL_LOADOUT_TOOLTIP"));

			ImGui::Checkbox(Localization::T("TRIGGERBOT"), &CVars.TriggerBot);

			if (ImGui::Checkbox(Localization::T("NON_LETHAL_BULLETS"), &CVars.NonLethalBullets) && CVars.NonLethalBullets)
				CVars.KindGun = false;
			AddDefaultTooltip(Localization::T("NON_LETHAL_BULLETS_TOOLTIP"));

			if (ImGui::Checkbox(Localization::T("KIND_GUN"), &CVars.KindGun) && CVars.KindGun)
				CVars.NonLethalBullets = false;
			AddDefaultTooltip(Localization::T("KIND_GUN_TOOLTIP"));

			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem(Localization::T("WORLD")))
		{
			if (ImGui::Button(Localization::T("KILL_ALL_SUSPECTS")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::KillAll(ETeam::TEAM_SUSPECT); });

			ImGui::SameLine();

			if (ImGui::Button(Localization::T("SURRENDER_ALL_SUSPECTS")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::SurrenderAll(ETeam::TEAM_SUSPECT); });

			ImGui::SameLine();

			if (ImGui::Button(Localization::T("ARREST_ALL_SUSPECTS")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::ArrestAll(ETeam::TEAM_SUSPECT); });

			if (ImGui::Button(Localization::T("KILL_ALL_CIVILIANS")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::KillAll(ETeam::TEAM_CIVILIAN); });

			ImGui::SameLine();

			if (ImGui::Button(Localization::T("SURRENDER_ALL_CIVILIANS")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::SurrenderAll(ETeam::TEAM_CIVILIAN); });

			ImGui::SameLine();

			if (ImGui::Button(Localization::T("ARREST_ALL_CIVILIANS")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::ArrestAll(ETeam::TEAM_CIVILIAN); });

			if (ImGui::Button(Localization::T("ARREST_VIP")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::ArrestVIP(); });
			AddDefaultTooltip(Localization::T("ARREST_VIP_TOOLTIP"));

			if (ImGui::Button(Localization::T("COLLECT_ALL_EVIDENCE")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::GetAllEvidence(); });
			AddDefaultTooltip(Localization::T("COLLECT_ALL_EVIDENCE_TOOLTIP"));

			if (ImGui::Button(Localization::T("REPORT_ALL_TO_TOC")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::ReportAllToTOC(); });
			AddDefaultTooltip(Localization::T("REPORT_ALL_TO_TOC_TOOLTIP"));

			if (ImGui::Button(Localization::T("FORCE_ALL_READY")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::ForceAllReady(); });
			AddDefaultTooltip(Localization::T("FORCE_ALL_READY_TOOLTIP"));

			if (ImGui::Button(Localization::T("AUTO_WIN")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::AutoWin(); });

			if (ImGui::Button(Localization::T("UNLOCK_ALL_DOORS")))
				Cheats::EnqueueGameThreadAction([]() { Cheats::UnlockDoors(); });

			ImGui::Checkbox(Localization::T("BULLET_TIME"), &CVars.BulletTime);

			ImGui::Checkbox(Localization::T("FORCE_OFFICIAL_SCORE"), &CVars.ForceOfficialScore);
			AddDefaultTooltip(Localization::T("FORCE_OFFICIAL_SCORE_TOOLTIP"));

			ImGui::Checkbox(Localization::T("FULL_SCORE_ON_KILL"), &CVars.FullScoreOnKill);
			AddDefaultTooltip(Localization::T("FULL_SCORE_ON_KILL_TOOLTIP"));

			ImGui::Checkbox(Localization::T("LOBBY_WEAPONS"), &CVars.LobbyWeapons);
			AddDefaultTooltip(Localization::T("LOBBY_WEAPONS_TOOLTIP"));

			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem(Localization::T("TAB_NETWORK")))
		{
			if (ImGui::Checkbox(Localization::T("NETWORK_STABILIZER"), &CVars.NetworkStabilizer) && MiscSettings.ShouldAutoSave)
				ConfigManager::SaveSettings();
			AddDefaultTooltip(Localization::T("NETWORK_STABILIZER_TOOLTIP"));

			if (ImGui::Button(Localization::T("NET_PRESET_GLOBAL")))
			{
				NetworkSettings.ConnectionTimeout = 180.0f;
				NetworkSettings.InitialConnectTimeout = 180.0f;
				NetworkSettings.KeepAliveTime = 0.25f;
				NetworkSettings.MaxClientRate = 150000;
				NetworkSettings.HighPingSmoothing = true;
				NetworkSettings.DisableLocalTimeouts = false;
			}
			ImGui::SameLine();
			if (ImGui::Button(Localization::T("NET_PRESET_EXTREME")))
			{
				NetworkSettings.ConnectionTimeout = 300.0f;
				NetworkSettings.InitialConnectTimeout = 300.0f;
				NetworkSettings.KeepAliveTime = 0.15f;
				NetworkSettings.MaxClientRate = 200000;
				NetworkSettings.HighPingSmoothing = true;
				NetworkSettings.DisableLocalTimeouts = true;
			}

			ImGui::Separator();

			ImGui::SliderFloat(Localization::T("NET_CONNECTION_TIMEOUT"), &NetworkSettings.ConnectionTimeout, 30.0f, 600.0f, "%.0f s");
			ImGui::SliderFloat(Localization::T("NET_INITIAL_CONNECT_TIMEOUT"), &NetworkSettings.InitialConnectTimeout, 30.0f, 600.0f, "%.0f s");
			ImGui::SliderFloat(Localization::T("NET_KEEPALIVE_INTERVAL"), &NetworkSettings.KeepAliveTime, 0.10f, 2.00f, "%.2f s");

			float MaxRateKB = NetworkSettings.MaxClientRate / 1000.0f;
			if (ImGui::SliderFloat(Localization::T("NET_MAX_CLIENT_RATE"), &MaxRateKB, 25.0f, 500.0f, "%.0f KB/s"))
			{
				NetworkSettings.MaxClientRate = static_cast<int>(MaxRateKB * 1000.0f + 0.5f);
			}

			ImGui::Checkbox(Localization::T("NET_HIGH_PING_SMOOTHING"), &NetworkSettings.HighPingSmoothing);
			AddDefaultTooltip(Localization::T("NET_HIGH_PING_SMOOTHING_TOOLTIP"));

			ImGui::Checkbox(Localization::T("NET_DISABLE_LOCAL_TIMEOUTS"), &NetworkSettings.DisableLocalTimeouts);
			AddDefaultTooltip(Localization::T("NET_DISABLE_LOCAL_TIMEOUTS_TOOLTIP"));

			ImGui::Checkbox(Localization::T("NET_HOST_SHIELD"), &NetworkSettings.HostDisconnectShield);
			AddDefaultTooltip(Localization::T("NET_HOST_SHIELD_TOOLTIP"));

			ImGui::Checkbox(Localization::T("NET_ENABLE_HOST_GEOIP"), &NetworkSettings.EnableHostGeoIp);
			AddDefaultTooltip(Localization::T("NET_ENABLE_HOST_GEOIP_TOOLTIP"));

			ImGui::Checkbox(Localization::T("NET_SHOW_HUD"), &NetworkSettings.ShowNetworkHUD);
			if (NetworkSettings.ShowNetworkHUD)
			{
				ImGui::Checkbox(Localization::T("NET_HUD_SHOW_PLAYERS"), &NetworkSettings.ShowHudPlayers);
				ImGui::DragFloat2(Localization::T("NET_HUD_POSITION"), (float*)&NetworkSettings.HudPosition, 2.0f, 0.0f, 3840.0f, "%.0f");
				ImGui::SameLine();
				if (ImGui::Button(Localization::T("NET_HUD_RESET_POS")))
					NetworkSettings.HudPosition = ImVec2(20.0f, 20.0f);
			}

			const NetworkTelemetrySnapshot Snap = Cheats::GetNetworkTelemetrySnapshot();

			ImGui::SeparatorText(Localization::T("NET_EOS_P2P_SECTION"));
			if (!Snap.bEosP2PAvailable)
			{
				ImGui::TextColored(ImVec4(0.75f, 0.75f, 0.75f, 1.0f), "%s: %s",
					Localization::T("NET_EOS_STATUS"),
					Localization::T("NET_EOS_WAITING"));
			}
			else
			{
				const char* NatText = Localization::T("NET_EOS_NAT_UNKNOWN");
				ImVec4 NatColor = ImVec4(0.75f, 0.75f, 0.75f, 1.0f);
				if (Snap.EosNatType == 1) { NatText = Localization::T("NET_EOS_NAT_OPEN"); NatColor = ImVec4(0.3f, 1.0f, 0.45f, 1.0f); }
				else if (Snap.EosNatType == 2) { NatText = Localization::T("NET_EOS_NAT_MODERATE"); NatColor = ImVec4(1.0f, 0.85f, 0.2f, 1.0f); }
				else if (Snap.EosNatType == 3) { NatText = Localization::T("NET_EOS_NAT_STRICT"); NatColor = ImVec4(1.0f, 0.35f, 0.35f, 1.0f); }

				ImGui::Text("%s: %s | %s:",
					Localization::T("NET_EOS_STATUS"), Localization::T("NET_EOS_READY"),
					Localization::T("NET_EOS_NAT_TYPE"));
				ImGui::SameLine();
				ImGui::TextColored(NatColor, "%s", NatText);
				ImGui::SameLine();
				if (ImGui::SmallButton(Localization::T("NET_EOS_REFRESH_NAT")))
					Cheats::RefreshEosNatType();

				const char* ConnText = Localization::T("NET_EOS_LINK_IDLE");
				ImVec4 ConnColor = ImVec4(0.75f, 0.75f, 0.75f, 1.0f);
				if (Snap.EosConnectionType == 1) { ConnText = Localization::T("NET_EOS_LINK_DIRECT"); ConnColor = ImVec4(0.3f, 1.0f, 0.45f, 1.0f); }
				else if (Snap.EosConnectionType == 2) { ConnText = Localization::T("NET_EOS_LINK_RELAY"); ConnColor = ImVec4(1.0f, 0.65f, 0.2f, 1.0f); }

				ImGui::Text("%s:", Localization::T("NET_EOS_LINK_TYPE"));
				ImGui::SameLine();
				ImGui::TextColored(ConnColor, "%s", ConnText);
				if (Snap.EosDirectUpgrades > 0)
				{
					ImGui::SameLine();
					ImGui::Text("(%s: %d)", Localization::T("NET_EOS_UPGRADES"), Snap.EosDirectUpgrades);
				}

				if (Snap.EosQueueInMaxBytes > 0 || Snap.EosQueueOutMaxBytes > 0)
				{
					ImGui::Text("%s: %.1f / %.1f MB",
						Localization::T("NET_EOS_QUEUE_INFO"),
						Snap.EosQueueInMaxBytes / (1024.0 * 1024.0),
						Snap.EosQueueOutMaxBytes / (1024.0 * 1024.0));
				}
			}

			const char* EosRelayLabels[3] = {
				Localization::T("NET_EOS_RC_NO_RELAYS"),
				Localization::T("NET_EOS_RC_ALLOW_RELAYS"),
				Localization::T("NET_EOS_RC_FORCE_RELAYS")
			};
			if (NetworkSettings.EosRelayControl < 0 || NetworkSettings.EosRelayControl > 2)
				NetworkSettings.EosRelayControl = 1;
			if (ImGui::Combo(Localization::T("NET_EOS_RELAY_CONTROL"), &NetworkSettings.EosRelayControl, EosRelayLabels, 3))
			{
				if (MiscSettings.ShouldAutoSave)
					ConfigManager::SaveSettings();
			}
			AddDefaultTooltip(Localization::T("NET_EOS_RELAY_CONTROL_TOOLTIP"));

			if (ImGui::Checkbox(Localization::T("NET_EOS_ENLARGE_QUEUE"), &NetworkSettings.EosEnlargePacketQueue) && MiscSettings.ShouldAutoSave)
				ConfigManager::SaveSettings();
			AddDefaultTooltip(Localization::T("NET_EOS_ENLARGE_QUEUE_TOOLTIP"));

			if (ImGui::CollapsingHeader(Localization::T("NET_STEAM_P2P_SECTION")))
			{
				ImGui::Checkbox(Localization::T("NET_STEAM_FORCE_ICE"), &NetworkSettings.SteamForceIceP2P);
				AddDefaultTooltip(Localization::T("NET_STEAM_FORCE_ICE_TOOLTIP"));

				ImGui::Checkbox(Localization::T("NET_STEAM_AUTO_BEST_RELAY"), &NetworkSettings.SteamAutoBestRelay);
				AddDefaultTooltip(Localization::T("NET_STEAM_AUTO_BEST_RELAY_TOOLTIP"));

				const char* CurrentClusterPreview = TextVars.SteamRelayCluster.empty()
					? Localization::T("NET_STEAM_AUTO_CLUSTER")
					: TextVars.SteamRelayCluster.c_str();
				if (ImGui::BeginCombo(Localization::T("NET_STEAM_RELAY_CLUSTER"), CurrentClusterPreview))
				{
					const bool bIsAuto = TextVars.SteamRelayCluster.empty();
					if (ImGui::Selectable(Localization::T("NET_STEAM_AUTO_CLUSTER"), bIsAuto))
					{
						TextVars.SteamRelayCluster.clear();
					}
					if (bIsAuto)
						ImGui::SetItemDefaultFocus();

					for (const auto& Pop : Snap.TopSteamPops)
					{
						char ItemLabel[64] = {};
						snprintf(ItemLabel, sizeof(ItemLabel), "%s (%d ms)", Pop.Code.c_str(), Pop.PingMs);
						const bool bSelected = (TextVars.SteamRelayCluster == Pop.Code);
						if (ImGui::Selectable(ItemLabel, bSelected))
						{
							TextVars.SteamRelayCluster = Pop.Code;
							NetworkSettings.SteamAutoBestRelay = false;
						}
						if (bSelected)
							ImGui::SetItemDefaultFocus();
					}
					ImGui::EndCombo();
				}

				if (ImGui::Button(Localization::T("NET_STEAM_REFRESH_POPS")))
					Cheats::RefreshSteamPopPings();
				ImGui::SameLine();
				if (ImGui::Button(Localization::T("NET_STEAM_RESET_AUTO")))
				{
					TextVars.SteamRelayCluster.clear();
					NetworkSettings.SteamAutoBestRelay = false;
				}

				if (!Snap.bSteamUtilsAvailable)
				{
					ImGui::TextColored(ImVec4(0.75f, 0.75f, 0.75f, 1.0f), "%s: %s",
						Localization::T("NET_STEAM_SDR_STATUS"),
						Localization::T("NET_STEAM_UNAVAILABLE"));
				}
				else
				{
					const char* SdrStatusText = (Snap.SteamRelayStatus >= 100)
						? Localization::T("NET_STEAM_READY")
						: Localization::T("NET_STEAM_PROBING");
					const char* ActiveClusterText = Snap.ActiveSteamRelayCluster.empty()
						? Localization::T("NET_STEAM_AUTO_CLUSTER")
						: Snap.ActiveSteamRelayCluster.c_str();
					ImGui::Text("%s: %s | %s: %s",
						Localization::T("NET_STEAM_SDR_STATUS"), SdrStatusText,
						Localization::T("NET_STEAM_ACTIVE_CLUSTER"), ActiveClusterText);

					const size_t ShowCount = (Snap.TopSteamPops.size() < 6) ? Snap.TopSteamPops.size() : 6;
					if (ShowCount > 0)
					{
						ImGui::TextUnformatted(Localization::T("NET_STEAM_TOP_POPS"));
						for (size_t i = 0; i < ShowCount; ++i)
						{
							if (i > 0)
								ImGui::SameLine();
							const auto& Pop = Snap.TopSteamPops[i];
							char BtnLabel[48] = {};
							snprintf(BtnLabel, sizeof(BtnLabel), "%s %dms", Pop.Code.c_str(), Pop.PingMs);
							ImVec4 BtnColor = ImVec4(0.2f, 0.65f, 0.3f, 0.85f);
							if (Pop.PingMs >= 150)
								BtnColor = ImVec4(0.75f, 0.25f, 0.25f, 0.85f);
							else if (Pop.PingMs >= 80)
								BtnColor = ImVec4(0.75f, 0.6f, 0.15f, 0.85f);

							ImGui::PushStyleColor(ImGuiCol_Button, BtnColor);
							if (ImGui::SmallButton(BtnLabel))
							{
								TextVars.SteamRelayCluster = Pop.Code;
								NetworkSettings.SteamAutoBestRelay = false;
							}
							ImGui::PopStyleColor();
						}
					}
				}
			}

			ImGui::SeparatorText(Localization::T("NET_DIAGNOSTICS"));
			if (!Snap.bHasNetDriver)
			{
				ImGui::TextColored(ImVec4(0.75f, 0.75f, 0.75f, 1.0f), "%s", Localization::T("NET_STATUS_OFFLINE"));
			}
			else
			{
				const char* RoleText = Snap.bIsClient ? Localization::T("NET_ROLE_CLIENT") :
					(Snap.bIsHost ? Localization::T("NET_ROLE_HOST") : Localization::T("NET_ROLE_UNKNOWN"));

				ImGui::Text("%s: %s", Localization::T("NET_DRIVER"), Snap.DriverClassName.c_str());
				if (Snap.bIsHost)
					ImGui::Text("%s: %s (%d)", Localization::T("NET_ROLE"), RoleText, Snap.ClientCount);
				else
					ImGui::Text("%s: %s", Localization::T("NET_ROLE"), RoleText);

				ImVec4 PingColor = ImVec4(0.3f, 1.0f, 0.3f, 1.0f);
				if (Snap.PingMs >= 200.0f)
					PingColor = ImVec4(1.0f, 0.3f, 0.3f, 1.0f);
				else if (Snap.PingMs >= 100.0f)
					PingColor = ImVec4(1.0f, 0.85f, 0.2f, 1.0f);
				ImGui::TextColored(PingColor, "%s: %.0f ms", Localization::T("NET_PING"), Snap.PingMs);

				ImGui::Text("%s: %d%% (%d) / %d%% (%d)",
					Localization::T("NET_PACKET_LOSS"),
					Snap.InLossPct, Snap.InLostPackets,
					Snap.OutLossPct, Snap.OutLostPackets);

				ImGui::Text("%s: %.1f KB/s", Localization::T("NET_SPEED"), Snap.CurrentNetSpeed / 1000.0f);
				ImGui::Text("%s: %.0f s / %.0f s | %s: %.2f s",
					Localization::T("NET_ACTIVE_TIMEOUTS"),
					Snap.ActiveConnectionTimeout,
					Snap.ActiveInitialConnectTimeout,
					Localization::T("NET_ACTIVE_KEEPALIVE"),
					Snap.ActiveKeepAliveTime);

				if (Snap.bStabilizerApplied)
					ImGui::TextColored(ImVec4(0.25f, 1.0f, 0.55f, 1.0f), "%s (%d)", Localization::T("NET_BADGE_ACTIVE"), Snap.PatchedDrivers);
				else
					ImGui::TextColored(ImVec4(0.75f, 0.75f, 0.75f, 1.0f), "%s", Localization::T("NET_BADGE_STANDBY"));

				if (Snap.HostShieldBlockedCount > 0)
				{
					ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.2f, 1.0f), "%s: %d (%s)",
						Localization::T("NET_HOST_SHIELD_BLOCKED"),
						Snap.HostShieldBlockedCount,
						Snap.LastShieldedEvent.c_str());
				}

				if (Snap.bIsClient)
				{
					if (!Snap.EosHostRegion.empty())
					{
						ImGui::Text("%s: %s", Localization::T("NET_EOS_REGION"), Snap.EosHostRegion.c_str());
					}

					if (NetworkSettings.EnableHostGeoIp)
					{
						if (!Snap.HostIp.empty())
						{
							if (!Snap.HostCountry.empty())
							{
								const bool bIsRelay = (Snap.EosConnectionType == 2) || (Snap.EosConnectionType == 0 && Snap.bHostIpLikelyRelay);
								const char* LinkType = bIsRelay
									? Localization::T("NET_LINK_RELAY")
									: Localization::T("NET_LINK_DIRECT");
								if (!Snap.HostCity.empty())
									ImGui::Text("%s: %s / %s (%s) %s", Localization::T("NET_HOST_LOCATION"), Snap.HostCountry.c_str(), Snap.HostCity.c_str(), Snap.HostCountryCode.c_str(), LinkType);
								else
									ImGui::Text("%s: %s (%s) %s", Localization::T("NET_HOST_LOCATION"), Snap.HostCountry.c_str(), Snap.HostCountryCode.c_str(), LinkType);

								if (!Snap.HostIsp.empty())
									ImGui::Text("%s: %s", Localization::T("NET_HOST_ISP"), Snap.HostIsp.c_str());
								ImGui::Text("%s: %s:%u", Localization::T("NET_HOST_IP"), Snap.HostIp.c_str(), static_cast<unsigned>(Snap.HostPort));
							}
							else if (Snap.bHostGeoPending)
							{
								ImGui::Text("%s: %s:%u (%s)", Localization::T("NET_HOST_LOCATION"), Snap.HostIp.c_str(), static_cast<unsigned>(Snap.HostPort), Localization::T("NET_GEO_PENDING"));
							}
							else
							{
								ImGui::Text("%s: %s:%u", Localization::T("NET_HOST_IP"), Snap.HostIp.c_str(), static_cast<unsigned>(Snap.HostPort));
							}
						}
						else
						{
							ImGui::TextColored(ImVec4(0.75f, 0.75f, 0.75f, 1.0f), "%s: %s", Localization::T("NET_HOST_LOCATION"), Localization::T("NET_GEO_WAITING_PEER"));
						}
					}

					const ImVec4 SilenceColor = (Snap.HostSilenceSeconds >= 8.0f) ? ImVec4(1.0f, 0.25f, 0.25f, 1.0f) :
						(Snap.HostSilenceSeconds >= 2.0f ? ImVec4(1.0f, 0.85f, 0.2f, 1.0f) : ImVec4(0.6f, 0.9f, 0.6f, 1.0f));
					ImGui::TextColored(SilenceColor, "%s: %.1f s", Localization::T("NET_HOST_SILENCE"), Snap.HostSilenceSeconds);
				}
			}

			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem(Localization::T("MISC")))
		{
			if (ImGui::Button(Localization::T("SAVE_SETTINGS")))
				ConfigManager::SaveSettings();
			ImGui::SameLine();

			if (ImGui::Button(Localization::T("LOAD_SETTINGS")))
				ConfigManager::LoadSettings();
			AddDefaultTooltip(Localization::T("THIS_ONLY_SAVES_LOADS_CONFIGURATION_NOT_WHICH_FEATURES_ARE_ENABLED"));

			ImGui::Checkbox(Localization::T("DEBUG"), &CVars.Debug);
			AddDefaultTooltip(Localization::T("ENABLE_DEBUG_OPTIONS_USED_FOR_DEVELOPMENT_AND_BUG_FINDING_PROBABLY_USELESS_FOR_YOU"));

			ImGui::InputText(Localization::T("DEBUG_FUNC_CONTAINS"), &TextVars.DebugFunctionNameMustInclude);
			ImGui::InputText(Localization::T("DEBUG_OBJ_CONTAINS"), &TextVars.DebugFunctionObjectMustInclude);

			if (CVars.Debug)
				if (ImGui::Button(Localization::T("PRINT_ACTORS")))
					Utils::PrintActors(nullptr);

			ImGui::EndTabItem();
		}

		if (ImGui::BeginTabItem(Localization::T("CONFIG")))
		{
			if (ImGui::TreeNode(Localization::T("AIMBOT_SETTINGS")))
			{
				ImGui::SliderFloat(Localization::T("AIMBOT_FOV"), &AimbotSettings.MaxFOV, 0.01f, 180.0f, "%.1f");

				ImGui::Checkbox(Localization::T("REQUIRE_LOS"), &AimbotSettings.LOS);
				AddDefaultTooltip(Localization::T("TARGET_MUST_BE_VISIBLE_REQUIRES_LINE_OF_SIGHT_CHECK"));

				ImGui::Checkbox(Localization::T("TARGET_CIVILIANS"), &AimbotSettings.TargetCivilians);

				ImGui::Checkbox(Localization::T("TARGET_DEAD"), &AimbotSettings.TargetDead);

				ImGui::Checkbox(Localization::T("TARGET_ARRESTED"), &AimbotSettings.TargetArrested);

				ImGui::Checkbox(Localization::T("TARGET_ALL"), &AimbotSettings.TargetAll);

				ImGui::SliderFloat(Localization::T("MAX_DISTANCE"), &AimbotSettings.MaxDistance, 0.0f, 300.0f, "%.1f");

				ImGui::SliderFloat(Localization::T("MIN_DISTANCE"), &AimbotSettings.MinDistance, 0.0f, 100.0f, "%.1f");

				ImGui::Checkbox(Localization::T("SMOOTH_AIM"), &AimbotSettings.Smooth);

				ImGui::SliderFloat(Localization::T("SMOOTHING"), &AimbotSettings.SmoothingVector, 1.0f, 20.0f, "%.2f");

				ImGui::Checkbox(Localization::T("DRAW_ARROW"), &AimbotSettings.DrawArrow);

				ImGui::Checkbox(Localization::T("DRAW_FOV"), &AimbotSettings.DrawFOV);

				if (ImGui::BeginCombo(Localization::T("TARGET_BONE"), GetBoneDisplayName(TextVars.AimbotBone)))
				{
					for (int i = 0; i < IM_ARRAYSIZE(BoneOptions); i++)
					{
						bool is_selected = (TextVars.AimbotBone == BoneOptions[i].second);
						if (ImGui::Selectable(Localization::T(BoneOptions[i].first), is_selected))
						{
							TextVars.AimbotBone = BoneOptions[i].second;
						}
						if (is_selected)
							ImGui::SetItemDefaultFocus(); // make the selected item visible
					}
					ImGui::EndCombo();
				}

				ImGui::Checkbox(Localization::T("REQUIRE_KEY_HELD"), &AimbotSettings.RequireKeyHeld);

				RenderKeybindField(Localization::T("AIMBOT_KEY"), AimbotSettings.AimbotKey, false, Localization::T("AIMBOT_ONLY_ACTIVATES_WHILE_HOLDING_THIS_KEY"));

				ImGui::Checkbox(Localization::T("EXCLUDE_TARGET_SUSPECTS"), &AimbotSettings.ExcludeTargetSuspects);
				AddDefaultTooltip(Localization::T("REGULAR_AIMBOT_WILL_NOT_TARGET_MISSION_CRITICAL_SUSPECTS_THAT_SHOULD_BE_ARRESTED"));

				ImGui::TreePop();
			}

			if (ImGui::TreeNode(Localization::T("SILENT_AIM_SETTINGS")))
			{
				ImGui::Checkbox(Localization::T("TARGET_CIVILIANS"), &SilentAimSettings.TargetCivilians);

				ImGui::Checkbox(Localization::T("TARGET_ALL"), &SilentAimSettings.TargetAll);

				ImGui::Checkbox(Localization::T("TARGET_DEAD"), &SilentAimSettings.TargetDead);

				ImGui::Checkbox(Localization::T("TARGET_SURRENDERED"), &SilentAimSettings.TargetSurrendered);

				ImGui::Checkbox(Localization::T("TARGET_ARRESTED"), &SilentAimSettings.TargetArrested);

				ImGui::SliderFloat(Localization::T("SILENT_AIM_FOV"), &SilentAimSettings.MaxFOV, 0, 180.0f, "%.1f");

				ImGui::Checkbox(Localization::T("DRAW_FOV"), &SilentAimSettings.DrawFOV);

				ImGui::SliderFloat(Localization::T("FOV_THICKNESS"), &SilentAimSettings.FOVThickness, 0.1f, 10.0f, "%.2f");

				ImGui::Checkbox(Localization::T("DRAW_ARROW"), &SilentAimSettings.DrawArrow);

				ImGui::SliderFloat(Localization::T("ARROW_THICKNESS"), &SilentAimSettings.ArrowThickness, 0.1f, 10.0f, "%.2f");

				ImGui::Checkbox(Localization::T("REQUIRE_LOS"), &SilentAimSettings.RequiresLOS);

				ImGui::SliderFloat(Localization::T("HIT_CHANCE"), &SilentAimSettings.HitChance, 0.0f, 100, "%.1f");

				if (ImGui::BeginCombo(Localization::T("TARGET_BONE"), GetBoneDisplayName(TextVars.SilentAimBone)))
				{
					for (int i = 0; i < IM_ARRAYSIZE(BoneOptions); i++)
					{
						bool is_selected = (TextVars.SilentAimBone == BoneOptions[i].second);
						if (ImGui::Selectable(Localization::T(BoneOptions[i].first), is_selected))
						{
							TextVars.SilentAimBone = BoneOptions[i].second;
						}
						if (is_selected)
							ImGui::SetItemDefaultFocus(); // make the selected item visible
					}
					ImGui::EndCombo();
				}
				ImGui::Checkbox(Localization::T("MAGIC_BULLET"), &SilentAimSettings.MagicBullet);
				AddDefaultTooltip(Localization::T("BULLETS_SPAWN_DIRECTLY_ON_TARGETS_RECOMMENDED_FOR_HOST_ONLY_MAY_BE_UNSTABLE_OR_NON_FUNCTIONAL_FOR_CLIENTS"));
				HostOnlyTooltip();

				ImGui::Checkbox(Localization::T("EXCLUDE_TARGET_SUSPECTS"), &SilentAimSettings.ExcludeTargetSuspects);
				AddDefaultTooltip(Localization::T("SILENT_AIM_WILL_NOT_TARGET_MISSION_CRITICAL_SUSPECTS_THAT_SHOULD_BE_ARRESTED"));

				ImGui::TreePop();
			}

			if (ImGui::TreeNode(Localization::T("ESP_SETTINGS")))
			{
				ImGui::Checkbox(Localization::T("SHOW_TEAM"), &ESPSettings.ShowTeam);

				ImGui::Checkbox(Localization::T("SHOW_BOX"), &ESPSettings.ShowBox);

				ImGui::Checkbox(Localization::T("SHOW_TRAPS"), &ESPSettings.ShowTraps);

				ImGui::Checkbox(Localization::T("SHOW_DROPPED_WEAPONS"), &ESPSettings.ShowDroppedWeapons);

				ImGui::Checkbox(Localization::T("SHOW_DISTANCE"), &ESPSettings.ShowEnemyDistance);

				ImGui::Checkbox(Localization::T("SHOW_NAME"), &ESPSettings.ShowEnemyName);

				ImGui::Checkbox(Localization::T("SHOW_BONES"), &ESPSettings.Bones);

				ImGui::Checkbox(Localization::T("BULLET_TRACERS"), &ESPSettings.BulletTracers);
				
				ImGui::Checkbox(Localization::T("RAINBOW_TRACERS"), &ESPSettings.TracerRainbow);

				ImGui::SliderFloat(Localization::T("TRACER_DURATION"), &ESPSettings.TracerDuration, 0.5f, 10.0f, "%.1f");

				ImGui::ColorEdit4(Localization::T("TRACER_COLOR"), (float*)&ESPSettings.TracerColor);

				ImGui::ColorEdit4(Localization::T("SUSPECT_COLOR"), (float*)&ESPSettings.SuspectColor, ImGuiColorEditFlags_NoInputs);

				ImGui::ColorEdit4(Localization::T("CIVILIAN_COLOR"), (float*)&ESPSettings.CivilianColor, ImGuiColorEditFlags_NoInputs);

				ImGui::ColorEdit4(Localization::T("DEAD_COLOR"), (float*)&ESPSettings.DeadColor, ImGuiColorEditFlags_NoInputs);

				ImGui::ColorEdit4(Localization::T("DOWNED_UNSECURED_COLOR"), (float*)&ESPSettings.DownedUnsecuredColor, ImGuiColorEditFlags_NoInputs);

				ImGui::ColorEdit4(Localization::T("TEAM_COLOR"), (float*)&ESPSettings.TeamColor, ImGuiColorEditFlags_NoInputs);

				ImGui::ColorEdit4(Localization::T("ARRESTED_COLOR"), (float*)&ESPSettings.ArrestColor, ImGuiColorEditFlags_NoInputs);

				ImGui::ColorEdit4(Localization::T("SURRENDERED_COLOR"), (float*)&ESPSettings.SurrenderedColor, ImGuiColorEditFlags_NoInputs);

				ImGui::ColorEdit4(Localization::T("DROPPED_WEAPON_COLOR"), (float*)&ESPSettings.DroppedWeaponColor, ImGuiColorEditFlags_NoInputs);

				ImGui::ColorEdit4(Localization::T("TARGET_SUSPECT_COLOR"), (float*)&ESPSettings.TargetSuspectColor, ImGuiColorEditFlags_NoInputs);

				ImGui::ColorEdit4(Localization::T("ACTIVE_OBJECTIVE_COLOR"), (float*)&ESPSettings.ObjectiveActiveColor, ImGuiColorEditFlags_NoInputs);

				ImGui::ColorEdit4(Localization::T("COMPLETED_OBJECTIVE_COLOR"), (float*)&ESPSettings.ObjectiveCompletedColor, ImGuiColorEditFlags_NoInputs);

				ImGui::Checkbox(Localization::T("ONLY_SHOW_VISIBLE_LOS"), &ESPSettings.LOS);

				if (ImGui::SliderFloat(Localization::T("BONE_OPACITY"), &ESPSettings.BoneOpacity, 0.0f, 1.0f, "%.2f"))
				{
					ESPSettings.SuspectColor.w = ESPSettings.BoneOpacity;
					ESPSettings.CivilianColor.w = ESPSettings.BoneOpacity;
					ESPSettings.DeadColor.w = ESPSettings.BoneOpacity;
					ESPSettings.DownedUnsecuredColor.w = ESPSettings.BoneOpacity;
					ESPSettings.TeamColor.w = ESPSettings.BoneOpacity;
					ESPSettings.ArrestColor.w = ESPSettings.BoneOpacity;
					ESPSettings.SurrenderedColor.w = ESPSettings.BoneOpacity;
				}

				ImGui::Checkbox(Localization::T("SHOW_OBJECTIVES"), &ESPSettings.ShowObjectives);
				AddDefaultTooltip(Localization::T("OBJECTIVES_DO_NOT_SHOW_ACTUAL_PHYSICAL_LOCATIONS"));
				ImGui::TreePop();
			}

			if (ImGui::TreeNode(Localization::T("MISC_SETTINGS")))
			{
				ImGui::SeparatorText(Localization::T("RETICLE_SETTINGS"));

				ImGui::Checkbox(Localization::T("RETICLE"), &CVars.Reticle);

				ImGui::ColorEdit4(Localization::T("RETICLE_COLOR"), (float*)&MiscSettings.ReticleColor);

				ImGui::DragFloat2(Localization::T("RETICLE_POSITION"), (float*)&MiscSettings.ReticlePosition, 1, -100, 100);

				ImGui::SliderFloat(Localization::T("RETICLE_SIZE"), &MiscSettings.ReticleSize, 1, 15);

				ImGui::Checkbox(Localization::T("CROSS_RETICLE"), &MiscSettings.CrossReticle);

				ImGui::Checkbox(Localization::T("ONLY_SHOW_WHEN_THROWING"), &MiscSettings.ReticleWhenThrowing);

				ImGui::SeparatorText(Localization::T("TRIGGERBOT_SETTINGS"));

				ImGui::Checkbox(Localization::T("TARGET_CIVILIANS"), &MiscSettings.TriggerBotTargetsCivilians);

				ImGui::Checkbox(Localization::T("USE_SILENT_AIM"), &MiscSettings.TriggerBotUsesSilentAim);
				AddDefaultTooltip(Localization::T("ENSURES_HITS_ON_TARGETS"));

				ImGui::Checkbox(Localization::T("EXCLUDE_TARGET_SUSPECTS"), &MiscSettings.TriggerBotExcludeTargetSuspects);
				AddDefaultTooltip(Localization::T("TRIGGERBOT_WILL_NOT_SHOOT_MISSION_CRITICAL_SUSPECTS_THAT_SHOULD_BE_ARRESTED"));

				ImGui::SeparatorText(Localization::T("MISC"));

				ImGui::Checkbox(Localization::T("DRAW_ACTIVE_FEATURES"), &CVars.RenderOptions);

				ImGui::Checkbox(Localization::T("SHOW_PLAYER_LIST"), &CVars.ListPlayers);

				ImGui::Checkbox(Localization::T("AUTO_SAVE_SETTINGS"), &MiscSettings.ShouldAutoSave);
				ImGui::SameLine();
				ImGui::Checkbox(Localization::T("SAVE_ACTIVE_FEATURES_STATE"), &MiscSettings.ShouldSaveCVars);

				ImGui::SeparatorText(Localization::T("KEYBINDS"));

				RenderKeybindField(Localization::T("TRIGGERBOT_KEY"), TriggerBotKey, false, nullptr);
				RenderKeybindField(Localization::T("ESP_KEY"), ESPKey, false, nullptr);
				RenderKeybindField(Localization::T("REFILL_LOADOUT_KEY"), RefillLoadoutKey, true, nullptr);
				RenderKeybindField(Localization::T("AIM_KEY"), AimButton, false, nullptr);

				ImGui::TreePop();
			}


			ImGui::EndTabItem();
		}

		if (CVars.SecretFeatures)
		{
			if (ImGui::BeginTabItem(Localization::T("SECRET_FEATURES")))
			{
				ImGui::Text(Localization::T("THIS_OPTION_IS_FOR_DEVELOPMENT_ONLY"));
				ImGui::EndTabItem();
			}
		}

		ImGui::EndTabBar();
	}

	ImGui::End();
}
