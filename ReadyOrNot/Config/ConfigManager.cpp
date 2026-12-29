#include "pch.h"
#include "ConfigManager.h"
#include "GUI/Menu.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <fstream>
#include <iomanip>
#include <sstream>

extern bool SettingsLoaded;

namespace
{
	void ConfigAnchor() {}
	std::string g_LastSavedContent;

	void SanitizeFloat(float& Value, float Min, float Max, float Fallback)
	{
		if (!std::isfinite(Value)) { Value = Fallback; return; }
		if (Value < Min) Value = Min;
		if (Value > Max) Value = Max;
	}

	void SanitizeColor(ImVec4& Color)
	{
		SanitizeFloat(Color.x, 0.0f, 1.0f, 1.0f);
		SanitizeFloat(Color.y, 0.0f, 1.0f, 1.0f);
		SanitizeFloat(Color.z, 0.0f, 1.0f, 1.0f);
		SanitizeFloat(Color.w, 0.0f, 1.0f, 1.0f);
	}

	// Values can come from hand-edited files or from legacy binary blobs written by an older
	// struct layout, so every field is clamped before it reaches ImGui or the cheat logic.
	void SanitizeSettings()
	{
		auto SanitizeKey = [](ImGuiKey& Key, ImGuiKey Fallback)
		{
			const int Value = static_cast<int>(Key);
			if (Value < static_cast<int>(ImGuiKey_None) || Value >= static_cast<int>(ImGuiKey_NamedKey_END))
				Key = Fallback;
		};

		SanitizeKey(AimbotSettings.AimbotKey, ImGuiKey_MouseRight);
		SanitizeKey(GUI::TriggerBotKey, ImGuiKey_None);
		SanitizeKey(GUI::ESPKey, ImGuiKey_None);
		SanitizeKey(GUI::RefillLoadoutKey, ImGuiKey_None);
		SanitizeKey(GUI::AimButton, ImGuiKey_None);

		const int LanguageValue = static_cast<int>(MiscSettings.CurrentLanguage);
		if (LanguageValue < 0 || LanguageValue > 1)
			MiscSettings.CurrentLanguage = Language::English;

		SanitizeFloat(AimbotSettings.MaxFOV, 0.1f, 180.0f, 15.0f);
		SanitizeFloat(AimbotSettings.MaxDistance, 0.0f, 10000.0f, 100.0f);
		SanitizeFloat(AimbotSettings.MinDistance, 0.0f, 1000.0f, 2.0f);
		SanitizeFloat(AimbotSettings.SmoothingVector, 0.1f, 100.0f, 5.0f);
		SanitizeFloat(AimbotSettings.FOVThickness, 0.1f, 20.0f, 1.0f);
		SanitizeFloat(AimbotSettings.ArrowThickness, 0.1f, 20.0f, 2.0f);

		SanitizeFloat(SilentAimSettings.HitChance, 0.0f, 100.0f, 100.0f);
		SanitizeFloat(SilentAimSettings.MaxFOV, 0.1f, 180.0f, 15.0f);
		SanitizeFloat(SilentAimSettings.ArrowThickness, 0.1f, 20.0f, 2.0f);
		SanitizeFloat(SilentAimSettings.FOVThickness, 0.1f, 20.0f, 1.0f);

		SanitizeFloat(ESPSettings.BoneOpacity, 0.0f, 1.0f, 1.0f);
		SanitizeFloat(ESPSettings.TracerDuration, 0.1f, 30.0f, 2.0f);
		SanitizeColor(ESPSettings.SuspectColor);
		SanitizeColor(ESPSettings.CivilianColor);
		SanitizeColor(ESPSettings.DeadColor);
		SanitizeColor(ESPSettings.DownedUnsecuredColor);
		SanitizeColor(ESPSettings.TeamColor);
		SanitizeColor(ESPSettings.ArrestColor);
		SanitizeColor(ESPSettings.SurrenderedColor);
		SanitizeColor(ESPSettings.DroppedWeaponColor);
		SanitizeColor(ESPSettings.TargetSuspectColor);
		SanitizeColor(ESPSettings.ObjectiveActiveColor);
		SanitizeColor(ESPSettings.ObjectiveCompletedColor);
		SanitizeColor(ESPSettings.TracerColor);

		SanitizeFloat(MiscSettings.ReticleSize, 0.0f, 100.0f, 5.0f);
		SanitizeFloat(MiscSettings.ReticlePosition.x, -5000.0f, 5000.0f, 0.0f);
		SanitizeFloat(MiscSettings.ReticlePosition.y, -5000.0f, 5000.0f, 0.0f);
		SanitizeColor(MiscSettings.ReticleColor);

		SanitizeFloat(CVars.FOV, 1.0f, 180.0f, 120.0f);
		SanitizeFloat(CVars.Speed, 0.1f, 100.0f, 1.0f);
		SanitizeFloat(CVars.ThirdPersonDistance, 80.0f, 450.0f, 220.0f);
		SanitizeFloat(CVars.SpinBotSpeed, 90.0f, 2160.0f, 720.0f);
		if (CVars.ArmourSlots < 1) CVars.ArmourSlots = 1;
		if (CVars.ArmourSlots > 50) CVars.ArmourSlots = 50;
		if (CVars.KindGun && CVars.NonLethalBullets)
			CVars.NonLethalBullets = false;

		SanitizeFloat(NetworkSettings.ConnectionTimeout, 30.0f, 600.0f, 180.0f);
		SanitizeFloat(NetworkSettings.InitialConnectTimeout, 30.0f, 600.0f, 180.0f);
		SanitizeFloat(NetworkSettings.KeepAliveTime, 0.1f, 2.0f, 0.25f);
		if (NetworkSettings.MaxClientRate < 25000) NetworkSettings.MaxClientRate = 25000;
		if (NetworkSettings.MaxClientRate > 500000) NetworkSettings.MaxClientRate = 500000;

		SanitizeFloat(NetworkSettings.HudPosition.x, 0.0f, 7680.0f, 20.0f);
		SanitizeFloat(NetworkSettings.HudPosition.y, 0.0f, 4320.0f, 20.0f);
		if (NetworkSettings.EosRelayControl < 0 || NetworkSettings.EosRelayControl > 2)
			NetworkSettings.EosRelayControl = 1;

		std::string CleanCluster;
		CleanCluster.reserve(4);
		for (char c : TextVars.SteamRelayCluster)
		{
			const unsigned char uc = static_cast<unsigned char>(c);
			if (std::isalnum(uc))
			{
				CleanCluster.push_back(static_cast<char>(std::tolower(uc)));
				if (CleanCluster.size() >= 4)
					break;
			}
		}
		TextVars.SteamRelayCluster = std::move(CleanCluster);

		const size_t MaxBoneNameLength = 64;
		if (TextVars.AimbotBone.size() > MaxBoneNameLength) TextVars.AimbotBone = "Head";
		if (TextVars.SilentAimBone.size() > MaxBoneNameLength) TextVars.SilentAimBone = "Head";
		if (TextVars.AimbotBone.empty()) TextVars.AimbotBone = "Head";
		if (TextVars.SilentAimBone.empty()) TextVars.SilentAimBone = "Head";

		TextVars.CustomPlayerName.erase(
			std::remove_if(TextVars.CustomPlayerName.begin(), TextVars.CustomPlayerName.end(),
				[](char c) { return c == '\r' || c == '\n'; }),
			TextVars.CustomPlayerName.end());
		constexpr size_t MaxCustomNameBytes = 64;
		if (TextVars.CustomPlayerName.size() > MaxCustomNameBytes)
		{
			size_t End = MaxCustomNameBytes;
			while (End > 0 && (static_cast<unsigned char>(TextVars.CustomPlayerName[End]) & 0xC0) == 0x80)
				--End;
			TextVars.CustomPlayerName.resize(End);
		}
	}

