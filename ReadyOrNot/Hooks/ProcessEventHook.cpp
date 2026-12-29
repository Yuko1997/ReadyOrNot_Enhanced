#include "pch.h"
#include "Engine.h"
#include "EngineHooks.h"
#include "OverlayWindow.h"
#include "DX12Backend.hpp"

using tProcessEvent = void(*)(const UObject*, UFunction*, void*);
tProcessEvent oProcessEvent = nullptr;

using tIsInLobbyFiringRange = bool(*)(AActor*);
tIsInLobbyFiringRange oIsInLobbyFiringRange = nullptr;

using tGetPersonaName = const char*(__fastcall*)(void* Self);
tGetPersonaName oGetPersonaName = nullptr;

using tGetFriendPersonaName = const char*(__fastcall*)(void* Self, uint64_t SteamIdFriend);
tGetFriendPersonaName oGetFriendPersonaName = nullptr;

static uint64_t g_LocalSteamId = 0;
static std::mutex g_OriginalSteamNameMutex;
static std::string g_OriginalSteamPersonaName;

extern std::atomic<bool> Cleaning;
extern std::atomic<int> g_ProcessEventCount;
std::atomic<int> g_LobbyFiringRangeHookCount = 0;
std::atomic<int> g_SteamNameHookCount = 0;

namespace
{
	struct ProcessEventScope
	{
		explicit ProcessEventScope(std::atomic<int>& C) : Counter(C) { Counter.fetch_add(1); }
		~ProcessEventScope() { Counter.fetch_sub(1); }
		std::atomic<int>& Counter;
	};

