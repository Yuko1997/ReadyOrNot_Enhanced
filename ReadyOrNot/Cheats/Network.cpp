#include "pch.h"
#include "Engine.h"
#include "GUI/Menu.h"
#include "Hooks/DX12Backend.hpp"

#include <winhttp.h>
#include <thread>
#include <condition_variable>
#include <queue>
#pragma comment(lib, "winhttp.lib")

using namespace SDK;

std::atomic<int> g_WsSendHookCount{ 0 };
std::atomic<int> g_EosP2PHookCount{ 0 };
std::atomic<int> g_EosNatQueryInFlight{ 0 };
extern std::atomic<bool> Cleaning;

namespace
{
	struct SavedNetDriverState
	{
		int32 MaxInternetClientRate = 0;
		int32 MaxClientRate = 0;
		float KeepAliveTime = 0.0f;
		float InitialConnectTimeout = 0.0f;
		float ConnectionTimeout = 0.0f;
		uint8 bNoTimeouts = 0;
		bool bIsCDO = false;
	};

	struct SavedNetConnectionState
	{
		int32 CurrentNetSpeed = 0;
		int32 ConfiguredInternetSpeed = 0;
		int32 ConfiguredLanSpeed = 0;
	};

	struct SavedNetworkManagerState
	{
		int32 TotalNetBandwidth = 0;
		int32 MinDynamicBandwidth = 0;
		int32 MaxDynamicBandwidth = 0;
		uint8 bIsStandbyCheckingEnabled = 0;
		float MAXPOSITIONERRORSQUARED = 0.0f;
		float MaxClientSmoothingDeltaTime = 0.0f;
		bool bMovementTimeDiscrepancyDetection = false;
	};

	struct SavedEngineNetTicksState
	{
		bool bSaved = false;
		UEngine* Engine = nullptr;
		float OrigTicks = 0.0f;
	};

	struct NetworkApplySignature
	{
		bool bInitialized = false;
		bool bEnabled = false;
		float ConnectionTimeout = 0.0f;
		float InitialConnectTimeout = 0.0f;
		float KeepAliveTime = 0.0f;
		int MaxClientRate = 0;
		bool DisableLocalTimeouts = false;
		bool HighPingSmoothing = false;
		bool SteamForceIceP2P = false;
		bool SteamAutoBestRelay = false;
		std::string SteamRelayCluster;
		int EosRelayControl = 1;
		bool EosEnlargePacketQueue = true;
	};

	// Steamworks v1.53 ESteamNetworkingConfigValue constants
	constexpr int kSteamCfg_NagleTime = 12;
	constexpr int kSteamCfg_SDRClient_ForceRelayCluster = 29;
	constexpr int kSteamCfg_P2P_Transport_ICE_Enable = 104;
	constexpr int kSteamCfg_P2P_Transport_ICE_Penalty = 105;
	constexpr int kSteamCfg_P2P_Transport_SDR_Penalty = 106;
	constexpr int32_t kSteamIceEnable_Default = -1;
	constexpr int32_t kSteamIceEnable_All = 0x7fffffff;

	using tSteamGetNetUtils = void*(__cdecl*)();
	using tSteamInitRelay = void(__cdecl*)(void* self);
	using tSteamCheckPing = bool(__cdecl*)(void* self, float flMaxAgeSeconds);
	using tSteamGetRelayStatus = int(__cdecl*)(void* self, void* pDetails);
	using tSteamGetPOPList = int(__cdecl*)(void* self, uint32_t* list, int nListSz);
	using tSteamGetDirectPing = int(__cdecl*)(void* self, uint32_t popID);
	using tSteamGetPingToDC = int(__cdecl*)(void* self, uint32_t popID, uint32_t* pViaRelayPoP);
	using tSteamSetGlobalInt32 = bool(__cdecl*)(void* self, int eValue, int32_t val);
	using tSteamSetGlobalString = bool(__cdecl*)(void* self, int eValue, const char* val);

	struct SteamNetUtilsApi
	{
		bool bResolved = false;
		bool bAvailable = false;
		tSteamGetNetUtils GetNetUtils = nullptr;
		tSteamInitRelay InitRelay = nullptr;
		tSteamCheckPing CheckPing = nullptr;
		tSteamGetRelayStatus GetRelayStatus = nullptr;
		tSteamGetPOPList GetPOPList = nullptr;
		tSteamGetDirectPing GetDirectPing = nullptr;
		tSteamGetPingToDC GetPingToDC = nullptr;
		tSteamSetGlobalInt32 SetGlobalInt32 = nullptr;
		tSteamSetGlobalString SetGlobalString = nullptr;
	};

	struct PodSteamPop
	{
		uint32_t PopId = 0;
		int PingMs = -1;
		int DirectPingMs = -1;
	};

	struct PodDriverRead
	{
		bool bValid = false;
		bool bHasServerConn = false;
		int32 ClientCount = 0;
		int32 CurrentNetSpeed = 0;
		float ConnectionTimeout = 0.0f;
		float InitialConnectTimeout = 0.0f;
		float KeepAliveTime = 0.0f;
		double LastReceiveTime = 0.0;
		UNetConnection* ServerConn = nullptr;
		UClass* DriverClass = nullptr;
	};

	struct PodConnStats
	{
		bool bHasStatus = false;
		float PingMs = 0.0f;
		int32 OutLostPackets = 0;
		int32 InLostPackets = 0;
		int32 OutLossPct = 0;
		int32 InLossPct = 0;
	};

	struct PodDriverScanResult
	{
		UNetDriver* Drivers[32] = {};
		int Count = 0;
	};

	std::mutex g_NetBackupMutex;
	std::unordered_map<UNetDriver*, SavedNetDriverState> g_SavedNetDrivers;
	std::unordered_map<UNetConnection*, SavedNetConnectionState> g_SavedNetConnections;
	std::unordered_map<AGameNetworkManager*, SavedNetworkManagerState> g_SavedNetworkManagers;
	std::unordered_map<AReadyOrNotGameSession*, int32> g_SavedGameSessions;
	SavedEngineNetTicksState g_SavedEngineNetTicks;

	std::mutex g_HostShieldMutex;
	std::atomic<int32> g_FnIdxHandleNetworkError{ 0 };
	std::atomic<int32> g_FnIdxHandleTravelError{ 0 };
	std::atomic<int32> g_FnIdxReturnToMainMenuHost{ 0 };
	std::atomic<int32> g_FnIdxClientReturnToMainMenu{ 0 };
	std::atomic<int> g_HostShieldBlockedCount{ 0 };
	std::string g_LastShieldedEvent;

	// ---- EOS P2P C ABI (EOSSDK v1.19.1.2, Win64) ----
	struct EosP2PHookScope
	{
		EosP2PHookScope() { g_EosP2PHookCount.fetch_add(1, std::memory_order_acq_rel); }
		~EosP2PHookScope() { g_EosP2PHookCount.fetch_sub(1, std::memory_order_acq_rel); }
	};

	using EOS_HP2P = void*;
	using EOS_ProductUserId = void*;
	using EOS_NotificationId = uint64_t;
	using EOS_EResult = int32_t;

	constexpr EOS_EResult kEosSuccess = 0;
	constexpr EOS_NotificationId kEosInvalidNotificationId = 0;
	constexpr int32_t kEosRC_NoRelays = 0;
	constexpr int32_t kEosRC_AllowRelays = 1;
	constexpr int32_t kEosRC_ForceRelays = 2;
	constexpr int32_t kEosNAT_Unknown = 0;
	constexpr int32_t kEosNAT_Open = 1;
	constexpr int32_t kEosNAT_Moderate = 2;
	constexpr int32_t kEosNAT_Strict = 3;
	constexpr int32_t kEosCET_NewConnection = 0;
	constexpr int32_t kEosCET_Reconnection = 1;
	constexpr int32_t kEosCNT_NoConnection = 0;
	constexpr int32_t kEosCNT_DirectConnection = 1;
	constexpr int32_t kEosCNT_RelayConnection = 2;
	constexpr uint64_t kEosTargetQueueSizeBytes = 16ULL * 1024ULL * 1024ULL; // 16 MB

	struct EosP2PSocketId
	{
		int32_t ApiVersion;
		char SocketName[33];
	};

	struct EosP2PSendPacketOptionsPrefix
	{
		int32_t ApiVersion;
		EOS_ProductUserId LocalUserId;
		EOS_ProductUserId RemoteUserId;
		const EosP2PSocketId* SocketId;
	};

	struct EosP2PGetNextReceivedPacketSizeOptionsPrefix
	{
		int32_t ApiVersion;
		EOS_ProductUserId LocalUserId;
		const uint8_t* RequestedChannel;
	};

	struct EosP2PSetRelayControlOptions
	{
		int32_t ApiVersion;
		int32_t RelayControl;
	};

	struct EosP2PGetRelayControlOptions
	{
		int32_t ApiVersion;
	};

	struct EosP2PQueryNATTypeOptions
	{
		int32_t ApiVersion;
	};

	struct EosP2PGetNATTypeOptions
	{
		int32_t ApiVersion;
	};

	struct EosP2PSetPacketQueueSizeOptions
	{
		int32_t ApiVersion;
		uint64_t IncomingPacketQueueMaxSizeBytes;
		uint64_t OutgoingPacketQueueMaxSizeBytes;
	};

	struct EosP2PGetPacketQueueInfoOptions
	{
		int32_t ApiVersion;
	};

	struct EosP2PPacketQueueInfo
	{
		uint64_t IncomingPacketQueueMaxSizeBytes;
		uint64_t IncomingPacketQueueCurrentSizeBytes;
		uint64_t IncomingPacketQueueCurrentPacketCount;
		uint64_t OutgoingPacketQueueMaxSizeBytes;
		uint64_t OutgoingPacketQueueCurrentSizeBytes;
		uint64_t OutgoingPacketQueueCurrentPacketCount;
	};

	struct EosP2PAddNotifyPeerConnectionEstablishedOptions
	{
		int32_t ApiVersion;
		EOS_ProductUserId LocalUserId;
		const EosP2PSocketId* SocketId;
	};

	struct EosP2POnPeerConnectionEstablishedInfo
	{
		void* ClientData;
		EOS_ProductUserId LocalUserId;
		EOS_ProductUserId RemoteUserId;
		const EosP2PSocketId* SocketId;
		int32_t ConnectionType;
		int32_t NetworkType;
	};

	struct EosP2PAddNotifyPeerConnectionInterruptedOptions
	{
		int32_t ApiVersion;
		EOS_ProductUserId LocalUserId;
		const EosP2PSocketId* SocketId;
	};

	struct EosP2POnPeerConnectionInterruptedInfo
	{
		void* ClientData;
		EOS_ProductUserId LocalUserId;
		EOS_ProductUserId RemoteUserId;
		const EosP2PSocketId* SocketId;
	};

	struct EosP2PAddNotifyPeerConnectionClosedOptions
	{
		int32_t ApiVersion;
		EOS_ProductUserId LocalUserId;
		const EosP2PSocketId* SocketId;
	};

	struct EosP2POnRemoteConnectionClosedInfo
	{
		void* ClientData;
		EOS_ProductUserId LocalUserId;
		EOS_ProductUserId RemoteUserId;
		const EosP2PSocketId* SocketId;
		int32_t Reason;
	};

	struct EosP2POnQueryNATTypeCompleteInfo
	{
		EOS_EResult ResultCode;
		void* ClientData;
		int32_t NATType;
	};

	using tEosOnQueryNATTypeComplete = void(__cdecl*)(const EosP2POnQueryNATTypeCompleteInfo* Data);
	using tEosOnPeerConnectionEstablished = void(__cdecl*)(const EosP2POnPeerConnectionEstablishedInfo* Data);
	using tEosOnPeerConnectionInterrupted = void(__cdecl*)(const EosP2POnPeerConnectionInterruptedInfo* Data);
	using tEosOnRemoteConnectionClosed = void(__cdecl*)(const EosP2POnRemoteConnectionClosedInfo* Data);

	using tEosSendPacket = EOS_EResult(__cdecl*)(EOS_HP2P Handle, const EosP2PSendPacketOptionsPrefix* Options);
	using tEosGetNextRecvSize = EOS_EResult(__cdecl*)(EOS_HP2P Handle, const EosP2PGetNextReceivedPacketSizeOptionsPrefix* Options, uint32_t* OutPacketSizeBytes);
	using tEosSetRelayControl = EOS_EResult(__cdecl*)(EOS_HP2P Handle, const EosP2PSetRelayControlOptions* Options);
	using tEosGetRelayControl = EOS_EResult(__cdecl*)(EOS_HP2P Handle, const EosP2PGetRelayControlOptions* Options, int32_t* OutRelayControl);
	using tEosQueryNATType = void(__cdecl*)(EOS_HP2P Handle, const EosP2PQueryNATTypeOptions* Options, void* ClientData, tEosOnQueryNATTypeComplete CompletionDelegate);
	using tEosGetNATType = EOS_EResult(__cdecl*)(EOS_HP2P Handle, const EosP2PGetNATTypeOptions* Options, int32_t* OutNATType);
	using tEosSetPacketQueueSize = EOS_EResult(__cdecl*)(EOS_HP2P Handle, const EosP2PSetPacketQueueSizeOptions* Options);
	using tEosGetPacketQueueInfo = EOS_EResult(__cdecl*)(EOS_HP2P Handle, const EosP2PGetPacketQueueInfoOptions* Options, EosP2PPacketQueueInfo* OutInfo);
	using tEosAddNotifyEstablished = EOS_NotificationId(__cdecl*)(EOS_HP2P Handle, const EosP2PAddNotifyPeerConnectionEstablishedOptions* Options, void* ClientData, tEosOnPeerConnectionEstablished Handler);
	using tEosRemoveNotifyEstablished = void(__cdecl*)(EOS_HP2P Handle, EOS_NotificationId NotificationId);
	using tEosAddNotifyInterrupted = EOS_NotificationId(__cdecl*)(EOS_HP2P Handle, const EosP2PAddNotifyPeerConnectionInterruptedOptions* Options, void* ClientData, tEosOnPeerConnectionInterrupted Handler);
	using tEosRemoveNotifyInterrupted = void(__cdecl*)(EOS_HP2P Handle, EOS_NotificationId NotificationId);
	using tEosAddNotifyClosed = EOS_NotificationId(__cdecl*)(EOS_HP2P Handle, const EosP2PAddNotifyPeerConnectionClosedOptions* Options, void* ClientData, tEosOnRemoteConnectionClosed Handler);
	using tEosRemoveNotifyClosed = void(__cdecl*)(EOS_HP2P Handle, EOS_NotificationId NotificationId);

	struct EosP2PApi
	{
		bool bResolved = false;
		bool bAvailable = false;
		void* SendPacketFn = nullptr;
		void* GetNextRecvSizeFn = nullptr;
		tEosSetRelayControl SetRelayControl = nullptr;
		tEosGetRelayControl GetRelayControl = nullptr;
		tEosQueryNATType QueryNATType = nullptr;
		tEosGetNATType GetNATType = nullptr;
		tEosSetPacketQueueSize SetPacketQueueSize = nullptr;
		tEosGetPacketQueueInfo GetPacketQueueInfo = nullptr;
		tEosAddNotifyEstablished AddNotifyEstablished = nullptr;
		tEosRemoveNotifyEstablished RemoveNotifyEstablished = nullptr;
		tEosAddNotifyInterrupted AddNotifyInterrupted = nullptr;
		tEosRemoveNotifyInterrupted RemoveNotifyInterrupted = nullptr;
		tEosAddNotifyClosed AddNotifyClosed = nullptr;
		tEosRemoveNotifyClosed RemoveNotifyClosed = nullptr;
	};

	EosP2PApi g_EosApi;
	tEosSendPacket oEosSendPacket = nullptr;
	tEosGetNextRecvSize oEosGetNextRecvSize = nullptr;

	std::atomic<EOS_HP2P> g_EosP2PHandle{ nullptr };
	std::atomic<EOS_ProductUserId> g_EosLocalUserId{ nullptr };
	std::atomic<int> g_EosNatType{ kEosNAT_Unknown };
	std::atomic<int> g_EosActiveRelayControl{ kEosRC_AllowRelays };
	std::atomic<int> g_EosConnectionType{ 0 }; // 0=Unknown, 1=Direct, 2=Relay
	std::atomic<int> g_EosDirectUpgrades{ 0 };
	std::atomic<uint64_t> g_EosQueueInMaxBytes{ 0 };
	std::atomic<uint64_t> g_EosQueueOutMaxBytes{ 0 };
	std::atomic<bool> g_EosNatRefreshRequested{ false };
	std::atomic<bool> g_EosSyncQueued{ false };
	std::atomic<bool> g_EosRestoreRequested{ false };

	EOS_HP2P g_EosRegisteredHandle = nullptr;
	EOS_ProductUserId g_EosRegisteredUserId = nullptr;
	EOS_NotificationId g_EosNotifyEstablishedId = kEosInvalidNotificationId;
	EOS_NotificationId g_EosNotifyInterruptedId = kEosInvalidNotificationId;
	EOS_NotificationId g_EosNotifyClosedId = kEosInvalidNotificationId;
	std::atomic<bool> g_EosHasActiveNotifications{ false };
	bool g_EosInitialNatQueried = false;
	bool g_EosRelayBackedUp = false;
	int32_t g_EosOrigRelayControl = kEosRC_AllowRelays;
	bool g_EosRelayDirty = false;
	int32_t g_EosLastAppliedRelayControl = -1;
	bool g_EosQueueBackedUp = false;
	uint64_t g_EosOrigQueueInMax = 0;
	uint64_t g_EosOrigQueueOutMax = 0;
	bool g_EosQueueDirty = false;
	bool g_EosWasStabilizerActive = false;
	uint64_t g_LastEosPollMs = 0;

