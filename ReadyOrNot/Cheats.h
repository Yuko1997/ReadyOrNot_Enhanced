#pragma once
#include <atomic>
#include <functional>
#include <mutex>

inline std::atomic<bool> AimbotKeyDown{ false };
inline std::atomic<bool> g_OverlayPausedForWorldGrace{ false };
inline std::atomic<bool> g_CanDrawReticle{ false };
inline std::atomic<int32> g_ReceiveDrawHUDNameIdx{ 0 };
inline std::atomic<bool> g_HasPendingGameThreadActions{ false };
inline std::atomic<bool> g_TeardownPending{ false };
inline std::atomic<bool> g_HasPendingEvidence{ false };
inline std::atomic<bool> g_HasPendingArrests{ false };
inline std::atomic<bool> g_HasPendingReports{ false };
inline std::atomic<int32> g_LastSilentAimClientSeed{ 0 };
inline std::atomic<bool> g_HasSilentAimClientSeed{ false };

inline float GetMonotonicTimeSeconds()
{
	static const uint64_t s_EpochMs = GetTickCount64();
	return static_cast<float>((GetTickCount64() - s_EpochMs) * 0.001);
}

struct BulletTracer {
	std::vector<FVector> Points;
	float CreationTime;
	int32 Seed;    // Used to match hits from Server_HitscanHit
	bool bClosed;  // Whether we've already reached MaxPoints or finished
};

inline std::mutex TracerMutex;
inline std::vector<BulletTracer> BulletTracersList;

struct BoneListStruct
{
	std::string HeadBone = "Head";
	std::string NeckBone = "neck_1";
	std::string ChestBone = "spine_2";
	std::string StomachBone = "spine_1";
	std::string PelvisBone = "pelvis";
	std::string LeftShoulderBone = "clavicle_LE";
	std::string LeftElbowBone = "lowerarm_LE";
	std::string LeftHandBone = "hand_LE";
	std::string RightShoulderBone = "clavicle_RI";
	std::string RightElbowBone = "lowerarm_RI";
	std::string RightHandBone = "hand_RI";
} inline BoneList;

struct EspSettingsstruct {
	bool ShowTeam = true;
	bool ShowBox = false;
	bool ShowTraps = true;
	bool ShowDroppedWeapons = true;
	bool ShowObjectives = false;
	bool ShowEnemyDistance = false;
	bool ShowEnemyName = false;
	bool Bones = true;
	float BoneOpacity = 1.0f;
	ImVec4 SuspectColor = ImVec4(1.0f, 0.0f, 0.0f, BoneOpacity);
	ImVec4 CivilianColor = ImVec4(0.0f, 0.0f, 1.0f, BoneOpacity);
	ImVec4 DeadColor = ImVec4(0.55f, 0.55f, 0.55f, BoneOpacity);
	ImVec4 DownedUnsecuredColor = ImVec4(1.0f, 0.4f, 0.75f, 1.0f);
	ImVec4 TeamColor = ImVec4(0.0f, 1.0f, 0.0f, BoneOpacity);
	ImVec4 ArrestColor = ImVec4(1.0f, 1.0f, 0.0f, BoneOpacity);
	ImVec4 SurrenderedColor = ImVec4(1.0f, 0.55f, 0.0f, 1.0f);
	ImVec4 DroppedWeaponColor = ImVec4(0.0f, 0.85f, 1.0f, 1.0f);
	ImVec4 TargetSuspectColor = ImVec4(0.7f, 0.0f, 1.0f, BoneOpacity);
	ImVec4 ObjectiveActiveColor = ImVec4(1.0f, 0.85f, 0.0f, 1.0f);
	ImVec4 ObjectiveCompletedColor = ImVec4(0.0f, 1.0f, 0.4f, 1.0f);
	bool LOS = false;
	bool BulletTracers = false;
	bool TracerRainbow = true;
	float TracerDuration = 2.0f;
	ImVec4 TracerColor = ImVec4(1.0f, 0.5f, 0.0f, 1.0f); // Orange-ish by default
} inline ESPSettings;

struct AimbotSettingsstruct {
	float MaxFOV = 15.0f;
	float MaxDistance = 100.0f;
	bool LOS = true;
	bool TargetCivilians = false;
	bool TargetDead = false;
	bool TargetArrested = false;
	bool TargetSurrendered = false;
	float MinDistance = 2.0f;
	bool Smooth = false;
	float SmoothingVector = 5.0f;
	bool DrawArrow = false;
	bool DrawFOV = false;
	bool RequireKeyHeld = true;
	ImGuiKey AimbotKey = ImGuiKey_MouseRight;
	float FOVThickness = 1.0f;
	float ArrowThickness = 2.0f;
	bool TargetAll = false;
	bool ExcludeTargetSuspects = false;
} inline AimbotSettings;