	bool SafeLocalHasAuthority()
	{
		__try
		{
			UWorld* LiveWorld = UWorld::GetWorld();
			if (!LiveWorld || LiveWorld != GVars.World)
				return false;

			APlayerController* PC = GVars.PlayerController;
			if (!PC || !Utils::IsValidActor(PC))
				return false;

			return PC->Role == ENetRole::ROLE_Authority;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	void* FindIsInLobbyFiringRangeAddr()
	{
		const uint8_t* Base = reinterpret_cast<const uint8_t*>(InSDKUtils::GetImageBase());
		if (!Base)
			return nullptr;

		const auto* Dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(Base);
		if (Dos->e_magic != IMAGE_DOS_SIGNATURE)
			return nullptr;

		const auto* Nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(Base + Dos->e_lfanew);
		if (Nt->Signature != IMAGE_NT_SIGNATURE)
			return nullptr;

		const IMAGE_SECTION_HEADER* Sec = IMAGE_FIRST_SECTION(Nt);
		const uint8_t* TextStart = nullptr;
		size_t TextSize = 0;
		for (WORD i = 0; i < Nt->FileHeader.NumberOfSections; ++i)
		{
			if (std::memcmp(Sec[i].Name, ".text\0\0\0", 8) == 0)
			{
				TextStart = Base + Sec[i].VirtualAddress;
				TextSize = Sec[i].Misc.VirtualSize;
				break;
			}
		}

		if (!TextStart || TextSize < 43)
			return nullptr;

		const uint8_t* TextEnd = TextStart + TextSize;
		static constexpr int kPattern[] = {
			0xE8, -1, -1, -1, -1,
			0x0F, 0xB6, 0xD8,
			0x48, 0x85, 0xFF,
			0x74, -1,
			0x80, 0xBF, 0x16, 0x21, 0x00, 0x00, 0x00,
			0x74, -1,
			0x84, 0xDB,
			0x74, -1,
			0x48, 0x8B, 0xCF,
			0xE8, -1, -1, -1, -1,
			0x80, 0xF3, 0x01,
			0x88, 0x9F, 0x16, 0x21, 0x00, 0x00
		};
		static constexpr size_t kPatternLen = sizeof(kPattern) / sizeof(kPattern[0]);
		static constexpr uint8_t kAnchor[] = {
			0x80, 0xF3, 0x01, 0x88, 0x9F, 0x16, 0x21, 0x00, 0x00
		};
		static constexpr size_t kAnchorLen = sizeof(kAnchor);
		static constexpr size_t kAnchorOffset = kPatternLen - kAnchorLen;

		for (size_t i = kAnchorOffset; i + kAnchorLen <= TextSize; ++i)
		{
			if (TextStart[i] != kAnchor[0])
				continue;
			if (std::memcmp(TextStart + i, kAnchor, kAnchorLen) != 0)
				continue;

			const uint8_t* CallSite = TextStart + (i - kAnchorOffset);
			bool bMatch = true;
			for (size_t j = 0; j < kAnchorOffset; ++j)
			{
				if (kPattern[j] >= 0 && CallSite[j] != static_cast<uint8_t>(kPattern[j]))
				{
					bMatch = false;
					break;
				}
			}

			if (!bMatch)
				continue;

			const int32_t Rel = *reinterpret_cast<const int32_t*>(CallSite + 1);
			const uint8_t* Target = CallSite + 5 + Rel;
			if (Target >= TextStart && Target < TextEnd)
				return const_cast<uint8_t*>(Target);
		}

		return nullptr;
	}
}

bool hkIsInLobbyFiringRange(AActor* Actor)
{
	ProcessEventScope Scope(g_LobbyFiringRangeHookCount);
	if (CVars.LobbyWeapons && !g_Unloading.load(std::memory_order_acquire) && !Cleaning.load(std::memory_order_acquire) && !Utils::bIsLoading.load())
		return true;
	return oIsInLobbyFiringRange ? oIsInLobbyFiringRange(Actor) : false;
}

static std::atomic<DWORD> g_GameThreadId{ 0 };

void hkProcessEvent(const UObject* Object, UFunction* Function, void* Params)
{
	ProcessEventScope Scope(g_ProcessEventCount);
	static thread_local bool bInsideHook = false;
	if (Object && Function && g_TeardownPending.load(std::memory_order_acquire) &&
		!bInsideHook && !OverlayWindow::IsOverlayThread())
	{
		const DWORD KnownGt = g_GameThreadId.load(std::memory_order_relaxed);
		if (KnownGt == 0 || GetCurrentThreadId() == KnownGt)
		{
			if (g_TeardownPending.exchange(false, std::memory_order_acq_rel))
			{
				bInsideHook = true;
				try
				{
					Cheats::RestoreAllGameChangesOnGameThread();
				}
				catch (...)
				{
					DX12::Log("[UnloadRestore] C++ exception during GameThread restore");
				}
				g_TeardownDone.store(true, std::memory_order_release);
				bInsideHook = false;
			}
			if (oProcessEvent) oProcessEvent(Object, Function, Params);
			return;
		}
	}
	if (!Object || !Function || g_Unloading.load(std::memory_order_acquire) || Cleaning.load(std::memory_order_acquire) || bInsideHook || OverlayWindow::IsOverlayThread()) {
		if (oProcessEvent) oProcessEvent(Object, Function, Params);
		return;
	}

	bInsideHook = true;

	try {
		static std::atomic<uint64_t> g_LastGameTickMs{ 0 };

		const DWORD CurTid = GetCurrentThreadId();
		const bool bIsKnownGameThreadObj =
			Object->IsA(APlayerController::StaticClass()) ||
			Object->IsA(AHUD::StaticClass()) ||
			Object->IsA(AGameStateBase::StaticClass()) ||
			Object->IsA(APlayerCameraManager::StaticClass());
		if (bIsKnownGameThreadObj)
		{
			g_GameThreadId.store(CurTid, std::memory_order_relaxed);
		}

		const bool bIsGameThread = (CurTid == g_GameThreadId.load(std::memory_order_relaxed));
		if (bIsGameThread)
		{
			bool bIsDrawHUD = false;
			const int32 DrawHudIdx = g_ReceiveDrawHUDNameIdx.load(std::memory_order_relaxed);
			if (DrawHudIdx != 0)
			{
				if (Function->Name.ComparisonIndex == DrawHudIdx && Object->IsA(AHUD::StaticClass()))
					bIsDrawHUD = true;
			}
			else if (Object->IsA(AHUD::StaticClass()))
			{
				const std::string FuncName = Function->GetName();
				if (FuncName.find("ReceiveDrawHUD") != std::string::npos)
				{
					g_ReceiveDrawHUDNameIdx.store(Function->Name.ComparisonIndex, std::memory_order_relaxed);
					bIsDrawHUD = true;
				}
			}

			const uint64_t NowMs = GetTickCount64();
			const uint64_t LastTickMs = g_LastGameTickMs.load(std::memory_order_relaxed);
			if (bIsDrawHUD || (NowMs - LastTickMs) >= 8)
			{
				g_LastGameTickMs.store(NowMs, std::memory_order_relaxed);
				TickGameThreadFrame();
			}
		}

		if (Utils::bIsLoading.load())
		{
			bInsideHook = false;
			if (oProcessEvent) oProcessEvent(Object, Function, Params);
			return;
		}

		if (CVars.NetworkStabilizer && NetworkSettings.HostDisconnectShield &&
			Cheats::ShouldSuppressHostDisconnectEvent(Object, Function, Params))
		{
			bInsideHook = false;
			return;
		}

		const bool bHasActions = g_HasPendingGameThreadActions.load(std::memory_order_acquire);
		const bool bHasEvidence = g_HasPendingEvidence.load(std::memory_order_acquire);
		const bool bHasArrests = g_HasPendingArrests.load(std::memory_order_acquire);
		const bool bHasReports = g_HasPendingReports.load(std::memory_order_acquire);
		if (bIsGameThread && (bHasActions || bHasEvidence || bHasArrests || bHasReports) &&
			(Object == GVars.PlayerController || Object == GVars.ReadyOrNotChar || Object == GVars.GameState ||
			 Object->IsA(APlayerController::StaticClass()) || Object->IsA(AHUD::StaticClass())))
		{
			UWorld* LiveWorld = UWorld::GetWorld();
			if (!LiveWorld || LiveWorld != GVars.World)
			{
				Cheats::ClearPendingWorldQueues();
			}
			else
			{
				if (bHasActions) Cheats::FlushGameThreadActions();
				if (bHasEvidence) Cheats::TickPendingEvidence();
				if (bHasArrests) Cheats::TickPendingArrests();
				if (bHasReports) Cheats::TickPendingReports();
			}
		}

		if (CVars.LobbyWeapons && Object == GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar))
		{
			AReadyOrNotCharacter* LocalChar = GVars.ReadyOrNotChar;
			LocalChar->bActionsLocked = false;
			LocalChar->bAimLocked = false;
			LocalChar->bItemSelectionLocked = false;
			LocalChar->bWeaponAttachmentsLocked = false;
			LocalChar->bCantedSightLocked = false;

			if (LocalChar->IsA(APlayerCharacter::StaticClass()))
			{
				APlayerCharacter* PlayerChar = static_cast<APlayerCharacter*>(LocalChar);
				PlayerChar->bForceLowReady = false;
				PlayerChar->Pad_2117[1] = 0;
				if (!PlayerChar->bUserLowReady)
				{
					PlayerChar->bLowReadyPointDown = false;
					PlayerChar->bLowReadyPointUp = false;
				}
			}

			if (Params && Function->Name.ComparisonIndex != 0)
			{
				const std::string FuncName = Function->GetName();
				if (FuncName == "SetForceLowReady")
				{
					auto* P = static_cast<Params::PlayerCharacter_SetForceLowReady*>(Params);
					P->bShouldForceLowReady = false;
				}
				else if (FuncName == "Server_SetLowReady")
				{
					auto* P = static_cast<Params::PlayerCharacter_Server_SetLowReady*>(Params);
					if (!P->bIsUserLowReady)
					{
						P->bLowReady = false;
						P->bUp = false;
					}
				}
			}
		}

		if (CVars.Debug)
		{
			const std::string FuncName = Function->GetName();
			const std::string ObjName = Object->GetName();

			std::string lowerName = FuncName;
			std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(), ::tolower);

			bool bHasFunctionFilter = !TextVars.DebugFunctionNameMustInclude.empty();
			bool bHasObjectFilter = !TextVars.DebugFunctionObjectMustInclude.empty();

			bool bFunctionPass = bHasFunctionFilter && FuncName.find(TextVars.DebugFunctionNameMustInclude) != std::string::npos;
			bool bObjectPass = bHasObjectFilter && ObjName.find(TextVars.DebugFunctionObjectMustInclude) != std::string::npos;

			bool bIsBulletEvent = !bHasFunctionFilter && !bHasObjectFilter && 
								  (lowerName.find("hit") != std::string::npos || 
								   lowerName.find("impact") != std::string::npos || 
								   lowerName.find("deflect") != std::string::npos || 
								   lowerName.find("ricochet") != std::string::npos ||
								   lowerName.find("bullet") != std::string::npos ||
								   lowerName.find("damage") != std::string::npos);

			bool bShouldLog = false;
			
			if (bHasFunctionFilter || bHasObjectFilter) {
				bool fMatch = bHasFunctionFilter ? bFunctionPass : true;
				bool oMatch = bHasObjectFilter ? bObjectPass : true;
				bShouldLog = (fMatch && oMatch);
			} else {
				bShouldLog = bIsBulletEvent;
			}

			if (bShouldLog)
			{
				std::ofstream debugFile("ProcessEventLog.txt", std::ios::app);
				if (debugFile.is_open())
				{
					debugFile << "[DEBUG] Function: " << FuncName << " | Class: " << (Object->Class ? Object->Class->GetName() : "None") << " | Object: " << ObjName << "\n";
					debugFile.close();
				}
			}
		}

		if (CVars.SilentAim && g_HasSilentAimClientSeed.load(std::memory_order_acquire) &&
			Function->Name.ComparisonIndex != 0 && Params &&
			Object->IsA(ABaseMagazineWeapon::StaticClass()) &&
			static_cast<const ABaseMagazineWeapon*>(Object)->Owner == GVars.ReadyOrNotChar &&
			!SafeLocalHasAuthority())
		{
			if (Function->GetName() == "Server_HitscanHit")
			{
				auto* HitParams = static_cast<Params::BaseMagazineWeapon_Server_HitscanHit*>(Params);
				if (HitParams->Seed == g_LastSilentAimClientSeed.load(std::memory_order_acquire))
				{
					bInsideHook = false;
					return;
				}
			}
		}

		if ((CVars.NonLethalBullets || CVars.KindGun) && Function->Name.ComparisonIndex != 0 && Params)
		{
			const bool bKindGun = CVars.KindGun;
			const bool bHasAuthority = SafeLocalHasAuthority();
			const std::string FuncName = Function->GetName();

			if (!bHasAuthority && FuncName == "Server_HitscanHit" &&
				Object->IsA(ABaseMagazineWeapon::StaticClass()) &&
				GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar))
			{
				const auto* Weapon = static_cast<const ABaseMagazineWeapon*>(Object);
				if (Weapon->Owner == GVars.ReadyOrNotChar)
				{
					auto* P = static_cast<Params::BaseMagazineWeapon_Server_HitscanHit*>(Params);
					AActor* HitActor = P->HitResult.HitObjectHandle.Actor.Get();
					if (!HitActor)
					{
						if (UPrimitiveComponent* Comp = P->HitResult.Component.Get())
							HitActor = Comp->GetOwner();
					}

					if (HitActor && Utils::IsValidActor(HitActor) &&
						HitActor != GVars.ReadyOrNotChar &&
						HitActor->IsA(AReadyOrNotCharacter::StaticClass()))
					{
						auto* Target = static_cast<AReadyOrNotCharacter*>(HitActor);
						FHitResult SafeHit = P->HitResult;
						SafeHit.BoneName = UKismetStringLibrary::Conv_StringToName(L"spine_2");

						FVector HitDir(
							SafeHit.ImpactPoint.X - P->TraceBegin.X,
							SafeHit.ImpactPoint.Y - P->TraceBegin.Y,
							SafeHit.ImpactPoint.Z - P->TraceBegin.Z);
						const double LenSq = HitDir.X * HitDir.X + HitDir.Y * HitDir.Y + HitDir.Z * HitDir.Z;
						if (LenSq > 1e-6)
						{
							const double InvLen = 1.0 / std::sqrt(LenSq);
							HitDir.X *= InvLen;
							HitDir.Y *= InvLen;
							HitDir.Z *= InvLen;
						}
						else
						{
							HitDir = FVector(1.0, 0.0, 0.0);
						}

						if (bKindGun)
						{
							const bool bAlreadyHandled =
								Target->IsDeadOrUnconscious() ||
								Target->IsIncapacitated() ||
								Target->IsArrestedOrSurrendered() ||
								Target->IsSurrendered();
							if (!bAlreadyHandled)
							{
								const float CurHp = Target->GetCurrentHealth();
								float KindDmg = 35.0f;
								TSubclassOf<UDamageType> KindDmgType = Cheats::ResolveKindGunClientDamage(Target, &KindDmg);
								GVars.ReadyOrNotChar->Server_ApplyPointDamage(
									Target, KindDmg, HitDir, SafeHit,
									GVars.PlayerController,
									const_cast<ABaseMagazineWeapon*>(Weapon),
									KindDmgType);
								DX12::Log("[KindGun][Client] Hitscan->Stun target=%p hp=%.1f dmg=%.1f type=%s",
									(void*)Target, CurHp, KindDmg,
									KindDmgType.Get() ? KindDmgType.Get()->GetName().c_str() : "null");
							}
							bInsideHook = false;
							return;
						}
						else
						{
							if (Target->IsDeadOrUnconscious() || Target->IsIncapacitated())
							{
								bInsideHook = false;
								return;
							}

							const float CurHp = Target->GetCurrentHealth();
							float MaxHp = 0.0f;
							float IncapMult = 0.0f;
							if (Target->CharacterHealth && !IsBadReadPtr(Target->CharacterHealth, sizeof(void*)))
							{
								MaxHp = Target->CharacterHealth->MaxResource;
								IncapMult = Target->CharacterHealth->IncapacitationHealthMultiplier;
							}
							const float Threshold = (IncapMult > 1.0f && MaxHp > 0.0f) ? (MaxHp / IncapMult) : 15.0f;
							const float SafeIncapHp = (Threshold > 6.0f) ? (Threshold * 0.5f) : 2.0f;
							if (CurHp <= SafeIncapHp + 1.0f)
							{
								bInsideHook = false;
								return;
							}

							const float EstDmg = (Weapon->Damage > 1.0f) ? Weapon->Damage : 30.0f;
							const float MaxSafeDmg = CurHp - SafeIncapHp;
							const float SafeDmg = (MaxSafeDmg < EstDmg) ? MaxSafeDmg : EstDmg;
							if (SafeDmg < 0.5f)
							{
								bInsideHook = false;
								return;
							}

							TSubclassOf<UDamageType> DmgType = Weapon->DamageType ? Weapon->DamageType : Weapon->DefaultDamageType;
							GVars.ReadyOrNotChar->Server_ApplyPointDamage(
								Target, SafeDmg, HitDir, SafeHit,
								GVars.PlayerController,
								const_cast<ABaseMagazineWeapon*>(Weapon),
								DmgType);
							DX12::Log("[NonLethal][Client] Hitscan->Clamped target=%p hp=%.1f thresh=%.1f dmg=%.1f",
								(void*)Target, CurHp, Threshold, SafeDmg);
							bInsideHook = false;
							return;
						}
					}
				}
			}
			else if (FuncName == "Server_ApplyPointDamage")
			{
				auto* P = static_cast<Params::ReadyOrNotCharacter_Server_ApplyPointDamage*>(Params);
				if ((Object == GVars.ReadyOrNotChar || P->EventInstigator == GVars.PlayerController) &&
					P->DamagedActor && Utils::IsValidActor(P->DamagedActor) &&
					P->DamagedActor != GVars.ReadyOrNotChar &&
					P->DamagedActor->IsA(AReadyOrNotCharacter::StaticClass()))
				{
					auto* Target = static_cast<AReadyOrNotCharacter*>(P->DamagedActor);
					if (!bHasAuthority)
					{
						P->HitInfo.BoneName = UKismetStringLibrary::Conv_StringToName(L"spine_2");
						if (bKindGun)
						{
							if (Target->IsDeadOrUnconscious() || Target->IsIncapacitated() ||
								Target->IsArrestedOrSurrendered() || Target->IsSurrendered())
							{
								P->BaseDamage = 0.0f;
								bInsideHook = false;
								return;
							}
							float KindDmg = 35.0f;
							TSubclassOf<UDamageType> KindDmgType = Cheats::ResolveKindGunClientDamage(Target, &KindDmg);
							P->BaseDamage = KindDmg;
							P->DamageTypeClass = KindDmgType;
							DX12::Log("[KindGun][Client] PointDamage->Stun target=%p dmg=%.1f type=%s",
								(void*)Target, KindDmg,
								KindDmgType.Get() ? KindDmgType.Get()->GetName().c_str() : "null");
						}
						else
						{
							if (Target->IsDeadOrUnconscious() || Target->IsIncapacitated())
							{
								P->BaseDamage = 0.0f;
								bInsideHook = false;
								return;
							}
							const float CurHp = Target->GetCurrentHealth();
							float MaxHp = 0.0f;
							float IncapMult = 0.0f;
							if (Target->CharacterHealth && !IsBadReadPtr(Target->CharacterHealth, sizeof(void*)))
							{
								MaxHp = Target->CharacterHealth->MaxResource;
								IncapMult = Target->CharacterHealth->IncapacitationHealthMultiplier;
							}
							const float Threshold = (IncapMult > 1.0f && MaxHp > 0.0f) ? (MaxHp / IncapMult) : 15.0f;
							const float SafeIncapHp = (Threshold > 6.0f) ? (Threshold * 0.5f) : 2.0f;
							if (CurHp <= SafeIncapHp + 1.0f)
							{
								P->BaseDamage = 0.0f;
								bInsideHook = false;
								return;
							}
							if (CurHp - P->BaseDamage < SafeIncapHp)
								P->BaseDamage = CurHp - SafeIncapHp;
						}
					}
					else if (bKindGun)
					{
						const bool bAlreadySurrendered = Target->IsArrestedOrSurrendered() || Target->IsSurrendered();
						if (Target->IsIncapacitated() || Target->IsDeadOrUnconscious() || bAlreadySurrendered)
						{
							P->BaseDamage = 0.0f;
							if (Target->IsIncapacitated() || bAlreadySurrendered)
								Target->bGodMode = true;
						}
						else
						{
							float OrigMax = 0.0f;
							float LogicalHp = Target->GetCurrentHealth();
							float IncapMult = 0.0f;
							float SurrenderThreshold = 1.0f;
							if (Target->CharacterHealth && !IsBadReadPtr(Target->CharacterHealth, sizeof(void*)))
							{
								auto* Health = Target->CharacterHealth;
								const bool bHasBuffer = (Health->MaxResource >= kKindGunHealthBuffer * 0.5f);
								OrigMax = bHasBuffer ? (Health->MaxResource - kKindGunHealthBuffer) : Health->MaxResource;
								LogicalHp = bHasBuffer ? (Health->Resource - kKindGunHealthBuffer) : Health->Resource;
								IncapMult = Health->IncapacitationHealthMultiplier;
								SurrenderThreshold = (IncapMult > 1.0f && OrigMax > 0.0f) ? (OrigMax / IncapMult) : 1.0f;
							}

							if (LogicalHp - P->BaseDamage <= SurrenderThreshold)
							{
								P->BaseDamage = 0.0f;
								if (Target->IsA(ACyberneticCharacter::StaticClass()))
								{
									auto* CyberChar = static_cast<ACyberneticCharacter*>(Target);
									if (!CyberChar->IsArrestedOrSurrendered() && !CyberChar->IsSurrendered())
									{
										CyberChar->Surrender();
										DX12::Log("[KindGun] Surrender via Server_ApplyPointDamage target=%p dmg=%.2f logicalHp=%.2f threshold=%.2f origMax=%.2f incapMult=%.2f",
											(void*)CyberChar, P->BaseDamage, LogicalHp, SurrenderThreshold, OrigMax, IncapMult);
									}
								}
								Target->bGodMode = true;
							}
						}
					}
					else
					{
						if (Target->IsIncapacitated() || Target->IsDeadOrUnconscious())
						{
							P->BaseDamage = 0.0f;
							if (Target->IsIncapacitated())
								Target->bGodMode = true;
						}
						else
						{
							if (Target->CharacterHealth && !IsBadReadPtr(Target->CharacterHealth, sizeof(void*)))
							{
								Target->CharacterHealth->bEnableIncapacitation = 1;
							}

							const float CurHealth = Target->GetCurrentHealth();
							if (CurHealth - P->BaseDamage <= 1.0f)
							{
								if (CurHealth > 2.0f)
								{
									P->BaseDamage = CurHealth - 1.0f;
								}
								else
								{
									P->BaseDamage = 0.0f;
									if (SafeLocalHasAuthority())
										Target->Incapacitate();
									else
										Target->Server_Incapacitate();
									Target->bGodMode = true;
								}
							}
						}
					}
				}
			}
			else if (FuncName == "Multicast_TakeDamage")
			{
				if (Object != GVars.ReadyOrNotChar && Object->IsA(AReadyOrNotCharacter::StaticClass()))
				{
					auto* P = static_cast<Params::ReadyOrNotCharacter_Multicast_TakeDamage*>(Params);
					if (P->InstigatorCharacter == GVars.ReadyOrNotChar)
					{
						auto* Target = const_cast<AReadyOrNotCharacter*>(static_cast<const AReadyOrNotCharacter*>(Object));
						if (bKindGun)
						{
							if (Target->IsDeadOrUnconscious())
							{
								// Already dead/unconscious; do nothing.
							}
							else if (Target->IsIncapacitated() || Target->IsArrestedOrSurrendered() || Target->IsSurrendered())
							{
								Target->bGodMode = true;
							}
							else if (Target->CharacterHealth && !IsBadReadPtr(Target->CharacterHealth, sizeof(void*)))
							{
								auto* Health = Target->CharacterHealth;
								const bool bHasBuffer = (Health->MaxResource >= kKindGunHealthBuffer * 0.5f);
								const float OrigMax = bHasBuffer ? (Health->MaxResource - kKindGunHealthBuffer) : Health->MaxResource;
								const float LogicalHp = bHasBuffer ? (Health->Resource - kKindGunHealthBuffer) : Health->Resource;
								const float IncapMult = Health->IncapacitationHealthMultiplier;
								const float SurrenderThreshold = (IncapMult > 1.0f && OrigMax > 0.0f) ? (OrigMax / IncapMult) : 1.0f;

								if (LogicalHp <= SurrenderThreshold)
								{
									if (Target->IsA(ACyberneticCharacter::StaticClass()))
									{
										auto* CyberChar = static_cast<ACyberneticCharacter*>(Target);
										if (!CyberChar->IsArrestedOrSurrendered() && !CyberChar->IsSurrendered())
										{
											CyberChar->Surrender();
											DX12::Log("[KindGun] Surrender via Multicast_TakeDamage target=%p dmg=%.2f logicalHp=%.2f threshold=%.2f origMax=%.2f incapMult=%.2f",
												(void*)CyberChar, P->Damage, LogicalHp, SurrenderThreshold, OrigMax, IncapMult);
										}
									}
									Target->bGodMode = true;
								}
							}
						}
						else
						{
							if (Target->IsIncapacitated())
							{
								Target->bGodMode = true;
							}
							else if (!Target->IsDeadOrUnconscious() && Target->CharacterHealth && !IsBadReadPtr(Target->CharacterHealth, sizeof(void*)))
							{
								Target->CharacterHealth->bEnableIncapacitation = 1;
							}
						}
					}
				}
			}
		}