	void ResolveEosP2PApi()
	{
		if (g_EosApi.bResolved)
			return;

		HMODULE hEos = GetModuleHandleA("EOSSDK-Win64-Shipping.dll");
		if (!hEos)
			return;

		g_EosApi.bResolved = true;
		g_EosApi.SendPacketFn = reinterpret_cast<void*>(GetProcAddress(hEos, "EOS_P2P_SendPacket"));
		g_EosApi.GetNextRecvSizeFn = reinterpret_cast<void*>(GetProcAddress(hEos, "EOS_P2P_GetNextReceivedPacketSize"));
		g_EosApi.SetRelayControl = reinterpret_cast<tEosSetRelayControl>(GetProcAddress(hEos, "EOS_P2P_SetRelayControl"));
		g_EosApi.GetRelayControl = reinterpret_cast<tEosGetRelayControl>(GetProcAddress(hEos, "EOS_P2P_GetRelayControl"));
		g_EosApi.QueryNATType = reinterpret_cast<tEosQueryNATType>(GetProcAddress(hEos, "EOS_P2P_QueryNATType"));
		g_EosApi.GetNATType = reinterpret_cast<tEosGetNATType>(GetProcAddress(hEos, "EOS_P2P_GetNATType"));
		g_EosApi.SetPacketQueueSize = reinterpret_cast<tEosSetPacketQueueSize>(GetProcAddress(hEos, "EOS_P2P_SetPacketQueueSize"));
		g_EosApi.GetPacketQueueInfo = reinterpret_cast<tEosGetPacketQueueInfo>(GetProcAddress(hEos, "EOS_P2P_GetPacketQueueInfo"));
		g_EosApi.AddNotifyEstablished = reinterpret_cast<tEosAddNotifyEstablished>(GetProcAddress(hEos, "EOS_P2P_AddNotifyPeerConnectionEstablished"));
		g_EosApi.RemoveNotifyEstablished = reinterpret_cast<tEosRemoveNotifyEstablished>(GetProcAddress(hEos, "EOS_P2P_RemoveNotifyPeerConnectionEstablished"));
		g_EosApi.AddNotifyInterrupted = reinterpret_cast<tEosAddNotifyInterrupted>(GetProcAddress(hEos, "EOS_P2P_AddNotifyPeerConnectionInterrupted"));
		g_EosApi.RemoveNotifyInterrupted = reinterpret_cast<tEosRemoveNotifyInterrupted>(GetProcAddress(hEos, "EOS_P2P_RemoveNotifyPeerConnectionInterrupted"));
		g_EosApi.AddNotifyClosed = reinterpret_cast<tEosAddNotifyClosed>(GetProcAddress(hEos, "EOS_P2P_AddNotifyPeerConnectionClosed"));
		g_EosApi.RemoveNotifyClosed = reinterpret_cast<tEosRemoveNotifyClosed>(GetProcAddress(hEos, "EOS_P2P_RemoveNotifyPeerConnectionClosed"));

		g_EosApi.bAvailable =
			g_EosApi.SetRelayControl &&
			g_EosApi.GetRelayControl &&
			g_EosApi.QueryNATType &&
			g_EosApi.GetNATType;
	}

	EOS_ProductUserId ReadLocalUserFromSendOptsPod(const EosP2PSendPacketOptionsPrefix* Opts)
	{
		if (!Opts)
			return nullptr;
		__try
		{
			return Opts->LocalUserId;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return nullptr;
		}
	}

	EOS_ProductUserId ReadLocalUserFromRecvOptsPod(const EosP2PGetNextReceivedPacketSizeOptionsPrefix* Opts)
	{
		if (!Opts)
			return nullptr;
		__try
		{
			return Opts->LocalUserId;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return nullptr;
		}
	}

	EOS_EResult __cdecl hkEosP2PSendPacket(EOS_HP2P Handle, const EosP2PSendPacketOptionsPrefix* Options)
	{
		EosP2PHookScope Scope;
		if (Handle && !g_Unloading.load(std::memory_order_relaxed) && !Cleaning.load(std::memory_order_relaxed))
		{
			if (g_EosP2PHandle.load(std::memory_order_relaxed) != Handle)
				g_EosP2PHandle.store(Handle, std::memory_order_release);
			EOS_ProductUserId LocalUser = ReadLocalUserFromSendOptsPod(Options);
			if (LocalUser && g_EosLocalUserId.load(std::memory_order_relaxed) != LocalUser)
				g_EosLocalUserId.store(LocalUser, std::memory_order_release);
		}
		return oEosSendPacket ? oEosSendPacket(Handle, Options) : -1;
	}

	EOS_EResult __cdecl hkEosP2PGetNextReceivedPacketSize(EOS_HP2P Handle, const EosP2PGetNextReceivedPacketSizeOptionsPrefix* Options, uint32_t* OutPacketSizeBytes)
	{
		EosP2PHookScope Scope;
		if (Handle && !g_Unloading.load(std::memory_order_relaxed) && !Cleaning.load(std::memory_order_relaxed))
		{
			if (g_EosP2PHandle.load(std::memory_order_relaxed) != Handle)
				g_EosP2PHandle.store(Handle, std::memory_order_release);
			EOS_ProductUserId LocalUser = ReadLocalUserFromRecvOptsPod(Options);
			if (LocalUser && g_EosLocalUserId.load(std::memory_order_relaxed) != LocalUser)
				g_EosLocalUserId.store(LocalUser, std::memory_order_release);
		}
		return oEosGetNextRecvSize ? oEosGetNextRecvSize(Handle, Options, OutPacketSizeBytes) : -1;
	}

	void __cdecl OnEosQueryNATTypeComplete(const EosP2POnQueryNATTypeCompleteInfo* Data)
	{
		EosP2PHookScope Scope;
		int Prev = g_EosNatQueryInFlight.load(std::memory_order_acquire);
		while (Prev > 0 && !g_EosNatQueryInFlight.compare_exchange_weak(Prev, Prev - 1, std::memory_order_acq_rel))
		{
		}
		if (!Data || g_Unloading.load(std::memory_order_acquire) || Cleaning.load(std::memory_order_acquire))
			return;
		if (Data->ResultCode == kEosSuccess)
		{
			g_EosNatType.store(Data->NATType, std::memory_order_release);
			DX12::Log("[Network][EOS] NAT query complete: natType=%d", Data->NATType);
		}
		else
		{
			DX12::Log("[Network][EOS] NAT query failed: result=%d", Data->ResultCode);
		}
	}

	void __cdecl OnEosPeerConnectionEstablished(const EosP2POnPeerConnectionEstablishedInfo* Data)
	{
		EosP2PHookScope Scope;
		if (!Data || g_Unloading.load(std::memory_order_acquire) || Cleaning.load(std::memory_order_acquire))
			return;

		const int PrevType = g_EosConnectionType.load(std::memory_order_relaxed);
		int Mapped = 0;
		if (Data->NetworkType == kEosCNT_DirectConnection)
			Mapped = 1;
		else if (Data->NetworkType == kEosCNT_RelayConnection)
			Mapped = 2;

		if (Mapped != 0)
			g_EosConnectionType.store(Mapped, std::memory_order_release);

		if (Mapped == 1 && (Data->ConnectionType == kEosCET_Reconnection || PrevType == 2))
			g_EosDirectUpgrades.fetch_add(1, std::memory_order_relaxed);

		DX12::Log("[Network][EOS] peer established connType=%d netType=%d prev=%d",
			Data->ConnectionType, Data->NetworkType, PrevType);
	}

	void __cdecl OnEosPeerConnectionInterrupted(const EosP2POnPeerConnectionInterruptedInfo* Data)
	{
		EosP2PHookScope Scope;
		if (!Data || g_Unloading.load(std::memory_order_acquire) || Cleaning.load(std::memory_order_acquire))
			return;
		DX12::Log("[Network][EOS] peer interrupted");
	}

	void __cdecl OnEosRemoteConnectionClosed(const EosP2POnRemoteConnectionClosedInfo* Data)
	{
		EosP2PHookScope Scope;
		if (!Data || g_Unloading.load(std::memory_order_acquire) || Cleaning.load(std::memory_order_acquire))
			return;
		DX12::Log("[Network][EOS] peer closed reason=%d", Data->Reason);
	}

	EOS_EResult EosGetRelayControlPod(EOS_HP2P Handle, int32_t* OutVal)
	{
		if (!Handle || !OutVal || !g_EosApi.GetRelayControl)
			return -1;
		__try
		{
			EosP2PGetRelayControlOptions Opts{ 1 };
			return g_EosApi.GetRelayControl(Handle, &Opts, OutVal);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return -1;
		}
	}

	EOS_EResult EosSetRelayControlPod(EOS_HP2P Handle, int32_t Val)
	{
		if (!Handle || !g_EosApi.SetRelayControl)
			return -1;
		__try
		{
			EosP2PSetRelayControlOptions Opts{ 1, Val };
			return g_EosApi.SetRelayControl(Handle, &Opts);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return -1;
		}
	}

	void EosQueryNATTypePod(EOS_HP2P Handle)
	{
		if (!Handle || !g_EosApi.QueryNATType)
			return;
		if (g_Unloading.load(std::memory_order_acquire) || Cleaning.load(std::memory_order_acquire))
			return;
		g_EosNatQueryInFlight.fetch_add(1, std::memory_order_acq_rel);
		__try
		{
			EosP2PQueryNATTypeOptions Opts{ 1 };
			g_EosApi.QueryNATType(Handle, &Opts, nullptr, &OnEosQueryNATTypeComplete);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			int Prev = g_EosNatQueryInFlight.load(std::memory_order_acquire);
			while (Prev > 0 && !g_EosNatQueryInFlight.compare_exchange_weak(Prev, Prev - 1, std::memory_order_acq_rel))
			{
			}
		}
	}

	EOS_EResult EosGetNATTypePod(EOS_HP2P Handle, int32_t* OutNat)
	{
		if (!Handle || !OutNat || !g_EosApi.GetNATType)
			return -1;
		__try
		{
			EosP2PGetNATTypeOptions Opts{ 1 };
			return g_EosApi.GetNATType(Handle, &Opts, OutNat);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return -1;
		}
	}

	EOS_EResult EosGetPacketQueueInfoPod(EOS_HP2P Handle, EosP2PPacketQueueInfo* OutInfo)
	{
		if (!Handle || !OutInfo || !g_EosApi.GetPacketQueueInfo)
			return -1;
		__try
		{
			EosP2PGetPacketQueueInfoOptions Opts{ 1 };
			return g_EosApi.GetPacketQueueInfo(Handle, &Opts, OutInfo);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return -1;
		}
	}

	EOS_EResult EosSetPacketQueueSizePod(EOS_HP2P Handle, uint64_t InMax, uint64_t OutMax)
	{
		if (!Handle || !g_EosApi.SetPacketQueueSize)
			return -1;
		__try
		{
			EosP2PSetPacketQueueSizeOptions Opts{ 1, InMax, OutMax };
			return g_EosApi.SetPacketQueueSize(Handle, &Opts);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return -1;
		}
	}