struct SilentAimSettingsstruct {
	float HitChance = 100.0f;
	float MaxFOV = 15.0f;
	bool TargetCivilians = false;
	bool TargetDead = false;
	bool TargetSurrendered = false;
	bool TargetArrested = false;
	bool RequiresLOS = false;
	bool DrawFOV = false;
	bool DrawArrow = false;
	float ArrowThickness = 2.0f;
	float FOVThickness = 1.0f;
	bool TargetAll = false;
	bool MagicBullet = false;
	bool ExcludeTargetSuspects = false;
} inline SilentAimSettings;

struct CVarsstruct
{
	bool Debug = false;
	bool SecretFeatures = false;
	bool GodMode = false;
	bool AutoHeal = false;
	bool InstantTool = false;
	bool InstantArrest = false;
	bool ThirdPerson = false;
	float ThirdPersonDistance = 220.0f;
	bool SpinBot = false;
	float SpinBotSpeed = 720.0f;
	bool InfAmmo = false;
	bool AutoReload = false;
	bool Aimbot = false;
	bool ESP = false;
	float Speed = 1;
	bool SpeedEnabled = false;
	bool SilentAim = false;
	bool NoClip = false;
	bool Reticle = false;
	bool TriggerBot = false;
	bool RenderOptions = false;
	float FOV = 120.0f;
	bool ListPlayers = false;
	bool ShootFromReticle = false;
	bool SaveDebugToFile = false;
	bool BulletTime = false;
	bool ForceOfficialScore = false;
	bool LobbyWeapons = false;
	bool NonLethalBullets = false;
	bool KindGun = false;
	bool CustomPlayerName = false;
	bool CustomArmourSlots = false;
	int ArmourSlots = 25;
	bool FullScoreOnKill = false;
	bool NetworkStabilizer = false;
} inline CVars;

struct NetworkSettingsStruct
{
	float ConnectionTimeout = 180.0f;
	float InitialConnectTimeout = 180.0f;
	float KeepAliveTime = 0.25f;
	int MaxClientRate = 150000;
	bool DisableLocalTimeouts = false;
	bool HighPingSmoothing = true;
	bool ShowNetworkHUD = false;
	bool SteamForceIceP2P = true;
	bool SteamAutoBestRelay = false;
	bool HostDisconnectShield = true;
	bool EnableHostGeoIp = true;
	bool ShowHudPlayers = true;
	int EosRelayControl = 1; // 0 = NoRelays, 1 = AllowRelays (default), 2 = ForceRelays
	bool EosEnlargePacketQueue = true;
	ImVec2 HudPosition = ImVec2(20.0f, 20.0f);
} inline NetworkSettings;

struct NetworkPlayerEntry
{
	std::string Name;
	float PingMs = 0.0f;
	bool bIsLocal = false;
	bool bIsHost = false;
	bool bIsDead = false;
	bool bSpectatingMe = false;
};

struct SteamPopEntry
{
	std::string Code;
	int PingMs = -1;
	int DirectPingMs = -1;
};

struct NetworkTelemetrySnapshot
{
	bool bValid = false;
	bool bHasNetDriver = false;
	bool bIsHost = false;
	bool bIsClient = false;
	bool bStabilizerApplied = false;
	int ClientCount = 0;
	float PingMs = 0.0f;
	int32 InLostPackets = 0;
	int32 OutLostPackets = 0;
	int32 InLossPct = 0;
	int32 OutLossPct = 0;
	int32 CurrentNetSpeed = 0;
	float ActiveConnectionTimeout = 0.0f;
	float ActiveInitialConnectTimeout = 0.0f;
	float ActiveKeepAliveTime = 0.0f;
	float HostSilenceSeconds = 0.0f;
	int PatchedDrivers = 0;
	std::string DriverClassName;
	bool bSteamUtilsAvailable = false;
	int SteamRelayStatus = 0;
	bool bSteamIceApplied = false;
	std::string ActiveSteamRelayCluster;
	std::vector<SteamPopEntry> TopSteamPops;
	int HostShieldBlockedCount = 0;
	std::string LastShieldedEvent;
	std::string HostIp;
	uint16_t HostPort = 0;
	std::string HostCountry;
	std::string HostCountryCode;
	std::string HostCity;
	std::string HostIsp;
	bool bHostIpLikelyRelay = false;
	bool bHostGeoPending = false;
	std::string EosHostRegion;
	bool bLocalPlayerDead = false;
	std::vector<std::string> SpectatingMePlayers;
	bool bEosP2PAvailable = false;
	int EosNatType = 0; // 0=Unknown, 1=Open, 2=Moderate, 3=Strict
	int EosActiveRelayControl = 1;
	int EosConnectionType = 0; // 0=Unknown, 1=Direct, 2=Relay
	int EosDirectUpgrades = 0;
	uint64_t EosQueueInMaxBytes = 0;
	uint64_t EosQueueOutMaxBytes = 0;
	std::vector<NetworkPlayerEntry> RoomPlayers;
};