	std::string ResolveConfigPath()
	{
		char Path[MAX_PATH] = {};
		HMODULE Self = nullptr;
		if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			reinterpret_cast<LPCSTR>(&ConfigAnchor), &Self) && Self &&
			GetModuleFileNameA(Self, Path, MAX_PATH))
		{
			char* Slash = strrchr(Path, '\\');
			if (Slash)
			{
				*(Slash + 1) = 0;
				std::string Dir(Path);
				// Share ReadyOrNot_Settings.ini across shadow-copy hot-reloads in <OutDir>\hotload\.
				const char* Suffix = "hotload\\";
				const size_t SuffixLen = 8;
				if (Dir.size() >= SuffixLen && _stricmp(Dir.c_str() + Dir.size() - SuffixLen, Suffix) == 0)
					Dir.resize(Dir.size() - SuffixLen);
				return Dir + "ReadyOrNot_Settings.ini";
			}
		}

		return "ReadyOrNot_Settings.ini";
	}

	std::string Trim(const std::string& Value)
	{
		const size_t First = Value.find_first_not_of(" \t\r\n");
		if (First == std::string::npos) return std::string();
		const size_t Last = Value.find_last_not_of(" \t\r\n");
		return Value.substr(First, Last - First + 1);
	}

std::string SerializeSettings()
{
	std::ostringstream Out;

	Out << "# Ready or Not Enhanced settings (text format, edit freely)\n";
	Out << "# reloaded on injection; unknown or missing keys fall back to defaults\n\n";

#define PUT_B(Section, Field, Value) Out << Section "." #Field "=" << ((Value) ? 1 : 0) << "\n"
#define PUT_I(Section, Field, Value) Out << Section "." #Field "=" << static_cast<long long>(Value) << "\n"
#define PUT_F(Section, Field, Value) Out << Section "." #Field "=" << std::fixed << std::setprecision(4) << static_cast<double>(Value) << "\n"
#define PUT_V2(Section, Field, Value) Out << Section "." #Field "=" << (Value).x << "," << (Value).y << "\n"
#define PUT_V4(Section, Field, Value) Out << Section "." #Field "=" << (Value).x << "," << (Value).y << "," << (Value).z << "," << (Value).w << "\n"
#define PUT_S(Section, Field, Value) Out << Section "." #Field "=" << (Value) << "\n"

	Out << "[esp]\n";
	PUT_B("esp", ShowTeam, ESPSettings.ShowTeam);
	PUT_B("esp", ShowBox, ESPSettings.ShowBox);
	PUT_B("esp", ShowTraps, ESPSettings.ShowTraps);
	PUT_B("esp", ShowDroppedWeapons, ESPSettings.ShowDroppedWeapons);
	PUT_B("esp", ShowObjectives, ESPSettings.ShowObjectives);
	PUT_B("esp", ShowEnemyDistance, ESPSettings.ShowEnemyDistance);
	PUT_B("esp", ShowEnemyName, ESPSettings.ShowEnemyName);
	PUT_B("esp", Bones, ESPSettings.Bones);
	PUT_F("esp", BoneOpacity, ESPSettings.BoneOpacity);
	PUT_V4("esp", SuspectColor, ESPSettings.SuspectColor);
	PUT_V4("esp", CivilianColor, ESPSettings.CivilianColor);
	PUT_V4("esp", DeadColor, ESPSettings.DeadColor);
	PUT_V4("esp", DownedUnsecuredColor, ESPSettings.DownedUnsecuredColor);
	PUT_V4("esp", TeamColor, ESPSettings.TeamColor);
	PUT_V4("esp", ArrestColor, ESPSettings.ArrestColor);
	PUT_V4("esp", SurrenderedColor, ESPSettings.SurrenderedColor);
	PUT_V4("esp", DroppedWeaponColor, ESPSettings.DroppedWeaponColor);
	PUT_V4("esp", TargetSuspectColor, ESPSettings.TargetSuspectColor);
	PUT_V4("esp", ObjectiveActiveColor, ESPSettings.ObjectiveActiveColor);
	PUT_V4("esp", ObjectiveCompletedColor, ESPSettings.ObjectiveCompletedColor);
	PUT_B("esp", LOS, ESPSettings.LOS);
	PUT_B("esp", BulletTracers, ESPSettings.BulletTracers);
	PUT_B("esp", TracerRainbow, ESPSettings.TracerRainbow);
	PUT_F("esp", TracerDuration, ESPSettings.TracerDuration);
	PUT_V4("esp", TracerColor, ESPSettings.TracerColor);

	Out << "\n[aimbot]\n";
	PUT_F("aimbot", MaxFOV, AimbotSettings.MaxFOV);
	PUT_F("aimbot", MaxDistance, AimbotSettings.MaxDistance);
	PUT_B("aimbot", LOS, AimbotSettings.LOS);
	PUT_B("aimbot", TargetCivilians, AimbotSettings.TargetCivilians);
	PUT_B("aimbot", TargetDead, AimbotSettings.TargetDead);
	PUT_B("aimbot", TargetArrested, AimbotSettings.TargetArrested);
	PUT_B("aimbot", TargetSurrendered, AimbotSettings.TargetSurrendered);
	PUT_F("aimbot", MinDistance, AimbotSettings.MinDistance);
	PUT_B("aimbot", Smooth, AimbotSettings.Smooth);
	PUT_F("aimbot", SmoothingVector, AimbotSettings.SmoothingVector);
	PUT_B("aimbot", DrawArrow, AimbotSettings.DrawArrow);
	PUT_B("aimbot", DrawFOV, AimbotSettings.DrawFOV);
	PUT_B("aimbot", RequireKeyHeld, AimbotSettings.RequireKeyHeld);
	PUT_I("aimbot", AimbotKey, static_cast<int>(AimbotSettings.AimbotKey));
	PUT_F("aimbot", FOVThickness, AimbotSettings.FOVThickness);
	PUT_F("aimbot", ArrowThickness, AimbotSettings.ArrowThickness);
	PUT_B("aimbot", TargetAll, AimbotSettings.TargetAll);
	PUT_B("aimbot", ExcludeTargetSuspects, AimbotSettings.ExcludeTargetSuspects);

	Out << "\n[silentaim]\n";
	PUT_F("silentaim", HitChance, SilentAimSettings.HitChance);
	PUT_F("silentaim", MaxFOV, SilentAimSettings.MaxFOV);
	PUT_B("silentaim", TargetCivilians, SilentAimSettings.TargetCivilians);
	PUT_B("silentaim", TargetDead, SilentAimSettings.TargetDead);
	PUT_B("silentaim", TargetSurrendered, SilentAimSettings.TargetSurrendered);
	PUT_B("silentaim", TargetArrested, SilentAimSettings.TargetArrested);
	PUT_B("silentaim", RequiresLOS, SilentAimSettings.RequiresLOS);
	PUT_B("silentaim", DrawFOV, SilentAimSettings.DrawFOV);
	PUT_B("silentaim", DrawArrow, SilentAimSettings.DrawArrow);
	PUT_F("silentaim", ArrowThickness, SilentAimSettings.ArrowThickness);
	PUT_F("silentaim", FOVThickness, SilentAimSettings.FOVThickness);
	PUT_B("silentaim", TargetAll, SilentAimSettings.TargetAll);
	PUT_B("silentaim", MagicBullet, SilentAimSettings.MagicBullet);
	PUT_B("silentaim", ExcludeTargetSuspects, SilentAimSettings.ExcludeTargetSuspects);

	Out << "\n[misc]\n";
	PUT_B("misc", Reticle, MiscSettings.Reticle);
	PUT_V4("misc", ReticleColor, MiscSettings.ReticleColor);
	PUT_F("misc", ReticleSize, MiscSettings.ReticleSize);
	PUT_V2("misc", ReticlePosition, MiscSettings.ReticlePosition);
	PUT_B("misc", ReticleWhenThrowing, MiscSettings.ReticleWhenThrowing);
	PUT_B("misc", TriggerBotTargetsCivilians, MiscSettings.TriggerBotTargetsCivilians);
	PUT_B("misc", TriggerBotUsesSilentAim, MiscSettings.TriggerBotUsesSilentAim);
	PUT_B("misc", TriggerBotExcludeTargetSuspects, MiscSettings.TriggerBotExcludeTargetSuspects);
	PUT_B("misc", CrossReticle, MiscSettings.CrossReticle);
	PUT_B("misc", ShouldAutoSave, MiscSettings.ShouldAutoSave);
	PUT_B("misc", ShouldSaveCVars, MiscSettings.ShouldSaveCVars);
	PUT_I("misc", CurrentLanguage, static_cast<int>(MiscSettings.CurrentLanguage));

	Out << "\n[cvars]\n";
	PUT_B("cvars", Debug, CVars.Debug);
	PUT_B("cvars", SecretFeatures, CVars.SecretFeatures);
	PUT_B("cvars", GodMode, CVars.GodMode);
	PUT_B("cvars", AutoHeal, CVars.AutoHeal);
	PUT_B("cvars", InstantTool, CVars.InstantTool);
	PUT_B("cvars", InstantArrest, CVars.InstantArrest);
	PUT_B("cvars", ThirdPerson, CVars.ThirdPerson);
	PUT_F("cvars", ThirdPersonDistance, CVars.ThirdPersonDistance);
	PUT_B("cvars", SpinBot, CVars.SpinBot);
	PUT_F("cvars", SpinBotSpeed, CVars.SpinBotSpeed);
	PUT_B("cvars", InfAmmo, CVars.InfAmmo);
	PUT_B("cvars", AutoReload, CVars.AutoReload);
	PUT_B("cvars", Aimbot, CVars.Aimbot);
	PUT_B("cvars", ESP, CVars.ESP);
	PUT_F("cvars", Speed, CVars.Speed);
	PUT_B("cvars", SpeedEnabled, CVars.SpeedEnabled);
	PUT_B("cvars", SilentAim, CVars.SilentAim);
	PUT_B("cvars", NoClip, CVars.NoClip);
	PUT_B("cvars", Reticle, CVars.Reticle);
	PUT_B("cvars", TriggerBot, CVars.TriggerBot);
	PUT_B("cvars", RenderOptions, CVars.RenderOptions);
	PUT_F("cvars", FOV, CVars.FOV);
	PUT_B("cvars", ListPlayers, CVars.ListPlayers);
	PUT_B("cvars", ShootFromReticle, CVars.ShootFromReticle);
	PUT_B("cvars", SaveDebugToFile, CVars.SaveDebugToFile);
	PUT_B("cvars", BulletTime, CVars.BulletTime);
	PUT_B("cvars", ForceOfficialScore, CVars.ForceOfficialScore);
	PUT_B("cvars", LobbyWeapons, CVars.LobbyWeapons);
	PUT_B("cvars", NonLethalBullets, CVars.NonLethalBullets);
	PUT_B("cvars", KindGun, CVars.KindGun);
	PUT_B("cvars", CustomPlayerName, CVars.CustomPlayerName);
	PUT_B("cvars", CustomArmourSlots, CVars.CustomArmourSlots);
	PUT_I("cvars", ArmourSlots, CVars.ArmourSlots);
	PUT_B("cvars", FullScoreOnKill, CVars.FullScoreOnKill);
	PUT_B("cvars", NetworkStabilizer, CVars.NetworkStabilizer);

	Out << "\n[network]\n";
	PUT_F("network", ConnectionTimeout, NetworkSettings.ConnectionTimeout);
	PUT_F("network", InitialConnectTimeout, NetworkSettings.InitialConnectTimeout);
	PUT_F("network", KeepAliveTime, NetworkSettings.KeepAliveTime);
	PUT_I("network", MaxClientRate, NetworkSettings.MaxClientRate);
	PUT_B("network", DisableLocalTimeouts, NetworkSettings.DisableLocalTimeouts);
	PUT_B("network", HighPingSmoothing, NetworkSettings.HighPingSmoothing);
	PUT_B("network", ShowNetworkHUD, NetworkSettings.ShowNetworkHUD);
	PUT_B("network", SteamForceIceP2P, NetworkSettings.SteamForceIceP2P);
	PUT_B("network", SteamAutoBestRelay, NetworkSettings.SteamAutoBestRelay);
	PUT_B("network", HostDisconnectShield, NetworkSettings.HostDisconnectShield);
	PUT_B("network", EnableHostGeoIp, NetworkSettings.EnableHostGeoIp);
	PUT_B("network", ShowHudPlayers, NetworkSettings.ShowHudPlayers);
	PUT_I("network", EosRelayControl, NetworkSettings.EosRelayControl);
	PUT_B("network", EosEnlargePacketQueue, NetworkSettings.EosEnlargePacketQueue);
	PUT_V2("network", HudPosition, NetworkSettings.HudPosition);

	Out << "\n[gui]\n";
	PUT_I("gui", RefillLoadoutKey, static_cast<int>(GUI::RefillLoadoutKey));
	PUT_I("gui", TriggerBotKey, static_cast<int>(GUI::TriggerBotKey));
	PUT_I("gui", ESPKey, static_cast<int>(GUI::ESPKey));
	PUT_I("gui", AimButton, static_cast<int>(GUI::AimButton));

	Out << "\n[text]\n";
	PUT_S("text", AimbotBone, TextVars.AimbotBone);
	PUT_S("text", SilentAimBone, TextVars.SilentAimBone);
	PUT_S("text", DebugFunctionNameMustInclude, TextVars.DebugFunctionNameMustInclude);
	PUT_S("text", DebugFunctionObjectMustInclude, TextVars.DebugFunctionObjectMustInclude);
	PUT_S("text", CustomPlayerName, TextVars.CustomPlayerName);
	PUT_S("text", SteamRelayCluster, TextVars.SteamRelayCluster);

#undef PUT_B
#undef PUT_I
#undef PUT_F
#undef PUT_V2
#undef PUT_V4
#undef PUT_S

	return Out.str();
}

}

