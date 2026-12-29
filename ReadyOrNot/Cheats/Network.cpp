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
	using tSteamGetPOPCount = int(__cdecl*)(void* self);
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
		tSteamGetPOPCount GetPOPCount = nullptr;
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

	// ---- WinSock UDP peer capture + async WinHTTP GeoIP ----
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
		uint32_t Pkts = 0;
		uint64_t LastMs = 0;
	};

	constexpr int kMaxPeerSlots = 16;
	std::atomic<bool> g_TrackUdpPeers{ false };
	std::atomic_flag g_PeerTableLock = ATOMIC_FLAG_INIT;
	PeerSlot g_PeerSlots[kMaxPeerSlots] = {};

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

	void RecordPeerSockAddr(const void* To, int ToLen)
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

		for (int i = 0; i < kMaxPeerSlots; ++i)
		{
			PeerSlot& S = g_PeerSlots[i];
			if (S.IpHost == IpHost && S.Port == Port)
			{
				if (NowMs - S.LastMs > 5000)
					S.Pkts = 1;
				else
					++S.Pkts;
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
			g_PeerSlots[TargetIdx].IpHost = IpHost;
			g_PeerSlots[TargetIdx].Port = Port;
			g_PeerSlots[TargetIdx].Pkts = 1;
			g_PeerSlots[TargetIdx].LastMs = NowMs;
		}

		g_PeerTableLock.clear(std::memory_order_release);
	}

	void ClearPeerTable()
	{
		while (g_PeerTableLock.test_and_set(std::memory_order_acquire)) {}
		for (int i = 0; i < kMaxPeerSlots; ++i)
			g_PeerSlots[i] = PeerSlot{};
		g_PeerTableLock.clear(std::memory_order_release);
	}

	bool GetDominantPeer(uint64_t NowMs, std::string& OutIp, uint16_t& OutPort)
	{
		OutIp.clear();
		OutPort = 0;
		PeerSlot Best{};

		while (g_PeerTableLock.test_and_set(std::memory_order_acquire)) {}
		for (int i = 0; i < kMaxPeerSlots; ++i)
		{
			const PeerSlot& S = g_PeerSlots[i];
			if (S.IpHost == 0 || S.Pkts < 3)
				continue;
			if (NowMs < S.LastMs || (NowMs - S.LastMs) > 4000)
				continue;
			if (S.Pkts > Best.Pkts || (S.Pkts == Best.Pkts && S.LastMs > Best.LastMs))
				Best = S;
		}
		g_PeerTableLock.clear(std::memory_order_release);

		if (Best.IpHost == 0)
			return false;

		char Buf[32] = {};
		snprintf(Buf, sizeof(Buf), "%u.%u.%u.%u",
			(Best.IpHost >> 24) & 0xFF,
			(Best.IpHost >> 16) & 0xFF,
			(Best.IpHost >> 8) & 0xFF,
			Best.IpHost & 0xFF);
		OutIp = Buf;
		OutPort = Best.Port;
		return true;
	}

	int WINAPI hkSendTo(UINT_PTR s, const char* buf, int len, int flags, const void* to, int tolen)
	{
		WsHookScope Scope;
		if (g_TrackUdpPeers.load(std::memory_order_relaxed) && !Cleaning.load(std::memory_order_relaxed) && to && tolen >= 16)
			RecordPeerSockAddr(to, tolen);
		return oSendTo ? oSendTo(s, buf, len, flags, to, tolen) : -1;
	}

	int WINAPI hkWSASendTo(UINT_PTR s, void* lpBuffers, DWORD dwBufferCount, DWORD* lpNumberOfBytesSent,
		DWORD dwFlags, const void* lpTo, int iTolen, void* lpOverlapped, void* lpCompletionRoutine)
	{
		WsHookScope Scope;
		if (g_TrackUdpPeers.load(std::memory_order_relaxed) && !Cleaning.load(std::memory_order_relaxed) && lpTo && iTolen >= 16)
			RecordPeerSockAddr(lpTo, iTolen);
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

	bool ReadPlayerStateInfoPod(APlayerState* PS, APlayerController* LocalPC, float* OutPingMs, bool* OutIsLocal)
	{
		if (OutPingMs) *OutPingMs = 0.0f;
		if (OutIsLocal) *OutIsLocal = false;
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
			if (OutPingMs) *OutPingMs = Ping;
			if (OutIsLocal) *OutIsLocal = (LocalPC && IsValidUObjectPod(LocalPC) && LocalPC->PlayerState == PS);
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
		g_SteamApi.GetPOPCount = reinterpret_cast<tSteamGetPOPCount>(GetProcAddress(hSteam, "SteamAPI_ISteamNetworkingUtils_GetPOPCount"));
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
			A.SteamRelayCluster == B.SteamRelayCluster;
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

		if (bAllowPE && GVars.GameState && NetworkSettings.ShowHudPlayers &&
			(NetworkSettings.ShowNetworkHUD || GUI::ShowMenu))
		{
			APlayerState* States[16] = {};
			const int StateCount = GatherRoomPlayerStatesPod(GVars.GameState, States, 16);
			Snap.RoomPlayers.reserve(StateCount);
			for (int i = 0; i < StateCount; ++i)
			{
				APlayerState* PS = States[i];
				float PingMs = 0.0f;
				bool bIsLocal = false;
				if (!ReadPlayerStateInfoPod(PS, GVars.PlayerController, &PingMs, &bIsLocal))
					continue;
				std::string Name = ReadPlayerStateNameSafe(PS);
				if (Name.empty())
					Name = "Player";

				NetworkPlayerEntry Entry;
				Entry.Name = std::move(Name);
				Entry.PingMs = PingMs;
				Entry.bIsLocal = bIsLocal;
				Entry.bIsHost = (bIsLocal && Snap.bIsHost) || (!bIsLocal && Snap.bIsClient && PingMs < 0.5f);
				Snap.RoomPlayers.push_back(std::move(Entry));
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
	g_WasStabilizerEnabled = false;
	g_WasHighPingSmoothing = false;
	g_LastApplySig = NetworkApplySignature{};
	g_LastScanMs = 0;
}

void Cheats::RefreshSteamPopPings()
{
	g_SteamPopRefreshRequested.store(true, std::memory_order_release);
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

	const bool bSigChanged = !SignatureMatches(CurSig, g_LastApplySig);
	const bool bNeedTelemetry = NetworkSettings.ShowNetworkHUD || GUI::ShowMenu;
	const bool bForcePopRefresh = g_SteamPopRefreshRequested.exchange(false, std::memory_order_acq_rel);

	if (!bSigChanged && !bWorldChanged && !bForcePopRefresh && (NowMs - g_LastUpdateMs) < 250)
		return;
	g_LastUpdateMs = NowMs;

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

		if (Snap.bIsClient && NetworkSettings.EnableHostGeoIp && !Snap.HostIp.empty())
		{
			if (!Snap.HostCountry.empty())
			{
				const char* LinkTag = Snap.bHostIpLikelyRelay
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

			if (Tag[0] != '\0')
				ImGui::Text("%s %s", P.Name.c_str(), Tag);
			else
				ImGui::TextUnformatted(P.Name.c_str());
			ImGui::SameLine();
			ImGui::TextColored(PingColor, "- %.0f ms", P.PingMs);
		}
	}

	ImGui::End();
}