	void EosRegisterNotificationsPod(EOS_HP2P Handle, EOS_ProductUserId LocalUser,
		EOS_NotificationId* OutEst, EOS_NotificationId* OutInt, EOS_NotificationId* OutCls)
	{
		if (OutEst) *OutEst = kEosInvalidNotificationId;
		if (OutInt) *OutInt = kEosInvalidNotificationId;
		if (OutCls) *OutCls = kEosInvalidNotificationId;
		if (!Handle || !LocalUser)
			return;
		__try
		{
			if (OutEst && g_EosApi.AddNotifyEstablished)
			{
				EosP2PAddNotifyPeerConnectionEstablishedOptions Opts{ 1, LocalUser, nullptr };
				*OutEst = g_EosApi.AddNotifyEstablished(Handle, &Opts, nullptr, &OnEosPeerConnectionEstablished);
			}
			if (OutInt && g_EosApi.AddNotifyInterrupted)
			{
				EosP2PAddNotifyPeerConnectionInterruptedOptions Opts{ 1, LocalUser, nullptr };
				*OutInt = g_EosApi.AddNotifyInterrupted(Handle, &Opts, nullptr, &OnEosPeerConnectionInterrupted);
			}
			if (OutCls && g_EosApi.AddNotifyClosed)
			{
				EosP2PAddNotifyPeerConnectionClosedOptions Opts{ 1, LocalUser, nullptr };
				*OutCls = g_EosApi.AddNotifyClosed(Handle, &Opts, nullptr, &OnEosRemoteConnectionClosed);
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	void EosRemoveNotificationsPod(EOS_HP2P Handle,
		EOS_NotificationId EstId, EOS_NotificationId IntId, EOS_NotificationId ClsId)
	{
		if (!Handle)
			return;
		__try
		{
			if (EstId != kEosInvalidNotificationId && g_EosApi.RemoveNotifyEstablished)
				g_EosApi.RemoveNotifyEstablished(Handle, EstId);
			if (IntId != kEosInvalidNotificationId && g_EosApi.RemoveNotifyInterrupted)
				g_EosApi.RemoveNotifyInterrupted(Handle, IntId);
			if (ClsId != kEosInvalidNotificationId && g_EosApi.RemoveNotifyClosed)
				g_EosApi.RemoveNotifyClosed(Handle, ClsId);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	void RemoveEosNotificationsOnGameThread()
	{
		if (g_EosRegisteredHandle)
		{
			const EOS_NotificationId EstId = g_EosNotifyEstablishedId;
			const EOS_NotificationId IntId = g_EosNotifyInterruptedId;
			const EOS_NotificationId ClsId = g_EosNotifyClosedId;
			EosRemoveNotificationsPod(g_EosRegisteredHandle, EstId, IntId, ClsId);
			if (EstId != kEosInvalidNotificationId || IntId != kEosInvalidNotificationId || ClsId != kEosInvalidNotificationId)
			{
				DX12::Log("[Network][EOS] removed P2P notifications est=%llu int=%llu cls=%llu",
					(unsigned long long)EstId,
					(unsigned long long)IntId,
					(unsigned long long)ClsId);
			}
		}
		g_EosRegisteredHandle = nullptr;
		g_EosRegisteredUserId = nullptr;
		g_EosNotifyEstablishedId = kEosInvalidNotificationId;
		g_EosNotifyInterruptedId = kEosInvalidNotificationId;
		g_EosNotifyClosedId = kEosInvalidNotificationId;
		g_EosHasActiveNotifications.store(false, std::memory_order_release);
	}

	void RestoreEosP2PConfigOnGameThread(EOS_HP2P Handle)
	{
		if (!Handle)
			return;
		if (g_EosRelayDirty)
		{
			const EOS_EResult Res = EosSetRelayControlPod(Handle, g_EosOrigRelayControl);
			DX12::Log("[Network][EOS] restored RelayControl=%d res=%d", g_EosOrigRelayControl, Res);
			g_EosRelayDirty = false;
			g_EosLastAppliedRelayControl = -1;
			g_EosActiveRelayControl.store(g_EosOrigRelayControl, std::memory_order_release);
		}
		if (g_EosQueueDirty && g_EosQueueBackedUp && g_EosOrigQueueInMax > 0 && g_EosOrigQueueOutMax > 0)
		{
			const EOS_EResult Res = EosSetPacketQueueSizePod(Handle, g_EosOrigQueueInMax, g_EosOrigQueueOutMax);
			DX12::Log("[Network][EOS] restored QueueSize in=%llu out=%llu res=%d",
				(unsigned long long)g_EosOrigQueueInMax, (unsigned long long)g_EosOrigQueueOutMax, Res);
			g_EosQueueDirty = false;
		}
		g_EosWasStabilizerActive = false;
	}

	void SyncEosP2POnGameThread(bool bEnabled, int DesiredRelayControl, bool bEnlargeQueue, bool bForceNatQuery)
	{
		ResolveEosP2PApi();
		if (!g_EosApi.bAvailable)
			return;

		EOS_HP2P Handle = g_EosP2PHandle.load(std::memory_order_acquire);
		EOS_ProductUserId LocalUser = g_EosLocalUserId.load(std::memory_order_acquire);
		if (!Handle || !LocalUser)
			return;

		if (g_EosRestoreRequested.exchange(false, std::memory_order_acq_rel) || (!bEnabled && g_EosWasStabilizerActive))
		{
			RestoreEosP2PConfigOnGameThread(Handle);
		}

		// Register connection notifications once per (Handle, LocalUser) pair
		if (g_EosRegisteredHandle != Handle || g_EosRegisteredUserId != LocalUser)
		{
			RemoveEosNotificationsOnGameThread();
			EosRegisterNotificationsPod(Handle, LocalUser,
				&g_EosNotifyEstablishedId, &g_EosNotifyInterruptedId, &g_EosNotifyClosedId);
			g_EosRegisteredHandle = Handle;
			g_EosRegisteredUserId = LocalUser;
			const bool bAnyActive =
				g_EosNotifyEstablishedId != kEosInvalidNotificationId ||
				g_EosNotifyInterruptedId != kEosInvalidNotificationId ||
				g_EosNotifyClosedId != kEosInvalidNotificationId;
			g_EosHasActiveNotifications.store(bAnyActive, std::memory_order_release);
			g_EosInitialNatQueried = false;
			DX12::Log("[Network][EOS] registered P2P notifications est=%llu int=%llu cls=%llu",
				(unsigned long long)g_EosNotifyEstablishedId,
				(unsigned long long)g_EosNotifyInterruptedId,
				(unsigned long long)g_EosNotifyClosedId);
		}

		// Backup originals once
		if (!g_EosRelayBackedUp)
		{
			int32_t OrigRc = kEosRC_AllowRelays;
			if (EosGetRelayControlPod(Handle, &OrigRc) == kEosSuccess)
			{
				g_EosOrigRelayControl = OrigRc;
				g_EosRelayBackedUp = true;
				g_EosActiveRelayControl.store(OrigRc, std::memory_order_release);
			}
		}

		if (!g_EosQueueBackedUp)
		{
			EosP2PPacketQueueInfo Info{};
			if (EosGetPacketQueueInfoPod(Handle, &Info) == kEosSuccess)
			{
				g_EosOrigQueueInMax = Info.IncomingPacketQueueMaxSizeBytes;
				g_EosOrigQueueOutMax = Info.OutgoingPacketQueueMaxSizeBytes;
				g_EosQueueBackedUp = true;
				g_EosQueueInMaxBytes.store(Info.IncomingPacketQueueMaxSizeBytes, std::memory_order_release);
				g_EosQueueOutMaxBytes.store(Info.OutgoingPacketQueueMaxSizeBytes, std::memory_order_release);
			}
		}

		// Query NAT type once initially or on explicit user refresh
		if (!g_EosInitialNatQueried || bForceNatQuery)
		{
			g_EosInitialNatQueried = true;
			EosQueryNATTypePod(Handle);
		}

		// Apply stabilizer settings when enabled
		if (bEnabled)
		{
			if (DesiredRelayControl < 0) DesiredRelayControl = kEosRC_AllowRelays;
			if (DesiredRelayControl > 2) DesiredRelayControl = kEosRC_AllowRelays;

			if (!g_EosWasStabilizerActive || g_EosLastAppliedRelayControl != DesiredRelayControl)
			{
				const EOS_EResult Res = EosSetRelayControlPod(Handle, DesiredRelayControl);
				if (Res == kEosSuccess)
				{
					g_EosLastAppliedRelayControl = DesiredRelayControl;
					g_EosRelayDirty = (DesiredRelayControl != g_EosOrigRelayControl);
					g_EosActiveRelayControl.store(DesiredRelayControl, std::memory_order_release);
				}
				DX12::Log("[Network][EOS] SetRelayControl(%d) res=%d", DesiredRelayControl, Res);
			}

			if (bEnlargeQueue)
			{
				EosP2PPacketQueueInfo CurInfo{};
				const bool bHaveInfo = (EosGetPacketQueueInfoPod(Handle, &CurInfo) == kEosSuccess);
				if (!bHaveInfo ||
					CurInfo.IncomingPacketQueueMaxSizeBytes < kEosTargetQueueSizeBytes ||
					CurInfo.OutgoingPacketQueueMaxSizeBytes < kEosTargetQueueSizeBytes)
				{
					const EOS_EResult Res = EosSetPacketQueueSizePod(Handle, kEosTargetQueueSizeBytes, kEosTargetQueueSizeBytes);
					if (Res == kEosSuccess)
						g_EosQueueDirty = true;
					DX12::Log("[Network][EOS] SetPacketQueueSize(16MB) res=%d", Res);
				}
			}
			else if (g_EosQueueDirty && g_EosQueueBackedUp && g_EosOrigQueueInMax > 0 && g_EosOrigQueueOutMax > 0)
			{
				const EOS_EResult Res = EosSetPacketQueueSizePod(Handle, g_EosOrigQueueInMax, g_EosOrigQueueOutMax);
				DX12::Log("[Network][EOS] restored QueueSize in=%llu out=%llu res=%d",
					(unsigned long long)g_EosOrigQueueInMax, (unsigned long long)g_EosOrigQueueOutMax, Res);
				g_EosQueueDirty = false;
			}

			g_EosWasStabilizerActive = true;
		}

		// Poll current telemetry values
		int32_t Nat = kEosNAT_Unknown;
		if (EosGetNATTypePod(Handle, &Nat) == kEosSuccess)
			g_EosNatType.store(Nat, std::memory_order_release);

		int32_t Rc = kEosRC_AllowRelays;
		if (EosGetRelayControlPod(Handle, &Rc) == kEosSuccess)
			g_EosActiveRelayControl.store(Rc, std::memory_order_release);

		EosP2PPacketQueueInfo Info{};
		if (EosGetPacketQueueInfoPod(Handle, &Info) == kEosSuccess)
		{
			g_EosQueueInMaxBytes.store(Info.IncomingPacketQueueMaxSizeBytes, std::memory_order_release);
			g_EosQueueOutMaxBytes.store(Info.OutgoingPacketQueueMaxSizeBytes, std::memory_order_release);
		}
	}

	// ---- WinSock UDP peer capture + async WinHTTP GeoIP ----
	struct WsaBufMin
	{
		ULONG len;
		char* buf;
	};

	struct WsHookScope
	{
		WsHookScope() { g_WsSendHookCount.fetch_add(1, std::memory_order_acq_rel); }
		~WsHookScope() { g_WsSendHookCount.fetch_sub(1, std::memory_order_acq_rel); }
	};

	using tSendTo = int(WINAPI*)(UINT_PTR s, const char* buf, int len, int flags, const void* to, int tolen);
	using tWSASendTo = int(WINAPI*)(UINT_PTR s, void* lpBuffers, DWORD dwBufferCount, DWORD* lpNumberOfBytesSent,
		DWORD dwFlags, const void* lpTo, int iTolen, void* lpOverlapped, void* lpCompletionRoutine);
	tSendTo oSendTo = nullptr;
	tWSASendTo oWSASendTo = nullptr;

	struct SockAddrInMin
	{
		uint16_t sin_family;
		uint16_t sin_port;
		uint8_t  sin_addr[4];
		uint8_t  sin_zero[8];
	};

	struct SockAddrIn6Min
	{
		uint16_t sin6_family;
		uint16_t sin6_port;
		uint32_t sin6_flowinfo;
		uint8_t  sin6_addr[16];
		uint32_t sin6_scope_id;
	};

	struct PeerSlot
	{
		uint32_t IpHost = 0; // a<<24 | b<<16 | c<<8 | d
		uint16_t Port = 0;
		uint32_t CurWinPkts = 0;
		uint64_t CurWinBytes = 0;
		uint32_t PrevWinPkts = 0;
		uint64_t PrevWinBytes = 0;
		uint64_t WinStartMs = 0;
		uint64_t LastMs = 0;
	};

	constexpr int kMaxPeerSlots = 16;
	std::atomic<bool> g_TrackUdpPeers{ false };
	std::atomic_flag g_PeerTableLock = ATOMIC_FLAG_INIT;
	PeerSlot g_PeerSlots[kMaxPeerSlots] = {};
	uint32_t g_StickyPeerIp = 0;
	uint16_t g_StickyPeerPort = 0;
	uint64_t g_StickyPeerLastActiveMs = 0;
	uint32_t g_CandidatePeerIp = 0;
	uint16_t g_CandidatePeerPort = 0;
	uint64_t g_CandidateSinceMs = 0;

	struct GeoIpRecord
	{
		bool bResolved = false;
		bool bFailed = false;
		std::string Country;
		std::string CountryCode;
		std::string City;
		std::string Isp;
		bool bLikelyRelay = false;
	};

	std::mutex g_GeoWorkerMutex;
	std::condition_variable g_GeoWorkerCv;
	std::thread g_GeoWorkerThread;
	std::atomic<bool> g_GeoWorkerStop{ false };
	bool g_GeoWorkerStarted = false;
	std::unordered_map<std::string, GeoIpRecord> g_GeoIpCache;
	std::unordered_map<std::string, bool> g_GeoInFlight;
	std::queue<std::string> g_GeoPendingQueue;

	std::string g_CachedEosHostRegion;
	uint64_t g_LastEosRegionQueryMs = 0;

	bool IsPublicIpv4(uint8_t a, uint8_t b)
	{
		if (a == 0 || a == 10 || a == 127 || a >= 224)
			return false;
		if (a == 100 && b >= 64 && b <= 127)
			return false;
		if (a == 169 && b == 254)
			return false;
		if (a == 172 && b >= 16 && b <= 31)
			return false;
		if (a == 192 && b == 168)
			return false;
		return true;
	}

	void RecordPeerSockAddr(const void* To, int ToLen, int Bytes)
	{
		if (!To || ToLen < 16)
			return;

		uint8_t a = 0, b = 0, c = 0, d = 0;
		uint16_t Port = 0;

		const auto* Base = static_cast<const uint8_t*>(To);
		const uint16_t Family = *reinterpret_cast<const uint16_t*>(Base);
		if (Family == 2 && ToLen >= 16) // AF_INET
		{
			const auto* In4 = reinterpret_cast<const SockAddrInMin*>(Base);
			a = In4->sin_addr[0];
			b = In4->sin_addr[1];
			c = In4->sin_addr[2];
			d = In4->sin_addr[3];
			Port = static_cast<uint16_t>(((In4->sin_port & 0xFF) << 8) | ((In4->sin_port >> 8) & 0xFF));
		}
		else if (Family == 23 && ToLen >= 28) // AF_INET6 (IPv4-mapped ::ffff:a.b.c.d)
		{
			const auto* In6 = reinterpret_cast<const SockAddrIn6Min*>(Base);
			bool bMapped = true;
			for (int i = 0; i < 10; ++i)
			{
				if (In6->sin6_addr[i] != 0)
				{
					bMapped = false;
					break;
				}
			}
			if (!bMapped || In6->sin6_addr[10] != 0xFF || In6->sin6_addr[11] != 0xFF)
				return;
			a = In6->sin6_addr[12];
			b = In6->sin6_addr[13];
			c = In6->sin6_addr[14];
			d = In6->sin6_addr[15];
			Port = static_cast<uint16_t>(((In6->sin6_port & 0xFF) << 8) | ((In6->sin6_port >> 8) & 0xFF));
		}
		else
		{
			return;
		}

		if (Port == 0 || Port == 53 || Port == 80 || Port == 443 || Port == 123)
			return;
		if (!IsPublicIpv4(a, b))
			return;

		const uint32_t IpHost = (static_cast<uint32_t>(a) << 24) |
			(static_cast<uint32_t>(b) << 16) |
			(static_cast<uint32_t>(c) << 8) |
			static_cast<uint32_t>(d);
		const uint64_t NowMs = GetTickCount64();

		// Non-blocking spin acquire (very short critical section, zero allocations)
		if (g_PeerTableLock.test_and_set(std::memory_order_acquire))
			return;

		int EmptyIdx = -1;
		int OldestIdx = 0;
		uint64_t OldestMs = g_PeerSlots[0].LastMs;
		bool bFound = false;

		const uint32_t AddBytes = (Bytes > 0) ? static_cast<uint32_t>(Bytes) : 0u;
		for (int i = 0; i < kMaxPeerSlots; ++i)
		{
			PeerSlot& S = g_PeerSlots[i];
			if (S.IpHost == IpHost && S.Port == Port)
			{
				if (NowMs < S.WinStartMs || (NowMs - S.WinStartMs) >= 4000)
				{
					S.PrevWinPkts = 0;
					S.PrevWinBytes = 0;
					S.CurWinPkts = 1;
					S.CurWinBytes = AddBytes;
					S.WinStartMs = NowMs;
				}
				else if ((NowMs - S.WinStartMs) >= 2000)
				{
					S.PrevWinPkts = S.CurWinPkts;
					S.PrevWinBytes = S.CurWinBytes;
					S.CurWinPkts = 1;
					S.CurWinBytes = AddBytes;
					S.WinStartMs = NowMs;
				}
				else
				{
					++S.CurWinPkts;
					S.CurWinBytes += AddBytes;
				}
				S.LastMs = NowMs;
				bFound = true;
				break;
			}
			if (S.IpHost == 0 && EmptyIdx < 0)
				EmptyIdx = i;
			if (S.LastMs < OldestMs)
			{
				OldestMs = S.LastMs;
				OldestIdx = i;
			}
		}

		if (!bFound)
		{
			const int TargetIdx = (EmptyIdx >= 0) ? EmptyIdx : OldestIdx;
			g_PeerSlots[TargetIdx] = PeerSlot{};
			g_PeerSlots[TargetIdx].IpHost = IpHost;
			g_PeerSlots[TargetIdx].Port = Port;
			g_PeerSlots[TargetIdx].CurWinPkts = 1;
			g_PeerSlots[TargetIdx].CurWinBytes = AddBytes;
			g_PeerSlots[TargetIdx].WinStartMs = NowMs;
			g_PeerSlots[TargetIdx].LastMs = NowMs;
		}

		g_PeerTableLock.clear(std::memory_order_release);
	}

	void ClearPeerTable()
	{
		while (g_PeerTableLock.test_and_set(std::memory_order_acquire)) {}
		for (int i = 0; i < kMaxPeerSlots; ++i)
			g_PeerSlots[i] = PeerSlot{};
		g_StickyPeerIp = 0;
		g_StickyPeerPort = 0;
		g_StickyPeerLastActiveMs = 0;
		g_CandidatePeerIp = 0;
		g_CandidatePeerPort = 0;
		g_CandidateSinceMs = 0;
		g_PeerTableLock.clear(std::memory_order_release);
	}

	bool GetDominantPeer(uint64_t NowMs, std::string& OutIp, uint16_t& OutPort)
	{
		OutIp.clear();
		OutPort = 0;
		uint32_t BestIp = 0;
		uint16_t BestPort = 0;
		uint32_t BestPkts = 0;
		uint64_t BestBytes = 0;
		uint64_t BestLastMs = 0;

		uint32_t StickyPkts = 0;
		uint64_t StickyBytes = 0;

		uint32_t ChosenIp = 0;
		uint16_t ChosenPort = 0;

		while (g_PeerTableLock.test_and_set(std::memory_order_acquire)) {}
		for (int i = 0; i < kMaxPeerSlots; ++i)
		{
			const PeerSlot& S = g_PeerSlots[i];
			if (S.IpHost == 0 || NowMs < S.LastMs || (NowMs - S.LastMs) > 4500)
				continue;

			uint32_t RecentPkts = 0;
			uint64_t RecentBytes = 0;
			const uint64_t WinAge = (NowMs >= S.WinStartMs) ? (NowMs - S.WinStartMs) : 4000;
			if (WinAge < 2000)
			{
				RecentPkts = S.CurWinPkts + S.PrevWinPkts;
				RecentBytes = S.CurWinBytes + S.PrevWinBytes;
			}
			else if (WinAge < 4000)
			{
				RecentPkts = S.CurWinPkts;
				RecentBytes = S.CurWinBytes;
			}

			if (g_StickyPeerIp != 0 && S.IpHost == g_StickyPeerIp && S.Port == g_StickyPeerPort)
			{
				StickyPkts = RecentPkts;
				StickyBytes = RecentBytes;
			}

			if (RecentPkts < 3)
				continue;

			if (RecentBytes > BestBytes ||
				(RecentBytes == BestBytes && RecentPkts > BestPkts) ||
				(RecentBytes == BestBytes && RecentPkts == BestPkts && S.LastMs > BestLastMs))
			{
				BestIp = S.IpHost;
				BestPort = S.Port;
				BestPkts = RecentPkts;
				BestBytes = RecentBytes;
				BestLastMs = S.LastMs;
			}
		}

		// Hysteresis + hold-last to prevent flickering between peers or across brief stalls
		if (g_StickyPeerIp == 0)
		{
			if (BestIp != 0)
			{
				g_StickyPeerIp = BestIp;
				g_StickyPeerPort = BestPort;
				g_StickyPeerLastActiveMs = NowMs;
				g_CandidatePeerIp = 0;
				g_CandidatePeerPort = 0;
				g_CandidateSinceMs = 0;
			}
		}
		else if (BestIp == g_StickyPeerIp && BestPort == g_StickyPeerPort)
		{
			g_StickyPeerLastActiveMs = NowMs;
			g_CandidatePeerIp = 0;
			g_CandidatePeerPort = 0;
			g_CandidateSinceMs = 0;
		}
		else if (BestIp != 0)
		{
			if (StickyPkts >= 2)
			{
				g_StickyPeerLastActiveMs = NowMs;
				const bool bStrongLead = (BestBytes > StickyBytes + (StickyBytes / 2));
				if (bStrongLead)
				{
					if (g_CandidatePeerIp == BestIp && g_CandidatePeerPort == BestPort)
					{
						if (NowMs >= g_CandidateSinceMs && (NowMs - g_CandidateSinceMs) >= 1500)
						{
							g_StickyPeerIp = BestIp;
							g_StickyPeerPort = BestPort;
							g_StickyPeerLastActiveMs = NowMs;
							g_CandidatePeerIp = 0;
							g_CandidatePeerPort = 0;
							g_CandidateSinceMs = 0;
						}
					}
					else
					{
						g_CandidatePeerIp = BestIp;
						g_CandidatePeerPort = BestPort;
						g_CandidateSinceMs = NowMs;
					}
				}
				else
				{
					g_CandidatePeerIp = 0;
					g_CandidatePeerPort = 0;
					g_CandidateSinceMs = 0;
				}
			}
			else
			{
				// Sticky peer has gone quiet; allow quicker switch once new candidate leads for >= 500 ms
				if (g_CandidatePeerIp == BestIp && g_CandidatePeerPort == BestPort)
				{
					if (NowMs >= g_CandidateSinceMs && (NowMs - g_CandidateSinceMs) >= 500)
					{
						g_StickyPeerIp = BestIp;
						g_StickyPeerPort = BestPort;
						g_StickyPeerLastActiveMs = NowMs;
						g_CandidatePeerIp = 0;
						g_CandidatePeerPort = 0;
						g_CandidateSinceMs = 0;
					}
				}
				else
				{
					g_CandidatePeerIp = BestIp;
					g_CandidatePeerPort = BestPort;
					g_CandidateSinceMs = NowMs;
				}
			}
		}
		else
		{
			// No active candidate meeting threshold; hold last sticky peer for up to 6s
			g_CandidatePeerIp = 0;
			g_CandidatePeerPort = 0;
			g_CandidateSinceMs = 0;
			if (NowMs < g_StickyPeerLastActiveMs || (NowMs - g_StickyPeerLastActiveMs) > 6000)
			{
				g_StickyPeerIp = 0;
				g_StickyPeerPort = 0;
				g_StickyPeerLastActiveMs = 0;
			}
		}

		ChosenIp = g_StickyPeerIp;
		ChosenPort = g_StickyPeerPort;
		g_PeerTableLock.clear(std::memory_order_release);

		if (ChosenIp == 0)
			return false;

		char Buf[32] = {};
		snprintf(Buf, sizeof(Buf), "%u.%u.%u.%u",
			(ChosenIp >> 24) & 0xFF,
			(ChosenIp >> 16) & 0xFF,
			(ChosenIp >> 8) & 0xFF,
			ChosenIp & 0xFF);
		OutIp = Buf;
		OutPort = ChosenPort;
		return true;
	}

	int WINAPI hkSendTo(UINT_PTR s, const char* buf, int len, int flags, const void* to, int tolen)
	{
		WsHookScope Scope;
		if (g_TrackUdpPeers.load(std::memory_order_relaxed) && !g_Unloading.load(std::memory_order_relaxed) && !Cleaning.load(std::memory_order_relaxed) && to && tolen >= 16)
			RecordPeerSockAddr(to, tolen, (len > 0) ? len : 0);
		return oSendTo ? oSendTo(s, buf, len, flags, to, tolen) : -1;
	}

	int WINAPI hkWSASendTo(UINT_PTR s, void* lpBuffers, DWORD dwBufferCount, DWORD* lpNumberOfBytesSent,
		DWORD dwFlags, const void* lpTo, int iTolen, void* lpOverlapped, void* lpCompletionRoutine)
	{
		WsHookScope Scope;
		if (g_TrackUdpPeers.load(std::memory_order_relaxed) && !g_Unloading.load(std::memory_order_relaxed) && !Cleaning.load(std::memory_order_relaxed) && lpTo && iTolen >= 16)
		{
			int TotalBytes = 0;
			if (lpBuffers && dwBufferCount > 0)
			{
				const auto* Bufs = static_cast<const WsaBufMin*>(lpBuffers);
				const DWORD Cap = (dwBufferCount < 8) ? dwBufferCount : 8;
				for (DWORD i = 0; i < Cap; ++i)
					TotalBytes += static_cast<int>(Bufs[i].len);
			}
			RecordPeerSockAddr(lpTo, iTolen, TotalBytes);
		}
		return oWSASendTo ? oWSASendTo(s, lpBuffers, dwBufferCount, lpNumberOfBytesSent, dwFlags, lpTo, iTolen, lpOverlapped, lpCompletionRoutine) : -1;
	}

	void AppendUtf8Codepoint(std::string& Out, uint32_t Cp)
	{
		if (Cp <= 0x7F)
		{
			Out.push_back(static_cast<char>(Cp));
		}
		else if (Cp <= 0x7FF)
		{
			Out.push_back(static_cast<char>(0xC0 | (Cp >> 6)));
			Out.push_back(static_cast<char>(0x80 | (Cp & 0x3F)));
		}
		else if (Cp <= 0xFFFF)
		{
			Out.push_back(static_cast<char>(0xE0 | (Cp >> 12)));
			Out.push_back(static_cast<char>(0x80 | ((Cp >> 6) & 0x3F)));
			Out.push_back(static_cast<char>(0x80 | (Cp & 0x3F)));
		}
	}

	std::string ExtractJsonString(const std::string& Json, const char* Key)
	{
		std::string Pattern = "\"";
		Pattern += Key;
		Pattern += "\"";
		size_t Pos = Json.find(Pattern);
		if (Pos == std::string::npos)
			return std::string();
		Pos = Json.find(':', Pos + Pattern.size());
		if (Pos == std::string::npos)
			return std::string();
		Pos = Json.find_first_not_of(" \t\r\n", Pos + 1);
		if (Pos == std::string::npos || Json[Pos] != '"')
			return std::string();
		++Pos;

		std::string Out;
		while (Pos < Json.size())
		{
			char C = Json[Pos++];
			if (C == '"')
				break;
			if (C == '\\' && Pos < Json.size())
			{
				char Esc = Json[Pos++];
				if (Esc == '"' || Esc == '\\' || Esc == '/')
				{
					Out.push_back(Esc);
				}
				else if (Esc == 'u' && Pos + 4 <= Json.size())
				{
					uint32_t Cp = 0;
					bool bHexOk = true;
					for (int i = 0; i < 4; ++i)
					{
						char H = Json[Pos + i];
						Cp <<= 4;
						if (H >= '0' && H <= '9') Cp |= static_cast<uint32_t>(H - '0');
						else if (H >= 'a' && H <= 'f') Cp |= static_cast<uint32_t>(H - 'a' + 10);
						else if (H >= 'A' && H <= 'F') Cp |= static_cast<uint32_t>(H - 'A' + 10);
						else { bHexOk = false; break; }
					}
					if (bHexOk)
					{
						Pos += 4;
						AppendUtf8Codepoint(Out, Cp);
					}
				}
			}
			else
			{
				Out.push_back(C);
			}
		}
		return Out;
	}

	bool IsLikelyRelayIsp(const std::string& Isp, const std::string& Org)
	{
		std::string Lower = Isp + " " + Org;
		std::transform(Lower.begin(), Lower.end(), Lower.begin(), [](unsigned char Ch) { return static_cast<char>(std::tolower(Ch)); });
		static const char* kRelayKeywords[] = {
			"amazon", "aws", "epic", "valve", "steam", "google", "microsoft", "azure",
			"cloudflare", "akamai", "zenlayer", "tencent", "alibaba", "digitalocean",
			"ovh", "hetzner", "linode", "vultr"
		};
		for (const char* Kw : kRelayKeywords)
		{
			if (Lower.find(Kw) != std::string::npos)
				return true;
		}
		return false;
	}

	bool HttpGetString(const wchar_t* Host, INTERNET_PORT Port, const wchar_t* Path, bool bHttps, std::string& OutBody)
	{
		OutBody.clear();
		HINTERNET hSession = WinHttpOpen(L"ReadyOrNotEnhanced/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
		if (!hSession)
			return false;

		WinHttpSetTimeouts(hSession, 3000, 3000, 3000, 3000);
		HINTERNET hConnect = WinHttpConnect(hSession, Host, Port, 0);
		if (!hConnect)
		{
			WinHttpCloseHandle(hSession);
			return false;
		}

		HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", Path, nullptr, WINHTTP_NO_REFERER,
			WINHTTP_DEFAULT_ACCEPT_TYPES, bHttps ? WINHTTP_FLAG_SECURE : 0);
		if (!hRequest)
		{
			WinHttpCloseHandle(hConnect);
			WinHttpCloseHandle(hSession);
			return false;
		}

		bool bOk = false;
		if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
			WinHttpReceiveResponse(hRequest, nullptr))
		{
			DWORD StatusCode = 0;
			DWORD Size = sizeof(StatusCode);
			if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
				WINHTTP_HEADER_NAME_BY_INDEX, &StatusCode, &Size, WINHTTP_NO_HEADER_INDEX) && StatusCode == 200)
			{
				DWORD Avail = 0;
				while (WinHttpQueryDataAvailable(hRequest, &Avail) && Avail > 0)
				{
					if (OutBody.size() + Avail > 65536)
						break;
					const size_t OldSize = OutBody.size();
					OutBody.resize(OldSize + Avail);
					DWORD Read = 0;
					if (!WinHttpReadData(hRequest, OutBody.data() + OldSize, Avail, &Read))
					{
						OutBody.resize(OldSize);
						break;
					}
					OutBody.resize(OldSize + Read);
				}
				bOk = !OutBody.empty();
			}
		}

		WinHttpCloseHandle(hRequest);
		WinHttpCloseHandle(hConnect);
		WinHttpCloseHandle(hSession);
		return bOk;
	}

	GeoIpRecord QueryGeoIpOnline(const std::string& Ip)
	{
		GeoIpRecord Rec;
		std::wstring WIp(Ip.begin(), Ip.end());
		const bool bZh = (Localization::CurrentLanguage == Language::Chinese);

		// Primary: ip-api.com (HTTP, supports lang=zh-CN and returns raw UTF-8)
		std::wstring Path1 = L"/json/" + WIp + L"?fields=status,country,countryCode,regionName,city,isp,org&lang=" + (bZh ? L"zh-CN" : L"en");
		std::string Body;
		if (HttpGetString(L"ip-api.com", 80, Path1.c_str(), false, Body))
		{
			const std::string Status = ExtractJsonString(Body, "status");
			if (Status == "success")
			{
				Rec.bResolved = true;
				Rec.Country = ExtractJsonString(Body, "country");
				Rec.CountryCode = ExtractJsonString(Body, "countryCode");
				Rec.City = ExtractJsonString(Body, "city");
				Rec.Isp = ExtractJsonString(Body, "isp");
				const std::string Org = ExtractJsonString(Body, "org");
				Rec.bLikelyRelay = IsLikelyRelayIsp(Rec.Isp, Org);
				return Rec;
			}
		}

		// Fallback: ipwho.is (HTTPS)
		std::wstring Path2 = L"/" + WIp;
		if (HttpGetString(L"ipwho.is", 443, Path2.c_str(), true, Body))
		{
			if (Body.find("\"success\":true") != std::string::npos || Body.find("\"success\": true") != std::string::npos)
			{
				Rec.bResolved = true;
				Rec.Country = ExtractJsonString(Body, "country");
				Rec.CountryCode = ExtractJsonString(Body, "country_code");
				Rec.City = ExtractJsonString(Body, "city");
				Rec.Isp = ExtractJsonString(Body, "isp");
				const std::string Org = ExtractJsonString(Body, "org");
				Rec.bLikelyRelay = IsLikelyRelayIsp(Rec.Isp, Org);
				return Rec;
			}
		}

		Rec.bFailed = true;
		return Rec;
	}

	void GeoIpWorkerLoop()
	{
		while (true)
		{
			std::string Ip;
			{
				std::unique_lock<std::mutex> Lock(g_GeoWorkerMutex);
				g_GeoWorkerCv.wait(Lock, []()
				{
					return g_GeoWorkerStop.load(std::memory_order_acquire) || !g_GeoPendingQueue.empty();
				});

				if (g_GeoWorkerStop.load(std::memory_order_acquire))
					break;

				Ip = std::move(g_GeoPendingQueue.front());
				g_GeoPendingQueue.pop();
			}

			if (g_GeoWorkerStop.load(std::memory_order_acquire))
				break;

			GeoIpRecord Rec = QueryGeoIpOnline(Ip);
			{
				std::lock_guard<std::mutex> Lock(g_GeoWorkerMutex);
				g_GeoInFlight.erase(Ip);
				g_GeoIpCache[Ip] = Rec;
			}

			if (Rec.bResolved)
			{
				DX12::Log("[Network][GeoIP] ip=%s country=%s(%s) city=%s isp=%s relay=%d",
					Ip.c_str(), Rec.Country.c_str(), Rec.CountryCode.c_str(), Rec.City.c_str(), Rec.Isp.c_str(), (int)Rec.bLikelyRelay);
			}
			else
			{
				DX12::Log("[Network][GeoIP] lookup failed for ip=%s", Ip.c_str());
			}
		}
	}

	void EnsureGeoWorkerStarted()
	{
		std::lock_guard<std::mutex> Lock(g_GeoWorkerMutex);
		if (!g_GeoWorkerStarted && !g_GeoWorkerStop.load(std::memory_order_acquire))
		{
			g_GeoWorkerStarted = true;
			g_GeoWorkerThread = std::thread(GeoIpWorkerLoop);
		}
	}

	bool LookupOrEnqueueGeoIp(const std::string& Ip, GeoIpRecord& OutRec, bool& OutPending)
	{
		OutPending = false;
		if (Ip.empty())
			return false;

		{
			std::lock_guard<std::mutex> Lock(g_GeoWorkerMutex);
			const auto It = g_GeoIpCache.find(Ip);
			if (It != g_GeoIpCache.end())
			{
				OutRec = It->second;
				return It->second.bResolved;
			}
			if (g_GeoInFlight.find(Ip) == g_GeoInFlight.end() && !g_GeoWorkerStop.load(std::memory_order_acquire))
			{
				g_GeoInFlight[Ip] = true;
				g_GeoPendingQueue.push(Ip);
				OutPending = true;
			}
			else
			{
				OutPending = true;
			}
		}

		EnsureGeoWorkerStarted();
		g_GeoWorkerCv.notify_one();
		return false;
	}

	bool IsValidUObjectPod(const UObject* Obj);

	UEOSMultiplayerSubsystem* GetEosSubsystemPod(UWorld* LiveWorld)
	{
		if (!LiveWorld)
			return nullptr;
		__try
		{
			if (!IsValidUObjectPod(LiveWorld))
				return nullptr;
			UClass* EosClass = UEOSMultiplayerSubsystem::StaticClass();
			if (!EosClass)
				return nullptr;
			UGameInstanceSubsystem* Sub = USubsystemBlueprintLibrary::GetGameInstanceSubsystem(LiveWorld, EosClass);
			if (!Sub || !IsValidUObjectPod(Sub) || !Sub->IsA(EosClass))
				return nullptr;
			return static_cast<UEOSMultiplayerSubsystem*>(Sub);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return nullptr;
		}
	}

	std::string ReadEosHostRegionSafe(UWorld* LiveWorld)
	{
		UEOSMultiplayerSubsystem* Sub = GetEosSubsystemPod(LiveWorld);
		if (!Sub)
			return std::string();
		try
		{
			FString Region = Sub->GetHostRegion();
			if (Region.IsValid())
				return Region.ToString();
		}
		catch (...)
		{
		}
		return std::string();
	}

	int GatherRoomPlayerStatesPod(AGameStateBase* GS, APlayerState** OutStates, int MaxOut)
	{
		if (!GS || !OutStates || MaxOut <= 0)
			return 0;
		int Count = 0;
		__try
		{
			if (!IsValidUObjectPod(GS))
				return 0;
			const int32 NumPlayers = GS->PlayerArray.Num();
			if (NumPlayers <= 0 || NumPlayers > 64)
				return 0;
			for (int32 i = 0; i < NumPlayers && Count < MaxOut; ++i)
			{
				APlayerState* PS = GS->PlayerArray[i];
				if (!PS || !IsValidUObjectPod(PS))
					continue;
				if (PS->IsABot())
					continue;
				OutStates[Count++] = PS;
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
		return Count;
	}

	APawn* GetLocalPawnPod(APlayerController* LocalPC)
	{
		if (!LocalPC)
			return nullptr;
		__try
		{
			if (!IsValidUObjectPod(LocalPC))
				return nullptr;
			if (LocalPC->AcknowledgedPawn && IsValidUObjectPod(LocalPC->AcknowledgedPawn))
				return LocalPC->AcknowledgedPawn;
			if (LocalPC->Pawn && IsValidUObjectPod(LocalPC->Pawn))
				return LocalPC->Pawn;
			return nullptr;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return nullptr;
		}
	}

	bool ReadPlayerStateInfoPod(
		APlayerState* PS,
		APlayerController* LocalPC,
		AGameStateBase* GS,
		APawn* LocalPawn,
		float* OutPingMs,
		bool* OutIsLocal,
		bool* OutIsHost,
		bool* OutIsDead,
		bool* OutSpectatingMe)
	{
		if (OutPingMs) *OutPingMs = 0.0f;
		if (OutIsLocal) *OutIsLocal = false;
		if (OutIsHost) *OutIsHost = false;
		if (OutIsDead) *OutIsDead = false;
		if (OutSpectatingMe) *OutSpectatingMe = false;
		if (!PS)
			return false;
		__try
		{
			if (!IsValidUObjectPod(PS))
				return false;

			float Ping = PS->GetPingInMilliseconds();
			if (!std::isfinite(Ping) || Ping <= 0.0f || Ping > 10000.0f)
			{
				const uint8 Compressed = PS->GetCompressedPing();
				if (Compressed > 0)
					Ping = static_cast<float>(Compressed) * 4.0f;
				else
					Ping = 0.0f;
			}

			const bool bIsLocal = (LocalPC && IsValidUObjectPod(LocalPC) && LocalPC->PlayerState == PS);
			UClass* RonPSClass = AReadyOrNotPlayerState::StaticClass();
			UClass* RonGSClass = AReadyOrNotGameState::StaticClass();
			UClass* RonCharClass = AReadyOrNotCharacter::StaticClass();
			UClass* SpectateClass = ASpectatePawn::StaticClass();
			UClass* BaseSpecClass = ASpectatorPawn::StaticClass();
			UClass* PCClass = APlayerController::StaticClass();

			bool bIsHost = false;
			AReadyOrNotPlayerState* RonPS = nullptr;
			if (RonPSClass && PS->IsA(RonPSClass))
			{
				RonPS = static_cast<AReadyOrNotPlayerState*>(PS);
				bIsHost = RonPS->bHosting;
			}

			bool bIsDead = false;
			bool bIsSpectating = (PS->bIsSpectator != 0);
			APawn* Pawn = PS->PawnPrivate;
			if (Pawn && IsValidUObjectPod(Pawn))
			{
				if ((SpectateClass && Pawn->IsA(SpectateClass)) || (BaseSpecClass && Pawn->IsA(BaseSpecClass)))
				{
					bIsDead = true;
					bIsSpectating = true;
				}
				else if (RonCharClass && Pawn->IsA(RonCharClass))
				{
					if (static_cast<AReadyOrNotCharacter*>(Pawn)->IsDeadOrUnconscious())
						bIsDead = true;
				}
			}
			else
			{
				if (bIsSpectating)
				{
					bIsDead = true;
				}
				else if (RonPS && RonPS->LastCharacter && IsValidUObjectPod(RonPS->LastCharacter))
				{
					if (RonPS->LastCharacter->IsDeadOrUnconscious())
						bIsDead = true;
				}
			}

			bool bSpectatingMe = false;
			if (!bIsLocal && LocalPawn && IsValidUObjectPod(LocalPawn) && (bIsSpectating || bIsDead))
			{
				AReadyOrNotGameState* RonGS = (GS && IsValidUObjectPod(GS) && RonGSClass && GS->IsA(RonGSClass))
					? static_cast<AReadyOrNotGameState*>(GS)
					: nullptr;

				ASpectatePawn* SpectPawn = nullptr;
				if (Pawn && IsValidUObjectPod(Pawn) && SpectateClass && Pawn->IsA(SpectateClass))
				{
					SpectPawn = static_cast<ASpectatePawn*>(Pawn);
				}
				else if (RonGS)
				{
					const int32 NumSpec = RonGS->SpectatePawns.Num();
					if (NumSpec > 0 && NumSpec <= 32)
					{
						for (int32 s = 0; s < NumSpec; ++s)
						{
							ASpectatePawn* SP = RonGS->SpectatePawns[s];
							if (SP && IsValidUObjectPod(SP) && SP->PlayerState == PS)
							{
								SpectPawn = SP;
								break;
							}
						}
					}
				}

				// Check 1: Direct ViewTarget on ASpectatePawn
				if (SpectPawn && SpectPawn->CurrentViewTarget == LocalPawn)
				{
					bSpectatingMe = true;
				}

				// Check 2: Host-side APlayerController::GetViewTarget()
				if (!bSpectatingMe)
				{
					AController* Ctrl = (SpectPawn && SpectPawn->Controller && IsValidUObjectPod(SpectPawn->Controller))
						? SpectPawn->Controller
						: nullptr;
					if (!Ctrl)
					{
						AActor* OwnerActor = PS->GetOwner();
						if (OwnerActor && IsValidUObjectPod(OwnerActor) && PCClass && OwnerActor->IsA(PCClass))
							Ctrl = static_cast<AController*>(OwnerActor);
					}
					if (Ctrl && IsValidUObjectPod(Ctrl) && Ctrl != LocalPC && PCClass && Ctrl->IsA(PCClass))
					{
						if (static_cast<APlayerController*>(Ctrl)->GetViewTarget() == LocalPawn)
							bSpectatingMe = true;
					}
				}

				// Check 3: Replicated attachment or tight proximity fallback on Client
				if (!bSpectatingMe && SpectPawn)
				{
					if (SpectPawn->GetAttachParentActor() == LocalPawn)
					{
						bSpectatingMe = true;
					}
					else
					{
						const FVector SpecLoc = SpectPawn->K2_GetActorLocation();
						const FVector MyLoc = LocalPawn->K2_GetActorLocation();
						const double Dx = SpecLoc.X - MyLoc.X;
						const double Dy = SpecLoc.Y - MyLoc.Y;
						const double Dz = SpecLoc.Z - MyLoc.Z;
						const double MyDistSq = Dx * Dx + Dy * Dy + Dz * Dz;
						if (MyDistSq < (150.0 * 150.0))
						{
							bool bLocalIsClosest = true;
							if (RonGS)
							{
								const int32 NumChars = RonGS->AllPlayerCharacters.Num();
								if (NumChars > 0 && NumChars <= 32)
								{
									for (int32 c = 0; c < NumChars; ++c)
									{
										APlayerCharacter* Other = RonGS->AllPlayerCharacters[c];
										if (!Other || Other == LocalPawn || !IsValidUObjectPod(Other))
											continue;
										if (Other->IsDeadOrUnconscious())
											continue;
										const FVector OtherLoc = Other->K2_GetActorLocation();
										const double OdX = SpecLoc.X - OtherLoc.X;
										const double OdY = SpecLoc.Y - OtherLoc.Y;
										const double OdZ = SpecLoc.Z - OtherLoc.Z;
										if ((OdX * OdX + OdY * OdY + OdZ * OdZ) <= MyDistSq)
										{
											bLocalIsClosest = false;
											break;
										}
									}
								}
							}
							if (bLocalIsClosest)
								bSpectatingMe = true;
						}
					}
				}
			}

			if (OutPingMs) *OutPingMs = Ping;
			if (OutIsLocal) *OutIsLocal = bIsLocal;
			if (OutIsHost) *OutIsHost = bIsHost;
			if (OutIsDead) *OutIsDead = bIsDead;
			if (OutSpectatingMe) *OutSpectatingMe = bSpectatingMe;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	std::string ReadPlayerStateNameSafe(APlayerState* PS)
	{
		if (!PS || !IsValidUObjectPod(PS))
			return std::string();
		try
		{
			FString Name = PS->GetPlayerName();
			if (Name.IsValid())
				return Name.ToString();
		}
		catch (...)
		{
		}
		return std::string();
	}

	std::mutex g_NetTelemetryMutex;
	NetworkTelemetrySnapshot g_NetTelemetry;

	NetworkApplySignature g_LastApplySig;
	UWorld* g_LastObservedWorld = nullptr;
	uint64_t g_LastUpdateMs = 0;
	uint64_t g_LastScanMs = 0;
	bool g_WasStabilizerEnabled = false;
	bool g_WasHighPingSmoothing = false;

	UNetConnection* g_LastTrackedServerConn = nullptr;
	double g_LastObservedRxTime = -1.0;
	uint64_t g_LastRxAdvanceMs = 0;

	SteamNetUtilsApi g_SteamApi;
	std::atomic<bool> g_SteamPopRefreshRequested{ false };
	uint64_t g_LastSteamPopQueryMs = 0;
	bool g_SteamUtilsAvailable = false;
	int g_SteamRelayStatus = 0;
	bool g_SteamIceApplied = false;
	bool g_SteamConfigDirty = false;
	std::string g_ActiveSteamCluster;
	std::vector<SteamPopEntry> g_CachedTopSteamPops;
	UNetDriver* g_LastLoggedDriver = nullptr;
	bool g_LastLoggedStabilized = false;
	bool g_LoggedInitialSteamPops = false;

	void ResolveSteamNetUtilsApi()
	{
		if (g_SteamApi.bResolved)
			return;

		HMODULE hSteam = GetModuleHandleA("steam_api64.dll");
		if (!hSteam)
			return;

		g_SteamApi.bResolved = true;
		g_SteamApi.GetNetUtils = reinterpret_cast<tSteamGetNetUtils>(GetProcAddress(hSteam, "SteamAPI_SteamNetworkingUtils_SteamAPI_v004"));
		g_SteamApi.InitRelay = reinterpret_cast<tSteamInitRelay>(GetProcAddress(hSteam, "SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess"));
		g_SteamApi.CheckPing = reinterpret_cast<tSteamCheckPing>(GetProcAddress(hSteam, "SteamAPI_ISteamNetworkingUtils_CheckPingDataUpToDate"));
		g_SteamApi.GetRelayStatus = reinterpret_cast<tSteamGetRelayStatus>(GetProcAddress(hSteam, "SteamAPI_ISteamNetworkingUtils_GetRelayNetworkStatus"));
		g_SteamApi.GetPOPList = reinterpret_cast<tSteamGetPOPList>(GetProcAddress(hSteam, "SteamAPI_ISteamNetworkingUtils_GetPOPList"));
		g_SteamApi.GetDirectPing = reinterpret_cast<tSteamGetDirectPing>(GetProcAddress(hSteam, "SteamAPI_ISteamNetworkingUtils_GetDirectPingToPOP"));
		g_SteamApi.GetPingToDC = reinterpret_cast<tSteamGetPingToDC>(GetProcAddress(hSteam, "SteamAPI_ISteamNetworkingUtils_GetPingToDataCenter"));
		g_SteamApi.SetGlobalInt32 = reinterpret_cast<tSteamSetGlobalInt32>(GetProcAddress(hSteam, "SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueInt32"));
		g_SteamApi.SetGlobalString = reinterpret_cast<tSteamSetGlobalString>(GetProcAddress(hSteam, "SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueString"));

		g_SteamApi.bAvailable =
			g_SteamApi.GetNetUtils &&
			g_SteamApi.GetRelayStatus &&
			g_SteamApi.GetPOPList &&
			g_SteamApi.GetPingToDC &&
			g_SteamApi.SetGlobalInt32 &&
			g_SteamApi.SetGlobalString;
	}

	void* GetSteamNetUtilsPod()
	{
		if (!g_SteamApi.bAvailable || !g_SteamApi.GetNetUtils)
			return nullptr;
		__try
		{
			return g_SteamApi.GetNetUtils();
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return nullptr;
		}
	}

	bool ApplySteamIceConfigPod(void* Utils, bool bEnableIce)
	{
		if (!Utils || !g_SteamApi.SetGlobalInt32)
			return false;
		__try
		{
			const bool ok1 = g_SteamApi.SetGlobalInt32(Utils, kSteamCfg_P2P_Transport_ICE_Enable, bEnableIce ? kSteamIceEnable_All : kSteamIceEnable_Default);
			const bool ok2 = g_SteamApi.SetGlobalInt32(Utils, kSteamCfg_P2P_Transport_ICE_Penalty, 0);
			const bool ok3 = g_SteamApi.SetGlobalInt32(Utils, kSteamCfg_P2P_Transport_SDR_Penalty, bEnableIce ? 60 : 0);
			const bool ok4 = g_SteamApi.SetGlobalInt32(Utils, kSteamCfg_NagleTime, bEnableIce ? 0 : 5000);
			return ok1 || ok2 || ok3 || ok4;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool ApplySteamRelayClusterPod(void* Utils, const char* Cluster)
	{
		if (!Utils || !g_SteamApi.SetGlobalString)
			return false;
		__try
		{
			return g_SteamApi.SetGlobalString(Utils, kSteamCfg_SDRClient_ForceRelayCluster, Cluster ? Cluster : "");
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	int QuerySteamPopsPod(void* Utils, bool bForceRefresh, int* OutStatus, PodSteamPop* OutPops, int MaxPops)
	{
		if (OutStatus)
			*OutStatus = 0;
		if (!Utils || !OutPops || MaxPops <= 0)
			return 0;

		__try
		{
			const int Status = g_SteamApi.GetRelayStatus ? g_SteamApi.GetRelayStatus(Utils, nullptr) : 0;
			if (OutStatus)
				*OutStatus = Status;

			if (Status < 100 && g_SteamApi.InitRelay)
				g_SteamApi.InitRelay(Utils);

			if (bForceRefresh && g_SteamApi.CheckPing)
				g_SteamApi.CheckPing(Utils, 0.0f);

			if (!g_SteamApi.GetPOPList)
				return 0;

			uint32_t PopIds[128] = {};
			const int Cap = (MaxPops < 128) ? MaxPops : 128;
			const int NumPops = g_SteamApi.GetPOPList(Utils, PopIds, Cap);
			if (NumPops <= 0)
				return 0;

			int OutCount = 0;
			const int Limit = (NumPops < Cap) ? NumPops : Cap;
			for (int i = 0; i < Limit; ++i)
			{
				const uint32_t Id = PopIds[i];
				if (Id == 0)
					continue;
				uint32_t ViaPop = 0;
				const int Direct = g_SteamApi.GetDirectPing ? g_SteamApi.GetDirectPing(Utils, Id) : -1;
				const int Ping = g_SteamApi.GetPingToDC ? g_SteamApi.GetPingToDC(Utils, Id, &ViaPop) : Direct;
				OutPops[OutCount].PopId = Id;
				OutPops[OutCount].PingMs = Ping;
				OutPops[OutCount].DirectPingMs = Direct;
				++OutCount;
			}
			return OutCount;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return 0;
		}
	}

	std::string DecodeSteamPopId(uint32_t PopId)
	{
		std::string Code;
		Code.reserve(4);
		for (int Shift = 24; Shift >= 0; Shift -= 8)
		{
			const unsigned char Ch = static_cast<unsigned char>((PopId >> Shift) & 0xFF);
			if (Ch >= 0x20 && Ch <= 0x7E)
			{
				Code.push_back(static_cast<char>(std::tolower(Ch)));
			}
		}
		return Code;
	}

	void ResetSteamConfigToDefaults()
	{
		if (!g_SteamConfigDirty)
			return;
		ResolveSteamNetUtilsApi();
		void* SteamUtils = GetSteamNetUtilsPod();
		if (SteamUtils)
		{
			ApplySteamIceConfigPod(SteamUtils, false);
			ApplySteamRelayClusterPod(SteamUtils, "");
		}
		g_SteamConfigDirty = false;
		g_SteamIceApplied = false;
		g_ActiveSteamCluster.clear();
	}

	void CacheHostShieldFunctionIndicesPod()
	{
		__try
		{
			if (g_FnIdxHandleNetworkError.load(std::memory_order_relaxed) == 0)
			{
				if (UClass* GIClass = UGameInstance::StaticClass())
				{
					if (UFunction* Fn = GIClass->GetFunction("GameInstance", "HandleNetworkError"))
						g_FnIdxHandleNetworkError.store(Fn->Name.ComparisonIndex, std::memory_order_release);
				}
			}
			if (g_FnIdxHandleTravelError.load(std::memory_order_relaxed) == 0)
			{
				if (UClass* GIClass = UGameInstance::StaticClass())
				{
					if (UFunction* Fn = GIClass->GetFunction("GameInstance", "HandleTravelError"))
						g_FnIdxHandleTravelError.store(Fn->Name.ComparisonIndex, std::memory_order_release);
				}
			}
			if (g_FnIdxReturnToMainMenuHost.load(std::memory_order_relaxed) == 0)
			{
				if (UClass* GMClass = AGameModeBase::StaticClass())
				{
					if (UFunction* Fn = GMClass->GetFunction("GameModeBase", "ReturnToMainMenuHost"))
						g_FnIdxReturnToMainMenuHost.store(Fn->Name.ComparisonIndex, std::memory_order_release);
				}
			}
			if (g_FnIdxClientReturnToMainMenu.load(std::memory_order_relaxed) == 0)
			{
				if (UClass* PCClass = APlayerController::StaticClass())
				{
					if (UFunction* Fn = PCClass->GetFunction("PlayerController", "ClientReturnToMainMenuWithTextReason"))
						g_FnIdxClientReturnToMainMenu.store(Fn->Name.ComparisonIndex, std::memory_order_release);
				}
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	bool IsActiveHostMatchPod(bool* OutCursorShown)
	{
		if (OutCursorShown)
			*OutCursorShown = false;
		__try
		{
			UWorld* W = GVars.World;
			if (!W || !IsValidUObjectPod(W))
				return false;
			AGameModeBase* GM = W->AuthorityGameMode;
			if (!GM || !IsValidUObjectPod(GM))
				return false;
			UClass* MainMenuGMClass = AMainMenuGM::StaticClass();
			if (MainMenuGMClass && GM->IsA(MainMenuGMClass))
				return false;
			APlayerController* PC = GVars.PlayerController;
			if (!PC || !IsValidUObjectPod(PC))
				return false;
			if (PC->Role != ENetRole::ROLE_Authority)
				return false;
			if (OutCursorShown)
				*OutCursorShown = (PC->bShowMouseCursor != 0);
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool ReadNetworkErrorParamsPod(void* Params, int* OutType, bool* OutIsServer)
	{
		if (OutType) *OutType = -1;
		if (OutIsServer) *OutIsServer = false;
		if (!Params)
			return false;
		__try
		{
			auto* P = static_cast<Params::GameInstance_HandleNetworkError*>(Params);
			if (OutType) *OutType = static_cast<int>(P->FailureType);
			if (OutIsServer) *OutIsServer = P->bIsServer;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool ReadTravelErrorParamsPod(void* Params, int* OutType)
	{
		if (OutType) *OutType = -1;
		if (!Params)
			return false;
		__try
		{
			auto* P = static_cast<Params::GameInstance_HandleTravelError*>(Params);
			if (OutType) *OutType = static_cast<int>(P->FailureType);
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	AReadyOrNotGameSession* GetWorldGameSessionPod(UWorld* LiveWorld)
	{
		if (!LiveWorld)
			return nullptr;
		__try
		{
			if (!IsValidUObjectPod(LiveWorld))
				return nullptr;
			AGameModeBase* GM = LiveWorld->AuthorityGameMode;
			if (!GM || !IsValidUObjectPod(GM))
				return nullptr;
			AGameSession* GS = GM->GameSession;
			if (!GS || !IsValidUObjectPod(GS))
				return nullptr;
			UClass* RonGSClass = AReadyOrNotGameSession::StaticClass();
			if (!RonGSClass || !GS->IsA(RonGSClass))
				return nullptr;
			return static_cast<AReadyOrNotGameSession*>(GS);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return nullptr;
		}
	}

	bool ReadAndPatchGameSessionPod(AReadyOrNotGameSession* GS, int32 TargetNetSpeed, int32* OutOrigSpeed)
	{
		if (!GS)
			return false;
		__try
		{
			if (!IsValidUObjectPod(GS))
				return false;
			if (OutOrigSpeed)
				*OutOrigSpeed = GS->ClientNetSpeed;
			if (GS->ClientNetSpeed < TargetNetSpeed)
				GS->ClientNetSpeed = TargetNetSpeed;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool RestoreGameSessionPod(AReadyOrNotGameSession* GS, int32 OrigSpeed)
	{
		if (!GS)
			return false;
		__try
		{
			if (!IsValidUObjectPod(GS))
				return false;
			GS->ClientNetSpeed = OrigSpeed;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	void RecordShieldedEvent(const char* EventName)
	{
		g_HostShieldBlockedCount.fetch_add(1, std::memory_order_relaxed);
		std::lock_guard<std::mutex> Lock(g_HostShieldMutex);
		g_LastShieldedEvent = EventName ? EventName : "";
	}

	bool IsValidUObjectPod(const UObject* Obj)
	{
		if (!Obj)
			return false;
		__try
		{
			if (IsBadReadPtr(Obj, sizeof(UObject)))
				return false;
			if (!Obj->VTable || !Obj->Class)
				return false;
			if (IsBadReadPtr(Obj->Class, sizeof(void*)))
				return false;
			const uint32 Flags = static_cast<uint32>(Obj->Flags);
			if ((Flags & static_cast<uint32>(EObjectFlags::BeginDestroyed)) != 0 ||
				(Flags & static_cast<uint32>(EObjectFlags::FinishDestroyed)) != 0)
				return false;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool IsObjectCDOPod(const UObject* Obj)
	{
		__try
		{
			if (!Obj)
				return false;
			const uint32 Flags = static_cast<uint32>(Obj->Flags);
			return (Flags & static_cast<uint32>(EObjectFlags::ClassDefaultObject)) != 0;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool ReadNetDriverStatePod(UNetDriver* ND, SavedNetDriverState* Out)
	{
		if (!ND || !Out)
			return false;
		__try
		{
			if (!IsValidUObjectPod(ND))
				return false;
			Out->MaxInternetClientRate = ND->MaxInternetClientRate;
			Out->MaxClientRate = ND->MaxClientRate;
			Out->KeepAliveTime = ND->KeepAliveTime;
			Out->InitialConnectTimeout = ND->InitialConnectTimeout;
			Out->ConnectionTimeout = ND->ConnectionTimeout;
			Out->bNoTimeouts = ND->bNoTimeouts;
			Out->bIsCDO = IsObjectCDOPod(ND);
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool ApplyNetDriverStatePod(
		UNetDriver* ND,
		float ConnectionTimeout,
		float InitialConnectTimeout,
		float KeepAliveTime,
		int32 MaxClientRate,
		bool DisableLocalTimeouts)
	{
		if (!ND)
			return false;
		__try
		{
			if (!IsValidUObjectPod(ND))
				return false;
			ND->ConnectionTimeout = ConnectionTimeout;
			ND->InitialConnectTimeout = InitialConnectTimeout;
			ND->KeepAliveTime = KeepAliveTime;
			ND->MaxInternetClientRate = MaxClientRate;
			ND->MaxClientRate = MaxClientRate;
			ND->bNoTimeouts = DisableLocalTimeouts ? 1 : 0;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool RestoreNetDriverStatePod(UNetDriver* ND, const SavedNetDriverState* Saved)
	{
		if (!ND || !Saved)
			return false;
		__try
		{
			if (!IsValidUObjectPod(ND))
				return false;
			ND->MaxInternetClientRate = Saved->MaxInternetClientRate;
			ND->MaxClientRate = Saved->MaxClientRate;
			ND->KeepAliveTime = Saved->KeepAliveTime;
			ND->InitialConnectTimeout = Saved->InitialConnectTimeout;
			ND->ConnectionTimeout = Saved->ConnectionTimeout;
			ND->bNoTimeouts = Saved->bNoTimeouts;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool ReadNetConnectionStatePod(UNetConnection* Conn, SavedNetConnectionState* Out)
	{
		if (!Conn || !Out)
			return false;
		__try
		{
			if (!IsValidUObjectPod(Conn))
				return false;
			Out->CurrentNetSpeed = Conn->CurrentNetSpeed;
			Out->ConfiguredInternetSpeed = Conn->ConfiguredInternetSpeed;
			Out->ConfiguredLanSpeed = Conn->ConfiguredLanSpeed;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool ApplyNetConnectionStatePod(UNetConnection* Conn, int32 MaxClientRate)
	{
		if (!Conn)
			return false;
		__try
		{
			if (!IsValidUObjectPod(Conn))
				return false;
			Conn->ConfiguredInternetSpeed = MaxClientRate;
			if (Conn->ConfiguredLanSpeed < MaxClientRate)
				Conn->ConfiguredLanSpeed = MaxClientRate;
			Conn->CurrentNetSpeed = MaxClientRate;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool RestoreNetConnectionStatePod(UNetConnection* Conn, const SavedNetConnectionState* Saved)
	{
		if (!Conn || !Saved)
			return false;
		__try
		{
			if (!IsValidUObjectPod(Conn))
				return false;
			Conn->CurrentNetSpeed = Saved->CurrentNetSpeed;
			Conn->ConfiguredInternetSpeed = Saved->ConfiguredInternetSpeed;
			Conn->ConfiguredLanSpeed = Saved->ConfiguredLanSpeed;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	int GatherDriverConnectionsPod(UNetDriver* ND, UNetConnection** OutConns, int MaxOut)
	{
		if (!ND || !OutConns || MaxOut <= 0)
			return 0;
		int Count = 0;
		__try
		{
			if (!IsValidUObjectPod(ND))
				return 0;
			if (ND->ServerConnection && IsValidUObjectPod(ND->ServerConnection) && Count < MaxOut)
			{
				OutConns[Count++] = ND->ServerConnection;
			}
			const int32 NumClients = ND->ClientConnections.Num();
			if (NumClients > 0 && NumClients < 256)
			{
				for (int32 i = 0; i < NumClients && Count < MaxOut; ++i)
				{
					UNetConnection* C = ND->ClientConnections[i];
					if (C && IsValidUObjectPod(C))
						OutConns[Count++] = C;
				}
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
		return Count;
	}

	bool ReadNetworkManagerStatePod(AGameNetworkManager* NM, SavedNetworkManagerState* Out)
	{
		if (!NM || !Out)
			return false;
		__try
		{
			if (!IsValidUObjectPod(NM))
				return false;
			Out->TotalNetBandwidth = NM->TotalNetBandwidth;
			Out->MinDynamicBandwidth = NM->MinDynamicBandwidth;
			Out->MaxDynamicBandwidth = NM->MaxDynamicBandwidth;
			Out->bIsStandbyCheckingEnabled = NM->bIsStandbyCheckingEnabled;
			Out->MAXPOSITIONERRORSQUARED = NM->MAXPOSITIONERRORSQUARED;
			Out->MaxClientSmoothingDeltaTime = NM->MaxClientSmoothingDeltaTime;
			Out->bMovementTimeDiscrepancyDetection = NM->bMovementTimeDiscrepancyDetection;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool ApplyNetworkManagerStatePod(AGameNetworkManager* NM, int32 MaxClientRate)
	{
		if (!NM)
			return false;
		__try
		{
			if (!IsValidUObjectPod(NM))
				return false;
			NM->bIsStandbyCheckingEnabled = 0;
			const int32 TargetTotal = MaxClientRate * 4;
			const int32 TargetMin = MaxClientRate / 2;
			if (NM->TotalNetBandwidth < TargetTotal)
				NM->TotalNetBandwidth = TargetTotal;
			if (NM->MaxDynamicBandwidth < MaxClientRate)
				NM->MaxDynamicBandwidth = MaxClientRate;
			if (NM->MinDynamicBandwidth < TargetMin)
				NM->MinDynamicBandwidth = TargetMin;
			if (NM->MaxClientSmoothingDeltaTime < 0.5f)
				NM->MaxClientSmoothingDeltaTime = 0.5f;
			if (NM->MAXPOSITIONERRORSQUARED < 25.0f)
				NM->MAXPOSITIONERRORSQUARED = 25.0f;
			NM->bMovementTimeDiscrepancyDetection = false;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool RestoreNetworkManagerStatePod(AGameNetworkManager* NM, const SavedNetworkManagerState* Saved)
	{
		if (!NM || !Saved)
			return false;
		__try
		{
			if (!IsValidUObjectPod(NM))
				return false;
			NM->TotalNetBandwidth = Saved->TotalNetBandwidth;
			NM->MinDynamicBandwidth = Saved->MinDynamicBandwidth;
			NM->MaxDynamicBandwidth = Saved->MaxDynamicBandwidth;
			NM->bIsStandbyCheckingEnabled = Saved->bIsStandbyCheckingEnabled;
			NM->MAXPOSITIONERRORSQUARED = Saved->MAXPOSITIONERRORSQUARED;
			NM->MaxClientSmoothingDeltaTime = Saved->MaxClientSmoothingDeltaTime;
			NM->bMovementTimeDiscrepancyDetection = Saved->bMovementTimeDiscrepancyDetection;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool ReadAndPatchEngineNetTicksPod(UEngine** OutEng, float* OutOrigTicks, bool bPatch)
	{
		__try
		{
			UEngine* Eng = UEngine::GetEngine();
			if (!Eng || !IsValidUObjectPod(Eng))
				return false;
			if (OutEng)
				*OutEng = Eng;
			if (OutOrigTicks)
				*OutOrigTicks = Eng->NetClientTicksPerSecond;
			if (bPatch && Eng->NetClientTicksPerSecond < 60.0f)
				Eng->NetClientTicksPerSecond = 60.0f;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool RestoreEngineNetTicksPod(UEngine* Eng, float OrigTicks)
	{
		if (!Eng)
			return false;
		__try
		{
			if (!IsValidUObjectPod(Eng))
				return false;
			Eng->NetClientTicksPerSecond = OrigTicks;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	void ScanAllNetDriversPod(UWorld* LiveWorld, PodDriverScanResult* Out)
	{
		if (!Out)
			return;
		Out->Count = 0;

		__try
		{
			UClass* NetDriverClass = UNetDriver::StaticClass();
			UClass* DemoNetDriverClass = UDemoNetDriver::StaticClass();
			if (!NetDriverClass)
				return;

			auto TryAdd = [&](UNetDriver* Candidate)
			{
				if (!Candidate || Out->Count >= 32)
					return;
				if (!IsValidUObjectPod(Candidate))
					return;
				if (!Candidate->IsA(NetDriverClass))
					return;
				if (DemoNetDriverClass && Candidate->IsA(DemoNetDriverClass))
					return;
				for (int i = 0; i < Out->Count; ++i)
				{
					if (Out->Drivers[i] == Candidate)
						return;
				}
				Out->Drivers[Out->Count++] = Candidate;
			};

			if (LiveWorld && IsValidUObjectPod(LiveWorld) && LiveWorld->NetDriver)
			{
				TryAdd(LiveWorld->NetDriver);
			}

			TUObjectArray* Objects = UObject::GObjects.GetTypedPtr();
			if (Objects)
			{
				const int32 Total = Objects->Num();
				for (int32 i = 0; i < Total && Out->Count < 32; ++i)
				{
					UObject* Obj = Objects->GetByIndex(i);
					if (!Obj || !IsValidUObjectPod(Obj))
						continue;
					if (!Obj->IsA(NetDriverClass))
						continue;
					if (DemoNetDriverClass && Obj->IsA(DemoNetDriverClass))
						continue;
					TryAdd(static_cast<UNetDriver*>(Obj));
				}
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	UNetDriver* GetWorldNetDriverPod(UWorld* LiveWorld)
	{
		if (!LiveWorld)
			return nullptr;
		__try
		{
			if (!IsValidUObjectPod(LiveWorld))
				return nullptr;
			UNetDriver* ND = LiveWorld->NetDriver;
			if (!ND || !IsValidUObjectPod(ND))
				return nullptr;
			UClass* DemoClass = UDemoNetDriver::StaticClass();
			if (DemoClass && ND->IsA(DemoClass))
				return nullptr;
			return ND;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return nullptr;
		}
	}

	AGameNetworkManager* GetWorldNetworkManagerPod(UWorld* LiveWorld)
	{
		if (!LiveWorld)
			return nullptr;
		__try
		{
			if (!IsValidUObjectPod(LiveWorld))
				return nullptr;
			AGameNetworkManager* NM = LiveWorld->NetworkManager;
			if (!NM || !IsValidUObjectPod(NM))
				return nullptr;
			return NM;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return nullptr;
		}
	}

	void ReadDriverTelemetryPod(UNetDriver* ND, PodDriverRead* Out)
	{
		if (!Out)
			return;
		*Out = PodDriverRead{};
		if (!ND)
			return;
		__try
		{
			if (!IsValidUObjectPod(ND))
				return;
			Out->bValid = true;
			Out->DriverClass = ND->Class;
			Out->ConnectionTimeout = ND->ConnectionTimeout;
			Out->InitialConnectTimeout = ND->InitialConnectTimeout;
			Out->KeepAliveTime = ND->KeepAliveTime;
			Out->ServerConn = ND->ServerConnection;
			Out->bHasServerConn = (ND->ServerConnection && IsValidUObjectPod(ND->ServerConnection));
			if (Out->bHasServerConn)
			{
				Out->CurrentNetSpeed = ND->ServerConnection->CurrentNetSpeed;
				Out->LastReceiveTime = ND->ServerConnection->LastReceiveTime;
			}
			const int32 NumClients = ND->ClientConnections.Num();
			if (NumClients > 0 && NumClients < 256)
			{
				Out->ClientCount = NumClients;
				if (Out->CurrentNetSpeed <= 0)
				{
					UNetConnection* First = ND->ClientConnections[0];
					if (First && IsValidUObjectPod(First))
						Out->CurrentNetSpeed = First->CurrentNetSpeed;
				}
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			*Out = PodDriverRead{};
		}
	}

	bool IsPlayerControllerHostPod(APlayerController* PC)
	{
		if (!PC)
			return false;
		__try
		{
			if (!IsValidUObjectPod(PC))
				return false;
			return PC->Role == ENetRole::ROLE_Authority;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	void ReadConnectionStatsPod(APlayerController* PC, bool bAllowProcessEvent, PodConnStats* Out)
	{
		if (!Out)
			return;
		*Out = PodConnStats{};
		if (!PC || !bAllowProcessEvent)
			return;
		__try
		{
			if (!IsValidUObjectPod(PC))
				return;

			APlayerState* PS = PC->PlayerState;
			if (PS && IsValidUObjectPod(PS))
			{
				const float Ms = PS->GetPingInMilliseconds();
				if (std::isfinite(Ms) && Ms >= 0.0f && Ms < 10000.0f)
				{
					Out->PingMs = Ms;
					Out->bHasStatus = true;
				}
			}

			UClass* RonPCClass = AReadyOrNotPlayerController::StaticClass();
			if (RonPCClass && PC->IsA(RonPCClass))
			{
				auto* RonPC = static_cast<AReadyOrNotPlayerController*>(PC);
				float AvgLag = 0.0f;
				int32 OutLost = 0;
				int32 InLost = 0;
				int32 OutPct = 0;
				int32 InPct = 0;
				RonPC->GetNetworkConnectionStatus(&AvgLag, &OutLost, &InLost, &OutPct, &InPct);

				Out->OutLostPackets = OutLost;
				Out->InLostPackets = InLost;
				Out->OutLossPct = OutPct;
				Out->InLossPct = InPct;
				Out->bHasStatus = true;

				if (Out->PingMs <= 0.0f && std::isfinite(AvgLag) && AvgLag > 0.0f)
				{
					// UE UNetConnection AvgLag is seconds; convert to ms when clearly in seconds range
					Out->PingMs = (AvgLag < 10.0f) ? (AvgLag * 1000.0f) : AvgLag;
				}
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	std::string SafeGetClassName(UClass* Cls)
	{
		if (!Cls || !IsValidUObjectPod(Cls))
			return std::string();
		return Cls->GetName();
	}

	void RestoreNetworkManagersLocked()
	{
		for (auto It = g_SavedNetworkManagers.begin(); It != g_SavedNetworkManagers.end(); ++It)
		{
			RestoreNetworkManagerStatePod(It->first, &It->second);
		}
		g_SavedNetworkManagers.clear();
	}

	void RestoreAllLocked()
	{
		for (auto It = g_SavedNetDrivers.begin(); It != g_SavedNetDrivers.end(); ++It)
		{
			RestoreNetDriverStatePod(It->first, &It->second);
		}
		g_SavedNetDrivers.clear();

		for (auto It = g_SavedNetConnections.begin(); It != g_SavedNetConnections.end(); ++It)
		{
			RestoreNetConnectionStatePod(It->first, &It->second);
		}
		g_SavedNetConnections.clear();

		RestoreNetworkManagersLocked();

		for (auto It = g_SavedGameSessions.begin(); It != g_SavedGameSessions.end(); ++It)
		{
			RestoreGameSessionPod(It->first, It->second);
		}
		g_SavedGameSessions.clear();

		if (g_SavedEngineNetTicks.bSaved)
		{
			RestoreEngineNetTicksPod(g_SavedEngineNetTicks.Engine, g_SavedEngineNetTicks.OrigTicks);
			g_SavedEngineNetTicks = SavedEngineNetTicksState{};
		}
	}

	bool SignatureMatches(const NetworkApplySignature& A, const NetworkApplySignature& B)
	{
		return A.bInitialized && B.bInitialized &&
			A.bEnabled == B.bEnabled &&
			A.ConnectionTimeout == B.ConnectionTimeout &&
			A.InitialConnectTimeout == B.InitialConnectTimeout &&
			A.KeepAliveTime == B.KeepAliveTime &&
			A.MaxClientRate == B.MaxClientRate &&
			A.DisableLocalTimeouts == B.DisableLocalTimeouts &&
			A.HighPingSmoothing == B.HighPingSmoothing &&
			A.SteamForceIceP2P == B.SteamForceIceP2P &&
			A.SteamAutoBestRelay == B.SteamAutoBestRelay &&
			A.SteamRelayCluster == B.SteamRelayCluster &&
			A.EosRelayControl == B.EosRelayControl &&
			A.EosEnlargePacketQueue == B.EosEnlargePacketQueue;
	}

	void PublishTelemetry(UWorld* LiveWorld, int PatchedDriversCount, uint64_t NowMs)
	{
		NetworkTelemetrySnapshot Snap;
		Snap.bValid = true;
		Snap.bStabilizerApplied = CVars.NetworkStabilizer;
		Snap.PatchedDrivers = PatchedDriversCount;

		UNetDriver* ActiveND = GetWorldNetDriverPod(LiveWorld);
		PodDriverRead Read{};
		ReadDriverTelemetryPod(ActiveND, &Read);

		if (Read.bValid)
		{
			Snap.bHasNetDriver = true;
			Snap.DriverClassName = SafeGetClassName(Read.DriverClass);
			Snap.ClientCount = Read.ClientCount;
			Snap.CurrentNetSpeed = Read.CurrentNetSpeed;
			Snap.ActiveConnectionTimeout = Read.ConnectionTimeout;
			Snap.ActiveInitialConnectTimeout = Read.InitialConnectTimeout;
			Snap.ActiveKeepAliveTime = Read.KeepAliveTime;

			if (Read.bHasServerConn)
			{
				Snap.bIsClient = true;
				Snap.bIsHost = false;

				if (Read.ServerConn != g_LastTrackedServerConn)
				{
					g_LastTrackedServerConn = Read.ServerConn;
					g_LastObservedRxTime = Read.LastReceiveTime;
					g_LastRxAdvanceMs = NowMs;
				}
				else if (Read.LastReceiveTime != g_LastObservedRxTime)
				{
					g_LastObservedRxTime = Read.LastReceiveTime;
					g_LastRxAdvanceMs = NowMs;
				}

				if (g_LastRxAdvanceMs != 0 && NowMs >= g_LastRxAdvanceMs)
					Snap.HostSilenceSeconds = static_cast<float>((NowMs - g_LastRxAdvanceMs) * 0.001);
			}
			else
			{
				g_LastTrackedServerConn = nullptr;
				g_LastObservedRxTime = -1.0;
				g_LastRxAdvanceMs = 0;

				if (Read.ClientCount > 0 || IsPlayerControllerHostPod(GVars.PlayerController))
					Snap.bIsHost = true;
			}
		}
		else
		{
			g_LastTrackedServerConn = nullptr;
			g_LastObservedRxTime = -1.0;
			g_LastRxAdvanceMs = 0;
		}

		const bool bAllowPE = !Utils::bIsLoading.load() && LiveWorld && !g_OverlayPausedForWorldGrace.load(std::memory_order_acquire);
		if (Snap.bHasNetDriver && bAllowPE)
		{
			PodConnStats Stats{};
			ReadConnectionStatsPod(GVars.PlayerController, true, &Stats);
			if (Stats.bHasStatus)
			{
				Snap.PingMs = Stats.PingMs;
				Snap.InLostPackets = Stats.InLostPackets;
				Snap.OutLostPackets = Stats.OutLostPackets;
				Snap.InLossPct = Stats.InLossPct;
				Snap.OutLossPct = Stats.OutLossPct;
			}
		}

		Snap.bSteamUtilsAvailable = g_SteamUtilsAvailable;
		Snap.SteamRelayStatus = g_SteamRelayStatus;
		Snap.bSteamIceApplied = g_SteamIceApplied;
		Snap.ActiveSteamRelayCluster = g_ActiveSteamCluster;
		Snap.TopSteamPops = g_CachedTopSteamPops;
		Snap.bEosP2PAvailable = g_EosApi.bAvailable && (g_EosP2PHandle.load(std::memory_order_relaxed) != nullptr);
		Snap.EosNatType = g_EosNatType.load(std::memory_order_relaxed);
		Snap.EosActiveRelayControl = g_EosActiveRelayControl.load(std::memory_order_relaxed);
		Snap.EosConnectionType = g_EosConnectionType.load(std::memory_order_relaxed);
		Snap.EosDirectUpgrades = g_EosDirectUpgrades.load(std::memory_order_relaxed);
		Snap.EosQueueInMaxBytes = g_EosQueueInMaxBytes.load(std::memory_order_relaxed);
		Snap.EosQueueOutMaxBytes = g_EosQueueOutMaxBytes.load(std::memory_order_relaxed);
		Snap.HostShieldBlockedCount = g_HostShieldBlockedCount.load(std::memory_order_relaxed);
		{
			std::lock_guard<std::mutex> ShieldLock(g_HostShieldMutex);
			Snap.LastShieldedEvent = g_LastShieldedEvent;
		}

		const bool bTrackGeo = Snap.bIsClient && NetworkSettings.EnableHostGeoIp;
		g_TrackUdpPeers.store(bTrackGeo, std::memory_order_relaxed);

		if (bTrackGeo)
		{
			if (g_LastEosRegionQueryMs == 0 || (NowMs - g_LastEosRegionQueryMs) >= 3000)
			{
				g_LastEosRegionQueryMs = NowMs;
				if (bAllowPE)
				{
					const std::string Reg = ReadEosHostRegionSafe(LiveWorld);
					if (!Reg.empty())
						g_CachedEosHostRegion = Reg;
				}
			}
			Snap.EosHostRegion = g_CachedEosHostRegion;

			std::string DominantIp;
			uint16_t DominantPort = 0;
			if (GetDominantPeer(NowMs, DominantIp, DominantPort))
			{
				Snap.HostIp = DominantIp;
				Snap.HostPort = DominantPort;
				GeoIpRecord Rec;
				bool bPending = false;
				if (LookupOrEnqueueGeoIp(DominantIp, Rec, bPending))
				{
					Snap.HostCountry = Rec.Country;
					Snap.HostCountryCode = Rec.CountryCode;
					Snap.HostCity = Rec.City;
					Snap.HostIsp = Rec.Isp;
					Snap.bHostIpLikelyRelay = Rec.bLikelyRelay;
				}
				Snap.bHostGeoPending = bPending;
			}
		}

		if (bAllowPE && GVars.GameState && (NetworkSettings.ShowNetworkHUD || GUI::ShowMenu))
		{
			APawn* LocalPawn = GetLocalPawnPod(GVars.PlayerController);
			APlayerState* States[16] = {};
			const int StateCount = GatherRoomPlayerStatesPod(GVars.GameState, States, 16);
			Snap.RoomPlayers.reserve(StateCount);
			int AliveNonBotCount = 0;
			for (int i = 0; i < StateCount; ++i)
			{
				APlayerState* PS = States[i];
				float PingMs = 0.0f;
				bool bIsLocal = false;
				bool bPsHost = false;
				bool bIsDead = false;
				bool bSpectatingMe = false;
				if (!ReadPlayerStateInfoPod(PS, GVars.PlayerController, GVars.GameState, LocalPawn, &PingMs, &bIsLocal, &bPsHost, &bIsDead, &bSpectatingMe))
					continue;
				std::string Name = ReadPlayerStateNameSafe(PS);
				if (Name.empty())
					Name = "Player";

				if (bIsLocal)
					Snap.bLocalPlayerDead = bIsDead;
				if (!bIsDead)
					++AliveNonBotCount;

				NetworkPlayerEntry Entry;
				Entry.Name = std::move(Name);
				Entry.PingMs = PingMs;
				Entry.bIsLocal = bIsLocal;
				Entry.bIsHost = bPsHost || (bIsLocal && Snap.bIsHost) || (!bIsLocal && Snap.bIsClient && PingMs < 0.5f);
				Entry.bIsDead = bIsDead;
				Entry.bSpectatingMe = bSpectatingMe;
				Snap.RoomPlayers.push_back(std::move(Entry));
			}

			// Last-man-standing inference: if local player is the sole alive human, dead teammates are spectating us
			if (!Snap.bLocalPlayerDead && AliveNonBotCount == 1)
			{
				for (auto& Entry : Snap.RoomPlayers)
				{
					if (!Entry.bIsLocal && Entry.bIsDead)
						Entry.bSpectatingMe = true;
				}
			}

			if (!Snap.bLocalPlayerDead)
			{
				for (const auto& Entry : Snap.RoomPlayers)
				{
					if (!Entry.bIsLocal && Entry.bSpectatingMe)
						Snap.SpectatingMePlayers.push_back(Entry.Name);
				}
			}
		}

		if (ActiveND && (ActiveND != g_LastLoggedDriver || CVars.NetworkStabilizer != g_LastLoggedStabilized))
		{
			g_LastLoggedDriver = ActiveND;
			g_LastLoggedStabilized = CVars.NetworkStabilizer;
			const char* RoleStr = Snap.bIsClient ? "Client" : (Snap.bIsHost ? "Host" : "Unknown");
			DX12::Log("[Network] driver=%s role=%s clients=%d connTO=%.0fs initTO=%.0fs ka=%.2fs speed=%d patched=%d stabilized=%d",
				Snap.DriverClassName.c_str(),
				RoleStr,
				Snap.ClientCount,
				Snap.ActiveConnectionTimeout,
				Snap.ActiveInitialConnectTimeout,
				Snap.ActiveKeepAliveTime,
				Snap.CurrentNetSpeed,
				Snap.PatchedDrivers,
				(int)CVars.NetworkStabilizer);
		}

		std::lock_guard<std::mutex> Lock(g_NetTelemetryMutex);
		g_NetTelemetry = std::move(Snap);
	}
}

void Cheats::ResetNetworkStabilizerWorldState()
{
	std::lock_guard<std::mutex> Lock(g_NetBackupMutex);

	for (auto It = g_SavedNetDrivers.begin(); It != g_SavedNetDrivers.end(); )
	{
		if (!It->second.bIsCDO || !IsValidUObjectPod(It->first))
			It = g_SavedNetDrivers.erase(It);
		else
			++It;
	}

	g_SavedNetConnections.clear();
	g_SavedNetworkManagers.clear();
	g_SavedGameSessions.clear();

	g_LastTrackedServerConn = nullptr;
	g_LastObservedRxTime = -1.0;
	g_LastRxAdvanceMs = 0;
	g_LastScanMs = 0;
	g_LastLoggedDriver = nullptr;
	g_CachedEosHostRegion.clear();
	g_LastEosRegionQueryMs = 0;
	g_EosConnectionType.store(0, std::memory_order_release);
	g_EosDirectUpgrades.store(0, std::memory_order_release);
	g_TrackUdpPeers.store(false, std::memory_order_relaxed);
	ClearPeerTable();
}

void Cheats::RestoreNetworkStabilizerNow()
{
	{
		std::lock_guard<std::mutex> Lock(g_NetBackupMutex);
		RestoreAllLocked();
	}
	ResetSteamConfigToDefaults();
	if (EOS_HP2P Handle = g_EosP2PHandle.load(std::memory_order_acquire))
		RestoreEosP2PConfigOnGameThread(Handle);
	g_EosRestoreRequested.store(true, std::memory_order_release);
	g_WasStabilizerEnabled = false;
	g_WasHighPingSmoothing = false;
	g_LastApplySig = NetworkApplySignature{};
	g_LastScanMs = 0;
}

void Cheats::RestoreExternalNetworkStateOnFallback()
{
	ResetSteamConfigToDefaults();
	{
		std::lock_guard<std::mutex> Lock(g_NetBackupMutex);
		g_SavedNetDrivers.clear();
		g_SavedNetConnections.clear();
		g_SavedNetworkManagers.clear();
		g_SavedGameSessions.clear();
		g_SavedEngineNetTicks = SavedEngineNetTicksState{};
	}
	g_WasStabilizerEnabled = false;
	g_WasHighPingSmoothing = false;
	g_LastApplySig = NetworkApplySignature{};
	g_LastScanMs = 0;
}

void Cheats::RefreshSteamPopPings()
{
	g_SteamPopRefreshRequested.store(true, std::memory_order_release);
}

void Cheats::RefreshEosNatType()
{
	g_EosNatRefreshRequested.store(true, std::memory_order_release);
}

void Cheats::ShutdownEosP2P()
{
	EOS_HP2P Handle = g_EosP2PHandle.load(std::memory_order_acquire);
	if (Handle)
		RestoreEosP2PConfigOnGameThread(Handle);
	RemoveEosNotificationsOnGameThread();
	g_EosP2PHandle.store(nullptr, std::memory_order_release);
	g_EosLocalUserId.store(nullptr, std::memory_order_release);
	g_EosConnectionType.store(0, std::memory_order_release);
	g_EosDirectUpgrades.store(0, std::memory_order_release);
	g_EosInitialNatQueried = false;
}

bool Cheats::HasActiveEosNotifications()
{
	return g_EosHasActiveNotifications.load(std::memory_order_acquire);
}

bool Hooks::HookEosP2P()
{
	ResolveEosP2PApi();
	if (!g_EosApi.SendPacketFn && !g_EosApi.GetNextRecvSizeFn)
	{
		DX12::Log("[Init] HookEosP2P: EOSSDK-Win64-Shipping.dll not loaded or exports missing");
		return false;
	}

	MH_STATUS c1 = MH_ERROR_DISABLED, e1 = MH_ERROR_DISABLED;
	if (g_EosApi.SendPacketFn)
	{
		c1 = MH_CreateHook(g_EosApi.SendPacketFn, &hkEosP2PSendPacket, reinterpret_cast<void**>(&oEosSendPacket));
		if (c1 == MH_OK || c1 == MH_ERROR_ALREADY_CREATED)
			e1 = MH_QueueEnableHook(g_EosApi.SendPacketFn);
	}

	MH_STATUS c2 = MH_ERROR_DISABLED, e2 = MH_ERROR_DISABLED;
	if (g_EosApi.GetNextRecvSizeFn)
	{
		c2 = MH_CreateHook(g_EosApi.GetNextRecvSizeFn, &hkEosP2PGetNextReceivedPacketSize, reinterpret_cast<void**>(&oEosGetNextRecvSize));
		if (c2 == MH_OK || c2 == MH_ERROR_ALREADY_CREATED)
			e2 = MH_QueueEnableHook(g_EosApi.GetNextRecvSizeFn);
	}

	DX12::Log("[Init] HookEosP2P SendPacket=%p(%d/%d) GetNextRecvSize=%p(%d/%d) apiAvail=%d",
		g_EosApi.SendPacketFn, (int)c1, (int)e1,
		g_EosApi.GetNextRecvSizeFn, (int)c2, (int)e2,
		(int)g_EosApi.bAvailable);
	return (e1 == MH_OK || e2 == MH_OK);
}

void Cheats::ShutdownNetworkGeoIpWorker()
{
	g_TrackUdpPeers.store(false, std::memory_order_relaxed);
	g_GeoWorkerStop.store(true, std::memory_order_release);
	g_GeoWorkerCv.notify_all();

	std::thread ToJoin;
	{
		std::lock_guard<std::mutex> Lock(g_GeoWorkerMutex);
		if (g_GeoWorkerThread.joinable())
			ToJoin = std::move(g_GeoWorkerThread);
	}
	if (ToJoin.joinable())
		ToJoin.join();
}

bool Hooks::HookNetworkGeoIp()
{
	HMODULE hWs2 = GetModuleHandleA("ws2_32.dll");
	if (!hWs2)
	{
		DX12::Log("[Init] HookNetworkGeoIp: ws2_32.dll not loaded");
		return false;
	}

	void* pSendTo = reinterpret_cast<void*>(GetProcAddress(hWs2, "sendto"));
	void* pWSASendTo = reinterpret_cast<void*>(GetProcAddress(hWs2, "WSASendTo"));

	MH_STATUS c1 = MH_ERROR_DISABLED, e1 = MH_ERROR_DISABLED;
	if (pSendTo)
	{
		c1 = MH_CreateHook(pSendTo, &hkSendTo, reinterpret_cast<void**>(&oSendTo));
		if (c1 == MH_OK || c1 == MH_ERROR_ALREADY_CREATED)
			e1 = MH_QueueEnableHook(pSendTo);
	}

	MH_STATUS c2 = MH_ERROR_DISABLED, e2 = MH_ERROR_DISABLED;
	if (pWSASendTo)
	{
		c2 = MH_CreateHook(pWSASendTo, &hkWSASendTo, reinterpret_cast<void**>(&oWSASendTo));
		if (c2 == MH_OK || c2 == MH_ERROR_ALREADY_CREATED)
			e2 = MH_QueueEnableHook(pWSASendTo);
	}

	DX12::Log("[Init] HookNetworkGeoIp sendto=%p(%d/%d) WSASendTo=%p(%d/%d)",
		pSendTo, (int)c1, (int)e1, pWSASendTo, (int)c2, (int)e2);
	return (e1 == MH_OK || e2 == MH_OK);
}

bool Cheats::ShouldSuppressHostDisconnectEvent(const UObject* Object, UFunction* Function, void* Params)
{
	if (!CVars.NetworkStabilizer || !NetworkSettings.HostDisconnectShield || !Object || !Function)
		return false;

	const int32 FnIdx = Function->Name.ComparisonIndex;
	if (FnIdx == 0)
		return false;

	const int32 IdxNetErr = g_FnIdxHandleNetworkError.load(std::memory_order_relaxed);
	const int32 IdxTravelErr = g_FnIdxHandleTravelError.load(std::memory_order_relaxed);
	const int32 IdxHostRet = g_FnIdxReturnToMainMenuHost.load(std::memory_order_relaxed);
	const int32 IdxClientRet = g_FnIdxClientReturnToMainMenu.load(std::memory_order_relaxed);

	const bool bIsNetErr = (IdxNetErr != 0 && FnIdx == IdxNetErr);
	const bool bIsTravelErr = (IdxTravelErr != 0 && FnIdx == IdxTravelErr);
	const bool bIsHostRet = (IdxHostRet != 0 && FnIdx == IdxHostRet);
	const bool bIsClientRet = (IdxClientRet != 0 && FnIdx == IdxClientRet);

	if (!bIsNetErr && !bIsTravelErr && !bIsHostRet && !bIsClientRet)
		return false;

	bool bCursorShown = false;
	if (!IsActiveHostMatchPod(&bCursorShown))
		return false;

	if (bIsNetErr)
	{
		int FailureType = -1;
		bool bIsServer = false;
		ReadNetworkErrorParamsPod(Params, &FailureType, &bIsServer);
		char EventBuf[64] = {};
		snprintf(EventBuf, sizeof(EventBuf), "HandleNetworkError(%d)", FailureType);
		RecordShieldedEvent(EventBuf);
		DX12::Log("[Network][HostShield] suppressed HandleNetworkError(type=%d, bIsServer=%d)", FailureType, (int)bIsServer);
		return true;
	}

	if (bIsTravelErr)
	{
		int FailureType = -1;
		ReadTravelErrorParamsPod(Params, &FailureType);
		char EventBuf[64] = {};
		snprintf(EventBuf, sizeof(EventBuf), "HandleTravelError(%d)", FailureType);
		RecordShieldedEvent(EventBuf);
		DX12::Log("[Network][HostShield] suppressed HandleTravelError(type=%d)", FailureType);
		return true;
	}

	if (bIsHostRet)
	{
		if (bCursorShown)
		{
			DX12::Log("[Network][HostShield] allowed manual ReturnToMainMenuHost (cursor=1)");
			return false;
		}
		RecordShieldedEvent("ReturnToMainMenuHost");
		DX12::Log("[Network][HostShield] suppressed ReturnToMainMenuHost (cursor=0)");
		return true;
	}

	if (bIsClientRet)
	{
		if (bCursorShown)
		{
			DX12::Log("[Network][HostShield] allowed manual ClientReturnToMainMenuWithTextReason (cursor=1)");
			return false;
		}
		RecordShieldedEvent("ClientReturnToMainMenuWithTextReason");
		DX12::Log("[Network][HostShield] suppressed ClientReturnToMainMenuWithTextReason (cursor=0)");
		return true;
	}

	return false;
}

void Cheats::UpdateNetworkStabilizer()
{
	const uint64_t NowMs = GetTickCount64();
	UWorld* LiveWorld = GVars.World;
	const bool bWorldChanged = (LiveWorld != g_LastObservedWorld);
	if (bWorldChanged)
		g_LastObservedWorld = LiveWorld;

	NetworkApplySignature CurSig;
	CurSig.bInitialized = true;
	CurSig.bEnabled = CVars.NetworkStabilizer;
	CurSig.ConnectionTimeout = NetworkSettings.ConnectionTimeout;
	CurSig.InitialConnectTimeout = NetworkSettings.InitialConnectTimeout;
	CurSig.KeepAliveTime = NetworkSettings.KeepAliveTime;
	CurSig.MaxClientRate = NetworkSettings.MaxClientRate;
	CurSig.DisableLocalTimeouts = NetworkSettings.DisableLocalTimeouts;
	CurSig.HighPingSmoothing = NetworkSettings.HighPingSmoothing;
	CurSig.SteamForceIceP2P = NetworkSettings.SteamForceIceP2P;
	CurSig.SteamAutoBestRelay = NetworkSettings.SteamAutoBestRelay;
	CurSig.SteamRelayCluster = TextVars.SteamRelayCluster;
	CurSig.EosRelayControl = NetworkSettings.EosRelayControl;
	CurSig.EosEnlargePacketQueue = NetworkSettings.EosEnlargePacketQueue;

	const bool bSigChanged = !SignatureMatches(CurSig, g_LastApplySig);
	const bool bNeedTelemetry = NetworkSettings.ShowNetworkHUD || GUI::ShowMenu;
	const bool bForcePopRefresh = g_SteamPopRefreshRequested.exchange(false, std::memory_order_acq_rel);
	const bool bForceEosNatRefresh = g_EosNatRefreshRequested.exchange(false, std::memory_order_acq_rel);

	if (!bSigChanged && !bWorldChanged && !bForcePopRefresh && !bForceEosNatRefresh && (NowMs - g_LastUpdateMs) < 250)
		return;
	g_LastUpdateMs = NowMs;

	// Schedule EOS P2P control / notification sync on UE GameThread
	ResolveEosP2PApi();
	const bool bHasEosSession = g_EosApi.bAvailable &&
		(g_EosP2PHandle.load(std::memory_order_relaxed) != nullptr) &&
		(g_EosLocalUserId.load(std::memory_order_relaxed) != nullptr);
	const bool bEosPeriodic = (g_LastEosPollMs == 0 || (NowMs - g_LastEosPollMs) >= 2000);
	if (bHasEosSession && (bForceEosNatRefresh || bSigChanged || bWorldChanged || bEosPeriodic))
	{
		bool Expected = false;
		if (g_EosSyncQueued.compare_exchange_strong(Expected, true, std::memory_order_acq_rel))
		{
			g_LastEosPollMs = NowMs;
			const bool bEosEnabled = CVars.NetworkStabilizer;
			const int EosRc = NetworkSettings.EosRelayControl;
			const bool bEosQueue = NetworkSettings.EosEnlargePacketQueue;
			Cheats::EnqueueGameThreadAction([bEosEnabled, EosRc, bEosQueue, bForceEosNatRefresh]()
			{
				SyncEosP2POnGameThread(bEosEnabled, EosRc, bEosQueue, bForceEosNatRefresh);
				g_EosSyncQueued.store(false, std::memory_order_release);
			});
		}
	}

	// Resolve & refresh SteamNetworkingUtils004 POP ping data when needed
	CacheHostShieldFunctionIndicesPod();
	ResolveSteamNetUtilsApi();
	void* SteamUtils = GetSteamNetUtilsPod();
	g_SteamUtilsAvailable = (SteamUtils != nullptr);

	const bool bShouldQueryPops = SteamUtils &&
		(bForcePopRefresh ||
		 ((bNeedTelemetry || NetworkSettings.SteamAutoBestRelay) &&
		  (g_LastSteamPopQueryMs == 0 || (NowMs - g_LastSteamPopQueryMs) >= 5000)));
	if (bShouldQueryPops)
	{
		g_LastSteamPopQueryMs = NowMs;
		PodSteamPop RawPops[128] = {};
		int Status = 0;
		const int RawCount = QuerySteamPopsPod(SteamUtils, bForcePopRefresh, &Status, RawPops, 128);
		g_SteamRelayStatus = Status;

		std::vector<SteamPopEntry> ValidPops;
		ValidPops.reserve(RawCount);
		for (int i = 0; i < RawCount; ++i)
		{
			const int BestPing = (RawPops[i].PingMs > 0) ? RawPops[i].PingMs : RawPops[i].DirectPingMs;
			if (BestPing > 0 && BestPing < 1000)
			{
				std::string Code = DecodeSteamPopId(RawPops[i].PopId);
				if (!Code.empty())
				{
					SteamPopEntry Entry;
					Entry.Code = std::move(Code);
					Entry.PingMs = BestPing;
					Entry.DirectPingMs = RawPops[i].DirectPingMs;
					ValidPops.push_back(std::move(Entry));
				}
			}
		}

		std::sort(ValidPops.begin(), ValidPops.end(), [](const SteamPopEntry& A, const SteamPopEntry& B)
		{
			if (A.PingMs != B.PingMs)
				return A.PingMs < B.PingMs;
			return A.Code < B.Code;
		});

		if (ValidPops.size() > 12)
			ValidPops.resize(12);
		g_CachedTopSteamPops = std::move(ValidPops);

		if (bForcePopRefresh || (!g_LoggedInitialSteamPops && !g_CachedTopSteamPops.empty()))
		{
			g_LoggedInitialSteamPops = true;
			const char* B0 = g_CachedTopSteamPops.size() > 0 ? g_CachedTopSteamPops[0].Code.c_str() : "none";
			const int P0 = g_CachedTopSteamPops.size() > 0 ? g_CachedTopSteamPops[0].PingMs : -1;
			const char* B1 = g_CachedTopSteamPops.size() > 1 ? g_CachedTopSteamPops[1].Code.c_str() : "none";
			const int P1 = g_CachedTopSteamPops.size() > 1 ? g_CachedTopSteamPops[1].PingMs : -1;
			const char* B2 = g_CachedTopSteamPops.size() > 2 ? g_CachedTopSteamPops[2].Code.c_str() : "none";
			const int P2 = g_CachedTopSteamPops.size() > 2 ? g_CachedTopSteamPops[2].PingMs : -1;
			DX12::Log("[Network][Steam] sdrStatus=%d topPops=%d best=%s(%dms) %s(%dms) %s(%dms)",
				g_SteamRelayStatus,
				static_cast<int>(g_CachedTopSteamPops.size()),
				B0, P0, B1, P1, B2, P2);
		}
	}

	int PatchedCount = 0;

	if (CVars.NetworkStabilizer)
	{
		const bool bShouldFullScan = bSigChanged || bWorldChanged || !g_WasStabilizerEnabled || (NowMs - g_LastScanMs) >= 1000;
		PodDriverScanResult Scan{};
		if (bShouldFullScan)
		{
			g_LastScanMs = NowMs;
			ScanAllNetDriversPod(LiveWorld, &Scan);
		}
		else
		{
			UNetDriver* LiveND = GetWorldNetDriverPod(LiveWorld);
			if (LiveND)
				Scan.Drivers[Scan.Count++] = LiveND;
		}

		std::lock_guard<std::mutex> Lock(g_NetBackupMutex);

		for (int i = 0; i < Scan.Count; ++i)
		{
			UNetDriver* ND = Scan.Drivers[i];
			if (!ND)
				continue;

			if (g_SavedNetDrivers.find(ND) == g_SavedNetDrivers.end())
			{
				SavedNetDriverState Backup{};
				if (ReadNetDriverStatePod(ND, &Backup))
					g_SavedNetDrivers.emplace(ND, Backup);
			}

			if (ApplyNetDriverStatePod(
				ND,
				NetworkSettings.ConnectionTimeout,
				NetworkSettings.InitialConnectTimeout,
				NetworkSettings.KeepAliveTime,
				NetworkSettings.MaxClientRate,
				NetworkSettings.DisableLocalTimeouts))
			{
				++PatchedCount;
			}

			UNetConnection* Conns[64] = {};
			const int ConnCount = GatherDriverConnectionsPod(ND, Conns, 64);
			for (int c = 0; c < ConnCount; ++c)
			{
				UNetConnection* Conn = Conns[c];
				if (!Conn)
					continue;
				if (g_SavedNetConnections.find(Conn) == g_SavedNetConnections.end())
				{
					SavedNetConnectionState ConnBackup{};
					if (ReadNetConnectionStatePod(Conn, &ConnBackup))
						g_SavedNetConnections.emplace(Conn, ConnBackup);
				}
				ApplyNetConnectionStatePod(Conn, NetworkSettings.MaxClientRate);
			}
		}

		if (PatchedCount == 0)
			PatchedCount = static_cast<int>(g_SavedNetDrivers.size());

		// Also keep live Engine->NetClientTicksPerSecond >= 60.0f
		UEngine* Eng = nullptr;
		float OrigTicks = 0.0f;
		if (!g_SavedEngineNetTicks.bSaved)
		{
			if (ReadAndPatchEngineNetTicksPod(&Eng, &OrigTicks, true))
			{
				g_SavedEngineNetTicks.bSaved = true;
				g_SavedEngineNetTicks.Engine = Eng;
				g_SavedEngineNetTicks.OrigTicks = OrigTicks;
			}
		}
		else
		{
			ReadAndPatchEngineNetTicksPod(nullptr, nullptr, true);
		}

		// Tune AGameNetworkManager if HighPingSmoothing enabled
		AGameNetworkManager* NM = GetWorldNetworkManagerPod(LiveWorld);
		if (NetworkSettings.HighPingSmoothing)
		{
			if (NM)
			{
				if (g_SavedNetworkManagers.find(NM) == g_SavedNetworkManagers.end())
				{
					SavedNetworkManagerState NmBackup{};
					if (ReadNetworkManagerStatePod(NM, &NmBackup))
						g_SavedNetworkManagers.emplace(NM, NmBackup);
				}
				ApplyNetworkManagerStatePod(NM, NetworkSettings.MaxClientRate);
			}
		}
		else if (g_WasHighPingSmoothing)
		{
			RestoreNetworkManagersLocked();
		}

		// Patch AReadyOrNotGameSession::ClientNetSpeed when acting as Host
		if (AReadyOrNotGameSession* GS = GetWorldGameSessionPod(LiveWorld))
		{
			if (g_SavedGameSessions.find(GS) == g_SavedGameSessions.end())
			{
				int32 OrigSpeed = 0;
				if (ReadAndPatchGameSessionPod(GS, NetworkSettings.MaxClientRate, &OrigSpeed))
					g_SavedGameSessions.emplace(GS, OrigSpeed);
			}
			else
			{
				ReadAndPatchGameSessionPod(GS, NetworkSettings.MaxClientRate, nullptr);
			}
		}

		// Apply SteamNetworkingUtils004 ICE P2P priority & SDR relay cluster lock
		if (SteamUtils)
		{
			bool bAppliedAny = false;
			bool bIceOk = false;
			bool bClusterOk = false;

			if (!g_WasStabilizerEnabled || g_SteamIceApplied != NetworkSettings.SteamForceIceP2P || bSigChanged)
			{
				bIceOk = ApplySteamIceConfigPod(SteamUtils, NetworkSettings.SteamForceIceP2P);
				bAppliedAny = true;
				if (bIceOk)
				{
					g_SteamIceApplied = NetworkSettings.SteamForceIceP2P;
					g_SteamConfigDirty = true;
				}
			}

			std::string DesiredCluster = TextVars.SteamRelayCluster;
			if (NetworkSettings.SteamAutoBestRelay && !g_CachedTopSteamPops.empty())
				DesiredCluster = g_CachedTopSteamPops[0].Code;

			if (!g_WasStabilizerEnabled || DesiredCluster != g_ActiveSteamCluster)
			{
				bClusterOk = ApplySteamRelayClusterPod(SteamUtils, DesiredCluster.c_str());
				bAppliedAny = true;
				if (bClusterOk)
				{
					g_ActiveSteamCluster = DesiredCluster;
					g_SteamConfigDirty = true;
				}
			}

			if (bAppliedAny)
			{
				DX12::Log("[Network][Steam] applied ice=%d(ok=%d) cluster='%s'(ok=%d)",
					(int)NetworkSettings.SteamForceIceP2P, (int)bIceOk,
					DesiredCluster.c_str(), (int)bClusterOk);
			}
		}

		g_WasStabilizerEnabled = true;
		g_WasHighPingSmoothing = NetworkSettings.HighPingSmoothing;
		g_LastApplySig = CurSig;
	}
	else if (g_WasStabilizerEnabled)
	{
		std::lock_guard<std::mutex> Lock(g_NetBackupMutex);
		RestoreAllLocked();
		ResetSteamConfigToDefaults();
		g_EosRestoreRequested.store(true, std::memory_order_release);
		g_WasStabilizerEnabled = false;
		g_WasHighPingSmoothing = false;
		g_LastApplySig = CurSig;
		g_LastScanMs = 0;
	}
	else
	{
		g_LastApplySig = CurSig;
	}

	if (bNeedTelemetry || CVars.NetworkStabilizer)
		PublishTelemetry(LiveWorld, PatchedCount, NowMs);
}

NetworkTelemetrySnapshot Cheats::GetNetworkTelemetrySnapshot()
{
	std::lock_guard<std::mutex> Lock(g_NetTelemetryMutex);
	return g_NetTelemetry;
}

void Cheats::RenderNetworkHUD()
{
	if (!NetworkSettings.ShowNetworkHUD)
		return;

	const NetworkTelemetrySnapshot Snap = GetNetworkTelemetrySnapshot();

	static bool s_HudPosInit = false;
	static ImVec2 s_LastAppliedHudPos(-1.0f, -1.0f);
	if (!s_HudPosInit ||
		std::fabs(s_LastAppliedHudPos.x - NetworkSettings.HudPosition.x) > 0.5f ||
		std::fabs(s_LastAppliedHudPos.y - NetworkSettings.HudPosition.y) > 0.5f)
	{
		ImGui::SetNextWindowPos(NetworkSettings.HudPosition, ImGuiCond_Always);
		s_LastAppliedHudPos = NetworkSettings.HudPosition;
		s_HudPosInit = true;
	}

	ImGui::SetNextWindowBgAlpha(0.55f);
	ImGui::Begin(
		Localization::T("NET_HUD_TITLE"),
		nullptr,
		ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoCollapse);

	const ImVec2 WinPos = ImGui::GetWindowPos();
	if (std::fabs(WinPos.x - s_LastAppliedHudPos.x) > 0.5f ||
		std::fabs(WinPos.y - s_LastAppliedHudPos.y) > 0.5f)
	{
		NetworkSettings.HudPosition = WinPos;
		s_LastAppliedHudPos = WinPos;
	}

	if (!Snap.bHasNetDriver)
	{
		ImGui::TextColored(ImVec4(0.75f, 0.75f, 0.75f, 1.0f), "%s", Localization::T("NET_STATUS_OFFLINE"));
	}
	else
	{
		const char* RoleText = Snap.bIsClient ? Localization::T("NET_ROLE_CLIENT") :
			(Snap.bIsHost ? Localization::T("NET_ROLE_HOST") : Localization::T("NET_ROLE_UNKNOWN"));
		if (Snap.bIsHost)
			ImGui::Text("%s (%d) | %s", RoleText, Snap.ClientCount, Snap.DriverClassName.c_str());
		else
			ImGui::Text("%s | %s", RoleText, Snap.DriverClassName.c_str());

		ImVec4 PingColor = ImVec4(0.3f, 1.0f, 0.3f, 1.0f);
		if (Snap.PingMs >= 200.0f)
			PingColor = ImVec4(1.0f, 0.3f, 0.3f, 1.0f);
		else if (Snap.PingMs >= 100.0f)
			PingColor = ImVec4(1.0f, 0.85f, 0.2f, 1.0f);

		ImGui::TextColored(PingColor, "%s: %.0f ms", Localization::T("NET_PING"), Snap.PingMs);
		ImGui::SameLine();
		ImGui::Text("| %s: %d%%/%d%%", Localization::T("NET_LOSS_SHORT"), Snap.InLossPct, Snap.OutLossPct);

		ImGui::Text("%s: %.1f KB/s | TO:%.0fs KA:%.2fs",
			Localization::T("NET_SPEED"),
			Snap.CurrentNetSpeed / 1000.0f,
			Snap.ActiveConnectionTimeout,
			Snap.ActiveKeepAliveTime);

		if (Snap.bStabilizerApplied)
		{
			ImGui::TextColored(ImVec4(0.25f, 1.0f, 0.55f, 1.0f), "%s (%d)", Localization::T("NET_BADGE_ACTIVE"), Snap.PatchedDrivers);
			if (!Snap.ActiveSteamRelayCluster.empty())
			{
				ImGui::SameLine();
				ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "| SDR: %s", Snap.ActiveSteamRelayCluster.c_str());
			}
			if (Snap.HostShieldBlockedCount > 0)
			{
				ImGui::SameLine();
				ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.2f, 1.0f), "| %s: %d", Localization::T("NET_HUD_SHIELD"), Snap.HostShieldBlockedCount);
			}
		}
		else
		{
			ImGui::TextColored(ImVec4(0.75f, 0.75f, 0.75f, 1.0f), "%s", Localization::T("NET_BADGE_STANDBY"));
		}

		if (Snap.bEosP2PAvailable)
		{
			const char* NatShort = "NAT?";
			ImVec4 NatColor = ImVec4(0.75f, 0.75f, 0.75f, 1.0f);
			if (Snap.EosNatType == 1) { NatShort = "Open/NAT1"; NatColor = ImVec4(0.3f, 1.0f, 0.45f, 1.0f); }
			else if (Snap.EosNatType == 2) { NatShort = "Mod/NAT2"; NatColor = ImVec4(1.0f, 0.85f, 0.2f, 1.0f); }
			else if (Snap.EosNatType == 3) { NatShort = "Strict/NAT3"; NatColor = ImVec4(1.0f, 0.35f, 0.35f, 1.0f); }

			ImGui::TextColored(NatColor, "EOS: %s", NatShort);
			if (Snap.EosConnectionType == 1)
			{
				ImGui::SameLine();
				ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.45f, 1.0f), "%s", Localization::T("NET_LINK_DIRECT"));
			}
			else if (Snap.EosConnectionType == 2)
			{
				ImGui::SameLine();
				ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.2f, 1.0f), "%s", Localization::T("NET_LINK_RELAY"));
			}
		}

		if (Snap.bIsClient && NetworkSettings.EnableHostGeoIp && !Snap.HostIp.empty())
		{
			if (!Snap.HostCountry.empty())
			{
				const bool bIsRelay = (Snap.EosConnectionType == 2) || (Snap.EosConnectionType == 0 && Snap.bHostIpLikelyRelay);
				const char* LinkTag = bIsRelay
					? Localization::T("NET_LINK_RELAY")
					: Localization::T("NET_LINK_DIRECT");
				if (!Snap.HostCity.empty())
					ImGui::Text("%s: %s / %s (%s) %s", Localization::T("NET_HUD_HOST"), Snap.HostCountry.c_str(), Snap.HostCity.c_str(), Snap.HostCountryCode.c_str(), LinkTag);
				else
					ImGui::Text("%s: %s (%s) %s", Localization::T("NET_HUD_HOST"), Snap.HostCountry.c_str(), Snap.HostCountryCode.c_str(), LinkTag);
			}
			else if (Snap.bHostGeoPending)
			{
				ImGui::Text("%s: %s (...)", Localization::T("NET_HUD_HOST"), Snap.HostIp.c_str());
			}
		}

		if (Snap.bIsClient && Snap.HostSilenceSeconds >= 2.0f)
		{
			const ImVec4 WarnColor = (Snap.HostSilenceSeconds >= 8.0f) ?
				ImVec4(1.0f, 0.25f, 0.25f, 1.0f) : ImVec4(1.0f, 0.85f, 0.2f, 1.0f);
			ImGui::TextColored(WarnColor, "%s: %.1fs", Localization::T("NET_HOST_SILENCE"), Snap.HostSilenceSeconds);
		}
	}

	if (NetworkSettings.ShowHudPlayers && !Snap.RoomPlayers.empty())
	{
		ImGui::Separator();
		ImGui::Text("%s (%d)", Localization::T("NET_HUD_PLAYERS"), static_cast<int>(Snap.RoomPlayers.size()));
		for (const auto& P : Snap.RoomPlayers)
		{
			const char* Tag = "";
			if (P.bIsLocal && P.bIsHost)
				Tag = Localization::T("NET_TAG_YOU_HOST");
			else if (P.bIsLocal)
				Tag = Localization::T("NET_TAG_YOU");
			else if (P.bIsHost)
				Tag = Localization::T("NET_TAG_HOST");

			ImVec4 PingColor = ImVec4(0.3f, 1.0f, 0.3f, 1.0f);
			if (P.bIsHost && P.PingMs < 0.5f)
				PingColor = ImVec4(0.45f, 0.9f, 1.0f, 1.0f);
			else if (P.PingMs >= 200.0f)
				PingColor = ImVec4(1.0f, 0.3f, 0.3f, 1.0f);
			else if (P.PingMs >= 100.0f)
				PingColor = ImVec4(1.0f, 0.85f, 0.2f, 1.0f);

			if (P.bIsDead)
			{
				ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 0.85f), "%s", P.Name.c_str());
				const ImVec2 Min = ImGui::GetItemRectMin();
				const ImVec2 Max = ImGui::GetItemRectMax();
				const float MidY = (Min.y + Max.y) * 0.5f;
				ImGui::GetWindowDrawList()->AddLine(
					ImVec2(Min.x - 1.0f, MidY),
					ImVec2(Max.x + 1.0f, MidY),
					IM_COL32(235, 75, 75, 230),
					1.5f);
			}
			else
			{
				ImGui::TextUnformatted(P.Name.c_str());
			}

			if (Tag[0] != '\0')
			{
				ImGui::SameLine();
				if (P.bIsDead)
					ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 0.8f), "%s", Tag);
				else
					ImGui::TextUnformatted(Tag);
			}

			if (!Snap.bLocalPlayerDead && P.bSpectatingMe)
			{
				ImGui::SameLine();
				ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.25f, 1.0f), "%s", Localization::T("NET_TAG_SPECTATING"));
			}

			ImGui::SameLine();
			ImGui::TextColored(PingColor, "- %.0f ms", P.PingMs);
		}
	}

	if (!Snap.bLocalPlayerDead && !Snap.SpectatingMePlayers.empty())
	{
		ImGui::Separator();
		std::string Joined;
		for (size_t i = 0; i < Snap.SpectatingMePlayers.size(); ++i)
		{
			if (i > 0) Joined += ", ";
			Joined += Snap.SpectatingMePlayers[i];
		}
		ImGui::TextColored(
			ImVec4(1.0f, 0.85f, 0.2f, 1.0f),
			"%s (%d): %s",
			Localization::T("NET_HUD_SPECTATING_ME"),
			static_cast<int>(Snap.SpectatingMePlayers.size()),
			Joined.c_str());
	}

	ImGui::End();
}