		if (CVars.SilentAim || CVars.ShootFromReticle || CVars.SpinBot || ESPSettings.BulletTracers)
		{
			if (Function->Name.ComparisonIndex != 0)
			{
				const std::string FuncName = Function->GetName();

				if (FuncName == "Server_OnFire" || FuncName == "Multicast_OnFire" || FuncName == "OnFire")
				{
					if (Object->IsA(ABaseMagazineWeapon::StaticClass()))
					{
						auto* Weapon = static_cast<const ABaseMagazineWeapon*>(Object);
						if (Weapon && Weapon->IsA(ABaseMagazineWeapon::StaticClass())) {

						bool IsLocalPlayerShot = (GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar) && Weapon->Owner == GVars.ReadyOrNotChar);

						FVector TracerStart; // Where the line starts VISUALLY (Muzzle)
						FVector Direction;
						bool ShouldAddTracer = false;

						if (FuncName == "Server_OnFire") {
							auto* P = static_cast<Params::BaseMagazineWeapon_Server_OnFire*>(Params);
							if (IsLocalPlayerShot) {
								if ((CVars.ShootFromReticle || CVars.SpinBot) && GVars.PlayerController && Utils::IsValidActor(GVars.PlayerController)) {
									FVector ReticleSpawnLoc, ReticleDir;
									if (GVars.PlayerController->DeprojectScreenPositionToWorld(
										GVars.ScreenSize.x / 2.0f + MiscSettings.ReticlePosition.x,
										GVars.ScreenSize.y / 2.0f + MiscSettings.ReticlePosition.y,
										&ReticleSpawnLoc, &ReticleDir
									)) {
										if (CVars.ThirdPerson)
											ReticleSpawnLoc = ReticleSpawnLoc + ReticleDir * (CVars.ThirdPersonDistance + 45.0f);
										P->SpawnLoc = ReticleSpawnLoc;
										P->Direction = UKismetMathLibrary::Conv_VectorToRotator(ReticleDir);
									}
								}
								if (CVars.SilentAim) Cheats::SilentAim(P, true, const_cast<ABaseMagazineWeapon*>(Weapon));
							}
						}
						else if (FuncName == "OnFire") {
							auto* P = static_cast<Params::BaseMagazineWeapon_OnFire*>(Params);
							if (IsLocalPlayerShot) {
								if ((CVars.ShootFromReticle || CVars.SpinBot) && GVars.PlayerController && Utils::IsValidActor(GVars.PlayerController)) {
									FVector ReticleSpawnLoc, ReticleDir;
									if (GVars.PlayerController->DeprojectScreenPositionToWorld(
										GVars.ScreenSize.x / 2.0f + MiscSettings.ReticlePosition.x,
										GVars.ScreenSize.y / 2.0f + MiscSettings.ReticlePosition.y,
										&ReticleSpawnLoc, &ReticleDir
									)) {
										if (CVars.ThirdPerson)
											ReticleSpawnLoc = ReticleSpawnLoc + ReticleDir * (CVars.ThirdPersonDistance + 45.0f);
										P->SpawnLoc = ReticleSpawnLoc;
										P->Direction = UKismetMathLibrary::Conv_VectorToRotator(ReticleDir);
									}
								}
								if (CVars.SilentAim) Cheats::SilentAim(P, false);
							}
						}
						else { // Multicast_OnFire
							auto* P = static_cast<Params::BaseMagazineWeapon_Multicast_OnFire*>(Params);
							TracerStart = P->SpawnLoc;
							Direction = FVector(P->DirectionNet.X, P->DirectionNet.Y, P->DirectionNet.Z);
							ShouldAddTracer = true;
						}

						if (ESPSettings.BulletTracers && ShouldAddTracer)
						{
							BulletTracer NewTracer;
							FVector MaxEnd = TracerStart + Direction * 15000.0f;
							
							NewTracer.Points.push_back(TracerStart);

							FVector CurrentTraceStart = TracerStart;
							TArray<AActor*> IgnoreActors;
							if (GVars.ReadyOrNotChar) IgnoreActors.Add(GVars.ReadyOrNotChar);

							bool bHitSolid = false;
							for (int j = 0; j < 3; j++)
							{
								FHitResult HitResult;
								if (GVars.World && GVars.World->VTable && UKismetSystemLibrary::LineTraceSingle(
									GVars.World,
									CurrentTraceStart,
									MaxEnd,
									ETraceTypeQuery::TraceTypeQuery1,
									true,
									IgnoreActors,
									EDrawDebugTrace::None,
									&HitResult,
									true,
									FLinearColor(),
									FLinearColor(),
									0.0f
								))
								{
									if (HitResult.bBlockingHit && HitResult.Location.X != 0.0f)
									{
										NewTracer.Points.push_back(HitResult.Location);
										bHitSolid = true;
										CurrentTraceStart = HitResult.Location + Direction * 3.0f;
									}
									else
									{
										NewTracer.Points.push_back(MaxEnd);
										break;
									}
								}
								else
								{
									NewTracer.Points.push_back(MaxEnd);
									break;
								}
							}

							NewTracer.CreationTime = GetMonotonicTimeSeconds();
							NewTracer.bClosed = bHitSolid;

							std::lock_guard<std::mutex> lock(TracerMutex);
							BulletTracersList.push_back(NewTracer);
						}
						}
					}
				}
			}
		}
		if (CVars.SpinBot && Object->IsA(UAnimInstance::StaticClass()) &&
			GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar) &&
			GVars.ReadyOrNotChar->Mesh && !IsBadReadPtr(GVars.ReadyOrNotChar->Mesh, sizeof(void*)) &&
			GVars.ReadyOrNotChar->Mesh->VTable &&
			Object == GVars.ReadyOrNotChar->Mesh->GetAnimInstance() &&
			Function->Name.ComparisonIndex != 0 &&
			Function->GetName() == "BlueprintUpdateAnimation")
		{
			if (oProcessEvent) oProcessEvent(Object, Function, Params);
			Cheats::ApplySpinBotAnimPose(static_cast<UAnimInstance*>(const_cast<UObject*>(Object)));
			bInsideHook = false;
			return;
		}
	}
	catch (...) {
		// Suppress exceptions
	}

	bInsideHook = false;
	if (oProcessEvent) oProcessEvent(Object, Function, Params);
}