inline constexpr float kKindGunHealthBuffer = 2000.0f;

#include "Utils/Localization.h"

struct MiscSettingsStruct {
	bool Reticle = false;
	ImVec4 ReticleColor = ImVec4(0.0f, 1.0f, 0.0f, 1.0f);
	float ReticleSize = 5.0f;
	ImVec2 ReticlePosition = ImVec2(0.0f, 0.0f);
	bool ReticleWhenThrowing = false;
	bool TriggerBotTargetsCivilians = false;
	bool TriggerBotUsesSilentAim = false;
	bool TriggerBotExcludeTargetSuspects = false;
	bool CrossReticle = true;
	bool ShouldAutoSave = true;
	bool ShouldSaveCVars = true;
	Language CurrentLanguage = Language::English;
} inline MiscSettings;

struct Settingsstruct
{
	bool ShouldSave = true;
	bool ShouldLoad = true;
} inline Settings;

struct TextVarsstruct
{
	std::string SilentAimBone = BoneList.HeadBone;
	std::string AimbotBone = BoneList.HeadBone;
	std::string DebugFunctionNameMustInclude = "";
	std::string DebugFunctionObjectMustInclude = "";
	std::string CustomPlayerName = "";
	std::string SteamRelayCluster = "";
} inline TextVars;

struct Cheats
{
	static void ToggleGodMode();
	static void HealAndRestorePlayer();
	static void UpdateAutoHeal();
	static void UpdateInstantTool();
	static void UpdateInstantArrest();
	static void UpdateThirdPerson();
	static void UpdateSpinBot();
	static void ApplySpinBotAnimPose(UAnimInstance* AnimInst);
	static void ToggleInfAmmo();
	static void UpdateAutoReload();
	static void Aimbot();
	static void AddAutoFire();
	static void RemoveRecoil();
	static void RemoveSpread();
	static void SetFireRate(float FireRate);
	static void PenetrateWalls();
	static void InstaKill();
	static void RenderESP();
	static void CaptureESPOnGameThread();
	static void ClearEspSnapshot();
	static void SetAimbotSnapLineTarget(bool bHasTarget, const FVector& WorldPos);
	static void EnsureDrawHUDNameCached();
	static void EnqueueGameThreadAction(std::function<void()> Action);
	static void FlushGameThreadActions();
	static void TickPendingEvidence();
	static void TickPendingArrests();
	static void TickPendingReports();
	static void ClearPendingWorldQueues();
	static void UpdateOfficialScore();
	static void UpdateLobbyWeapons();
	static void UpdateNonLethalBullets();
	static TSubclassOf<UDamageType> ResolveKindGunClientDamage(AReadyOrNotCharacter* Target, float* OutDamage);
	static void UpdateCustomPlayerName();
	static void ApplyCustomPlayerNameNow();
	static void RestoreOriginalPlayerName();
	static std::string GetCachedPlayerName();
	static void SyncCustomPlayerNameBuffer();
	static bool CopyCustomPlayerNameUtf8(char* OutBuf, size_t BufSize);
	static void UpdateCustomArmourSlots();
	static void UpdateFullScoreOnKill();
	static void UpdateNetworkStabilizer();
	static void RestoreNetworkStabilizerNow();
	static void ResetNetworkStabilizerWorldState();
	static void RefreshSteamPopPings();
	static void RefreshEosNatType();
	static void ShutdownEosP2P();
	static bool HasActiveEosNotifications();
	static bool ShouldSuppressHostDisconnectEvent(const UObject* Object, UFunction* Function, void* Params);
	static void ShutdownNetworkGeoIpWorker();
	static NetworkTelemetrySnapshot GetNetworkTelemetrySnapshot();
	static void RenderNetworkHUD();
	static void SetPlayerSpeed();
	static void SilentAim(void* Params, bool bIsServerOnFire = false, ABaseMagazineWeapon* Weapon = nullptr);
	static void AddMag();
	static void RefillLoadout();
	static void ArrestAll(ETeam Team); // Arrest all of a specific team
	static void ArrestVIP();           // Arrest only mission-objective VIP targets
	static void KillAll(ETeam Team);   // Kill all of a specific team
	static void DrawReticle();
	static void GetAllEvidence();
	static void ReportAllToTOC();
	static void ForceAllReady();
	static void TriggerBot();
	static void RenderEnabledOptions();
	static void ChangeFOV();
	static void Lean();
	static void UnlockDoors();
	static void AutoWin();
	static void ListPlayers();
	static void ChangeGameRenderSettings();
	static void NoClipToggle();
	static void GoTo(FVector Location);
	static void SurrenderAll(ETeam Team); // Surrender all of a specific team
};