void ConfigManager::SaveSettings()
{
	if (!SettingsLoaded) return;

	const std::string Content = SerializeSettings();
	if (Content == g_LastSavedContent) return;

	const std::string Path = ResolveConfigPath();
	std::ofstream Out(Path, std::ios::trunc);
	if (!Out.is_open())
	{
		printf("[Settings] failed to write %s\n", Path.c_str());
		return;
	}

	Out << Content;
	Out.close();
	g_LastSavedContent = Content;
	printf("[Settings] saved to %s\n", Path.c_str());
}

void ConfigManager::LoadSettings()
{
	const std::string Path = ResolveConfigPath();

	std::ifstream In(Path);
	if (!In.is_open())
	{
		SanitizeSettings();
		SettingsLoaded = true;
		Localization::CurrentLanguage = MiscSettings.CurrentLanguage;
		SaveSettings();
		printf("[Settings] created default config %s\n", Path.c_str());
		return;
	}

	std::unordered_map<std::string, std::string> Values;
	std::string Line;
	while (std::getline(In, Line))
	{
		const std::string Trimmed = Trim(Line);
		if (Trimmed.empty() || Trimmed[0] == '#' || Trimmed[0] == ';' || Trimmed[0] == '[') continue;

		const size_t Separator = Trimmed.find('=');
		if (Separator == std::string::npos) continue;

		Values[Trim(Trimmed.substr(0, Separator))] = Trim(Trimmed.substr(Separator + 1));
	}
	In.close();

	auto GetBool = [&Values](const char* Key, bool& Target)
	{
		const auto It = Values.find(Key);
		if (It == Values.end() || It->second.empty()) return;
		Target = It->second[0] == '1' || It->second[0] == 't' || It->second[0] == 'T' || It->second[0] == 'y' || It->second[0] == 'Y';
	};

	auto GetInt = [&Values](const char* Key, int& Target)
	{
		const auto It = Values.find(Key);
		if (It == Values.end()) return;
		Target = std::atoi(It->second.c_str());
	};

	auto GetFloat = [&Values](const char* Key, float& Target)
	{
		const auto It = Values.find(Key);
		if (It == Values.end()) return;
		Target = static_cast<float>(std::atof(It->second.c_str()));
	};

	auto GetVec2 = [&Values](const char* Key, ImVec2& Target)
	{
		const auto It = Values.find(Key);
		if (It == Values.end()) return;
		float X = 0.0f, Y = 0.0f;
		if (sscanf_s(It->second.c_str(), "%f,%f", &X, &Y) == 2) { Target.x = X; Target.y = Y; }
	};

	auto GetVec4 = [&Values](const char* Key, ImVec4& Target)
	{
		const auto It = Values.find(Key);
		if (It == Values.end()) return;
		float X = 0.0f, Y = 0.0f, Z = 0.0f, W = 1.0f;
		if (sscanf_s(It->second.c_str(), "%f,%f,%f,%f", &X, &Y, &Z, &W) == 4) { Target.x = X; Target.y = Y; Target.z = Z; Target.w = W; }
	};

	auto GetString = [&Values](const char* Key, std::string& Target)
	{
		const auto It = Values.find(Key);
		if (It == Values.end()) return;
		Target = It->second;
	};

	GetBool("esp.ShowTeam", ESPSettings.ShowTeam);
	GetBool("esp.ShowBox", ESPSettings.ShowBox);
	GetBool("esp.ShowTraps", ESPSettings.ShowTraps);
	GetBool("esp.ShowDroppedWeapons", ESPSettings.ShowDroppedWeapons);
	GetBool("esp.ShowObjectives", ESPSettings.ShowObjectives);
	GetBool("esp.ShowEnemyDistance", ESPSettings.ShowEnemyDistance);
	GetBool("esp.ShowEnemyName", ESPSettings.ShowEnemyName);
	GetBool("esp.Bones", ESPSettings.Bones);
	GetFloat("esp.BoneOpacity", ESPSettings.BoneOpacity);
	GetVec4("esp.SuspectColor", ESPSettings.SuspectColor);
	GetVec4("esp.CivilianColor", ESPSettings.CivilianColor);
	GetVec4("esp.DeadColor", ESPSettings.DeadColor);
	GetVec4("esp.DownedUnsecuredColor", ESPSettings.DownedUnsecuredColor);
	GetVec4("esp.TeamColor", ESPSettings.TeamColor);
	GetVec4("esp.ArrestColor", ESPSettings.ArrestColor);
	GetVec4("esp.SurrenderedColor", ESPSettings.SurrenderedColor);
	GetVec4("esp.DroppedWeaponColor", ESPSettings.DroppedWeaponColor);
	GetVec4("esp.TargetSuspectColor", ESPSettings.TargetSuspectColor);
	GetVec4("esp.ObjectiveActiveColor", ESPSettings.ObjectiveActiveColor);
	GetVec4("esp.ObjectiveCompletedColor", ESPSettings.ObjectiveCompletedColor);
	GetBool("esp.LOS", ESPSettings.LOS);
	GetBool("esp.BulletTracers", ESPSettings.BulletTracers);
	GetBool("esp.TracerRainbow", ESPSettings.TracerRainbow);
	GetFloat("esp.TracerDuration", ESPSettings.TracerDuration);
	GetVec4("esp.TracerColor", ESPSettings.TracerColor);

	GetFloat("aimbot.MaxFOV", AimbotSettings.MaxFOV);
	GetFloat("aimbot.MaxDistance", AimbotSettings.MaxDistance);
	GetBool("aimbot.LOS", AimbotSettings.LOS);
	GetBool("aimbot.TargetCivilians", AimbotSettings.TargetCivilians);
	GetBool("aimbot.TargetDead", AimbotSettings.TargetDead);
	GetBool("aimbot.TargetArrested", AimbotSettings.TargetArrested);
	GetBool("aimbot.TargetSurrendered", AimbotSettings.TargetSurrendered);
	GetFloat("aimbot.MinDistance", AimbotSettings.MinDistance);
	GetBool("aimbot.Smooth", AimbotSettings.Smooth);
	GetFloat("aimbot.SmoothingVector", AimbotSettings.SmoothingVector);
	GetBool("aimbot.DrawArrow", AimbotSettings.DrawArrow);
	GetBool("aimbot.DrawFOV", AimbotSettings.DrawFOV);
	GetBool("aimbot.RequireKeyHeld", AimbotSettings.RequireKeyHeld);
	{
		int Key = static_cast<int>(AimbotSettings.AimbotKey);
		GetInt("aimbot.AimbotKey", Key);
		AimbotSettings.AimbotKey = static_cast<ImGuiKey>(Key);
	}
	GetFloat("aimbot.FOVThickness", AimbotSettings.FOVThickness);
	GetFloat("aimbot.ArrowThickness", AimbotSettings.ArrowThickness);
	GetBool("aimbot.TargetAll", AimbotSettings.TargetAll);
	GetBool("aimbot.ExcludeTargetSuspects", AimbotSettings.ExcludeTargetSuspects);

	GetFloat("silentaim.HitChance", SilentAimSettings.HitChance);
	GetFloat("silentaim.MaxFOV", SilentAimSettings.MaxFOV);
	GetBool("silentaim.TargetCivilians", SilentAimSettings.TargetCivilians);
	GetBool("silentaim.TargetDead", SilentAimSettings.TargetDead);
	GetBool("silentaim.TargetSurrendered", SilentAimSettings.TargetSurrendered);
	GetBool("silentaim.TargetArrested", SilentAimSettings.TargetArrested);
	GetBool("silentaim.RequiresLOS", SilentAimSettings.RequiresLOS);
	GetBool("silentaim.DrawFOV", SilentAimSettings.DrawFOV);
	GetBool("silentaim.DrawArrow", SilentAimSettings.DrawArrow);
	GetFloat("silentaim.ArrowThickness", SilentAimSettings.ArrowThickness);
	GetFloat("silentaim.FOVThickness", SilentAimSettings.FOVThickness);
	GetBool("silentaim.TargetAll", SilentAimSettings.TargetAll);
	GetBool("silentaim.MagicBullet", SilentAimSettings.MagicBullet);
	GetBool("silentaim.ExcludeTargetSuspects", SilentAimSettings.ExcludeTargetSuspects);

	GetBool("misc.Reticle", MiscSettings.Reticle);
	GetVec4("misc.ReticleColor", MiscSettings.ReticleColor);
	GetFloat("misc.ReticleSize", MiscSettings.ReticleSize);
	GetVec2("misc.ReticlePosition", MiscSettings.ReticlePosition);
	GetBool("misc.ReticleWhenThrowing", MiscSettings.ReticleWhenThrowing);
	GetBool("misc.TriggerBotTargetsCivilians", MiscSettings.TriggerBotTargetsCivilians);
	GetBool("misc.TriggerBotUsesSilentAim", MiscSettings.TriggerBotUsesSilentAim);
	GetBool("misc.TriggerBotExcludeTargetSuspects", MiscSettings.TriggerBotExcludeTargetSuspects);
	GetBool("misc.CrossReticle", MiscSettings.CrossReticle);
	GetBool("misc.ShouldAutoSave", MiscSettings.ShouldAutoSave);
	GetBool("misc.ShouldSaveCVars", MiscSettings.ShouldSaveCVars);
	{
		int LangValue = static_cast<int>(MiscSettings.CurrentLanguage);
		GetInt("misc.CurrentLanguage", LangValue);
		MiscSettings.CurrentLanguage = static_cast<Language>(LangValue);
	}

	GetBool("cvars.Debug", CVars.Debug);
	GetBool("cvars.SecretFeatures", CVars.SecretFeatures);
	GetBool("cvars.GodMode", CVars.GodMode);
	GetBool("cvars.AutoHeal", CVars.AutoHeal);
	GetBool("cvars.InstantTool", CVars.InstantTool);
	GetBool("cvars.InstantArrest", CVars.InstantArrest);
	GetBool("cvars.ThirdPerson", CVars.ThirdPerson);
	GetFloat("cvars.ThirdPersonDistance", CVars.ThirdPersonDistance);
	GetBool("cvars.SpinBot", CVars.SpinBot);
	GetFloat("cvars.SpinBotSpeed", CVars.SpinBotSpeed);
	GetBool("cvars.InfAmmo", CVars.InfAmmo);
	GetBool("cvars.AutoReload", CVars.AutoReload);
	GetBool("cvars.Aimbot", CVars.Aimbot);
	GetBool("cvars.ESP", CVars.ESP);
	GetFloat("cvars.Speed", CVars.Speed);
	GetBool("cvars.SpeedEnabled", CVars.SpeedEnabled);
	GetBool("cvars.SilentAim", CVars.SilentAim);
	GetBool("cvars.NoClip", CVars.NoClip);
	GetBool("cvars.Reticle", CVars.Reticle);
	GetBool("cvars.TriggerBot", CVars.TriggerBot);
	GetBool("cvars.RenderOptions", CVars.RenderOptions);
	GetFloat("cvars.FOV", CVars.FOV);
	GetBool("cvars.ListPlayers", CVars.ListPlayers);
	GetBool("cvars.ShootFromReticle", CVars.ShootFromReticle);
	GetBool("cvars.SaveDebugToFile", CVars.SaveDebugToFile);
	GetBool("cvars.BulletTime", CVars.BulletTime);
	GetBool("cvars.ForceOfficialScore", CVars.ForceOfficialScore);
	GetBool("cvars.LobbyWeapons", CVars.LobbyWeapons);
	GetBool("cvars.NonLethalBullets", CVars.NonLethalBullets);
	GetBool("cvars.KindGun", CVars.KindGun);
	GetBool("cvars.CustomPlayerName", CVars.CustomPlayerName);
	GetBool("cvars.CustomArmourSlots", CVars.CustomArmourSlots);
	GetInt("cvars.ArmourSlots", CVars.ArmourSlots);
	GetBool("cvars.FullScoreOnKill", CVars.FullScoreOnKill);
	GetBool("cvars.NetworkStabilizer", CVars.NetworkStabilizer);

	GetFloat("network.ConnectionTimeout", NetworkSettings.ConnectionTimeout);
	GetFloat("network.InitialConnectTimeout", NetworkSettings.InitialConnectTimeout);
	GetFloat("network.KeepAliveTime", NetworkSettings.KeepAliveTime);
	GetInt("network.MaxClientRate", NetworkSettings.MaxClientRate);
	GetBool("network.DisableLocalTimeouts", NetworkSettings.DisableLocalTimeouts);
	GetBool("network.HighPingSmoothing", NetworkSettings.HighPingSmoothing);
	GetBool("network.ShowNetworkHUD", NetworkSettings.ShowNetworkHUD);
	GetBool("network.SteamForceIceP2P", NetworkSettings.SteamForceIceP2P);
	GetBool("network.SteamAutoBestRelay", NetworkSettings.SteamAutoBestRelay);
	GetBool("network.HostDisconnectShield", NetworkSettings.HostDisconnectShield);
	GetBool("network.EnableHostGeoIp", NetworkSettings.EnableHostGeoIp);
	GetBool("network.ShowHudPlayers", NetworkSettings.ShowHudPlayers);
	GetInt("network.EosRelayControl", NetworkSettings.EosRelayControl);
	GetBool("network.EosEnlargePacketQueue", NetworkSettings.EosEnlargePacketQueue);
	GetVec2("network.HudPosition", NetworkSettings.HudPosition);

	int RefillKey = static_cast<int>(GUI::RefillLoadoutKey);
	GetInt("gui.RefillLoadoutKey", RefillKey);
	GUI::RefillLoadoutKey = static_cast<ImGuiKey>(RefillKey);

	int TriggerKey = static_cast<int>(GUI::TriggerBotKey);
	GetInt("gui.TriggerBotKey", TriggerKey);
	GUI::TriggerBotKey = static_cast<ImGuiKey>(TriggerKey);

	int EspKey = static_cast<int>(GUI::ESPKey);
	GetInt("gui.ESPKey", EspKey);
	GUI::ESPKey = static_cast<ImGuiKey>(EspKey);

	int AimKey = static_cast<int>(GUI::AimButton);
	GetInt("gui.AimButton", AimKey);
	GUI::AimButton = static_cast<ImGuiKey>(AimKey);

	GetString("text.AimbotBone", TextVars.AimbotBone);
	GetString("text.SilentAimBone", TextVars.SilentAimBone);
	GetString("text.DebugFunctionNameMustInclude", TextVars.DebugFunctionNameMustInclude);
	GetString("text.DebugFunctionObjectMustInclude", TextVars.DebugFunctionObjectMustInclude);
	GetString("text.CustomPlayerName", TextVars.CustomPlayerName);
	GetString("text.SteamRelayCluster", TextVars.SteamRelayCluster);

	SanitizeSettings();
	Localization::CurrentLanguage = MiscSettings.CurrentLanguage;
	SettingsLoaded = true;
	g_LastSavedContent = SerializeSettings();
	printf("[Settings] loaded %zu keys from %s\n", Values.size(), Path.c_str());
}