bool Hooks::HookProcessEvent()
{
	void* ProcessEventAddr = reinterpret_cast<void*>(InSDKUtils::GetImageBase() + Offsets::ProcessEvent);

	if (MH_CreateHook(
		ProcessEventAddr,
		&hkProcessEvent,
		reinterpret_cast<void**>(&oProcessEvent)
	) != MH_OK)
	{
		return false;
	}

	if (MH_QueueEnableHook(ProcessEventAddr) != MH_OK)
		return false;

	return true;
}

bool Hooks::HookLobbyFiringRange()
{
	void* Target = FindIsInLobbyFiringRangeAddr();
	if (!Target)
	{
		DX12::Log("[Init] HookLobbyFiringRange: pattern not found");
		return false;
	}

	const uintptr_t Base = InSDKUtils::GetImageBase();
	const unsigned long long Rva = static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(Target) - Base);
	const bool bCreated = (MH_CreateHook(
		Target,
		&hkIsInLobbyFiringRange,
		reinterpret_cast<void**>(&oIsInLobbyFiringRange)
	) == MH_OK);
	const bool bEnabled = bCreated && (MH_QueueEnableHook(Target) == MH_OK);
	DX12::Log("[Init] HookLobbyFiringRange target=%p (rva=0x%llX) queued=%d", Target, Rva, (int)bEnabled);
	return bEnabled;
}

const char* __fastcall hkGetPersonaName(void* Self)
{
	ProcessEventScope Scope(g_SteamNameHookCount);
	if (CVars.CustomPlayerName && !g_Unloading.load(std::memory_order_acquire) && !Cleaning.load(std::memory_order_acquire))
	{
		static thread_local char TlsBuf[128];
		if (Cheats::CopyCustomPlayerNameUtf8(TlsBuf, sizeof(TlsBuf)))
			return TlsBuf;
	}
	return oGetPersonaName ? oGetPersonaName(Self) : "";
}

const char* __fastcall hkGetFriendPersonaName(void* Self, uint64_t SteamIdFriend)
{
	ProcessEventScope Scope(g_SteamNameHookCount);
	if (CVars.CustomPlayerName && !g_Unloading.load(std::memory_order_acquire) && !Cleaning.load(std::memory_order_acquire) && g_LocalSteamId != 0 && SteamIdFriend == g_LocalSteamId)
	{
		static thread_local char TlsBuf[128];
		if (Cheats::CopyCustomPlayerNameUtf8(TlsBuf, sizeof(TlsBuf)))
			return TlsBuf;
	}
	return oGetFriendPersonaName ? oGetFriendPersonaName(Self, SteamIdFriend) : "";
}

namespace
{
	bool SafeReadSteamPersonaName(tGetPersonaName Fn, void* Friends, char* OutBuf, size_t BufSize)
	{
		if (!Fn || !Friends || !OutBuf || BufSize == 0)
			return false;
		OutBuf[0] = '\0';
		__try
		{
			const char* RealName = Fn(Friends);
			if (!RealName || IsBadReadPtr(RealName, 1) || RealName[0] == '\0')
				return false;
			strncpy_s(OutBuf, BufSize, RealName, _TRUNCATE);
			return OutBuf[0] != '\0';
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			OutBuf[0] = '\0';
			return false;
		}
	}
}

std::string Hooks::GetOriginalSteamPersonaName()
{
	std::lock_guard<std::mutex> Lock(g_OriginalSteamNameMutex);
	return g_OriginalSteamPersonaName;
}

bool Hooks::HookSteamPersonaName()
{
	HMODULE hSteam = GetModuleHandleA("steam_api64.dll");
	if (!hSteam)
	{
		DX12::Log("[Init] HookSteamPersonaName: steam_api64.dll not loaded");
		return false;
	}

	using tGetFriends = void*(__cdecl*)();
	using tGetUser = void*(__cdecl*)();
	using tGetSteamId = uint64_t(__cdecl*)(void*);

	auto fnSteamFriends = reinterpret_cast<tGetFriends>(GetProcAddress(hSteam, "SteamAPI_SteamFriends_v017"));
	auto fnSteamUser = reinterpret_cast<tGetUser>(GetProcAddress(hSteam, "SteamAPI_SteamUser_v021"));
	auto fnGetSteamId = reinterpret_cast<tGetSteamId>(GetProcAddress(hSteam, "SteamAPI_ISteamUser_GetSteamID"));

	if (!fnSteamFriends)
	{
		DX12::Log("[Init] HookSteamPersonaName: missing SteamAPI_SteamFriends_v017");
		return false;
	}

	void* Friends = fnSteamFriends();
	if (!Friends || IsBadReadPtr(Friends, sizeof(void*)))
	{
		DX12::Log("[Init] HookSteamPersonaName: SteamFriends returned null");
		return false;
	}

	void* User = fnSteamUser ? fnSteamUser() : nullptr;
	g_LocalSteamId = (User && fnGetSteamId) ? fnGetSteamId(User) : 0;

	void** FriendsVTable = *reinterpret_cast<void***>(Friends);
	if (!FriendsVTable || IsBadReadPtr(FriendsVTable, sizeof(void*) * 8))
	{
		DX12::Log("[Init] HookSteamPersonaName: invalid Friends vtable");
		return false;
	}

	void* GetPersonaTarget = FriendsVTable[0];
	void* GetFriendPersonaTarget = FriendsVTable[7];

	if (GetPersonaTarget)
	{
		char OriginalBuf[128] = {};
		if (SafeReadSteamPersonaName(reinterpret_cast<tGetPersonaName>(GetPersonaTarget), Friends, OriginalBuf, sizeof(OriginalBuf)))
		{
			std::lock_guard<std::mutex> Lock(g_OriginalSteamNameMutex);
			if (g_OriginalSteamPersonaName.empty())
				g_OriginalSteamPersonaName = OriginalBuf;
		}
	}

	MH_STATUS c0 = MH_ERROR_DISABLED, e0 = MH_ERROR_DISABLED;
	if (GetPersonaTarget)
	{
		c0 = MH_CreateHook(GetPersonaTarget, &hkGetPersonaName, reinterpret_cast<void**>(&oGetPersonaName));
		if (c0 == MH_OK || c0 == MH_ERROR_ALREADY_CREATED)
			e0 = MH_QueueEnableHook(GetPersonaTarget);
	}

	MH_STATUS c7 = MH_ERROR_DISABLED, e7 = MH_ERROR_DISABLED;
	if (GetFriendPersonaTarget && GetFriendPersonaTarget != GetPersonaTarget)
	{
		c7 = MH_CreateHook(GetFriendPersonaTarget, &hkGetFriendPersonaName, reinterpret_cast<void**>(&oGetFriendPersonaName));
		if (c7 == MH_OK || c7 == MH_ERROR_ALREADY_CREATED)
			e7 = MH_QueueEnableHook(GetFriendPersonaTarget);
	}

	DX12::Log("[Init] HookSteamPersonaName friends=%p steamId=%llu getPersona=%p(%d/%d) getFriend=%p(%d/%d)",
		Friends,
		static_cast<unsigned long long>(g_LocalSteamId),
		GetPersonaTarget, (int)c0, (int)e0,
		GetFriendPersonaTarget, (int)c7, (int)e7);

	return (e0 == MH_OK);
}

