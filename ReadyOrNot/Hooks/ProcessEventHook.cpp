#include "pch.h"
#include "Engine.h"
#include "DX12Backend.hpp"

using tProcessEvent = void(*)(const UObject*, UFunction*, void*);
tProcessEvent oProcessEvent = nullptr;

using tIsInLobbyFiringRange = bool(*)(AActor*);
tIsInLobbyFiringRange oIsInLobbyFiringRange = nullptr;

extern std::atomic<bool> Cleaning;
extern std::atomic<int> g_ProcessEventCount;
std::atomic<int> g_LobbyFiringRangeHookCount = 0;

namespace
{
	struct ProcessEventScope
	{
		explicit ProcessEventScope(std::atomic<int>& C) : Counter(C) { Counter.fetch_add(1); }
		~ProcessEventScope() { Counter.fetch_sub(1); }
		std::atomic<int>& Counter;
	};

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
	if (CVars.LobbyWeapons && !Cleaning.load() && !Utils::bIsLoading.load())
		return true;
	return oIsInLobbyFiringRange ? oIsInLobbyFiringRange(Actor) : false;
}

void hkProcessEvent(const UObject* Object, UFunction* Function, void* Params)
{
	ProcessEventScope Scope(g_ProcessEventCount);
	static thread_local bool bInsideHook = false;
	if (!Object || !Function || Cleaning.load() || bInsideHook || Utils::bIsLoading) {
		if (oProcessEvent) oProcessEvent(Object, Function, Params);
		return;
	}

	bInsideHook = true;

	try {
		const bool bHasActions = g_HasPendingGameThreadActions.load(std::memory_order_acquire);
		const bool bHasEvidence = g_HasPendingEvidence.load(std::memory_order_acquire);
		const bool bHasArrests = g_HasPendingArrests.load(std::memory_order_acquire);
		if ((bHasActions || bHasEvidence || bHasArrests) &&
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

		if (CVars.ESP)
		{
			const int32 DrawHudIdx = g_ReceiveDrawHUDNameIdx.load(std::memory_order_relaxed);
			if (DrawHudIdx != 0)
			{
				if (Function->Name.ComparisonIndex == DrawHudIdx && Object->IsA(AHUD::StaticClass()))
					Cheats::CaptureESPOnGameThread();
			}
			else if (Object->IsA(AHUD::StaticClass()))
			{
				const std::string FuncName = Function->GetName();
				if (FuncName.find("ReceiveDrawHUD") != std::string::npos)
				{
					g_ReceiveDrawHUDNameIdx.store(Function->Name.ComparisonIndex, std::memory_order_relaxed);
					Cheats::CaptureESPOnGameThread();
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

		if (CVars.NonLethalBullets && Function->Name.ComparisonIndex != 0 && Params)
		{
			const std::string FuncName = Function->GetName();

			if (FuncName == "Server_ApplyPointDamage")
			{
				auto* P = static_cast<Params::ReadyOrNotCharacter_Server_ApplyPointDamage*>(Params);
				if ((Object == GVars.ReadyOrNotChar || P->EventInstigator == GVars.PlayerController) &&
					P->DamagedActor && Utils::IsValidActor(P->DamagedActor) &&
					P->DamagedActor != GVars.ReadyOrNotChar &&
					P->DamagedActor->IsA(AReadyOrNotCharacter::StaticClass()))
				{
					auto* Target = static_cast<AReadyOrNotCharacter*>(P->DamagedActor);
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
							Target->CharacterHealth->IncapacitationHealthMultiplier = 1.05f;
						}

						const float CurHealth = Target->GetCurrentHealth();
						if (CurHealth - P->BaseDamage <= 1.0f)
						{
							P->BaseDamage = (CurHealth > 5.0f) ? (CurHealth - 5.0f) : 0.0f;
							if (P->BaseDamage == 0.0f)
							{
								if (GVars.PlayerController && GVars.PlayerController->HasAuthority())
									Target->Incapacitate();
								else
									Target->Server_Incapacitate();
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
						if (Target->IsIncapacitated())
						{
							Target->bGodMode = true;
						}
						else if (!Target->IsDeadOrUnconscious() && Target->CharacterHealth && !IsBadReadPtr(Target->CharacterHealth, sizeof(void*)))
						{
							Target->CharacterHealth->bEnableIncapacitation = 1;
							Target->CharacterHealth->IncapacitationHealthMultiplier = 1.05f;
						}
					}
				}
			}
		}

		if (CVars.SilentAim || CVars.ShootFromReticle || ESPSettings.BulletTracers)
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
						FVector ShotStart;   // Where the bullet starts LOGICALLY (Muzzle or Reticle)
						FVector Direction;
						int32 Seed = 0;
						bool ShouldAddTracer = false;

						if (FuncName == "Server_OnFire") {
							auto* P = static_cast<Params::BaseMagazineWeapon_Server_OnFire*>(Params);
							if (IsLocalPlayerShot) {
								if (CVars.ShootFromReticle && GVars.PlayerController && Utils::IsValidActor(GVars.PlayerController)) {
									FVector ReticleSpawnLoc, ReticleDir;
									if (GVars.PlayerController->DeprojectScreenPositionToWorld(
										GVars.ScreenSize.x / 2.0f + MiscSettings.ReticlePosition.x,
										GVars.ScreenSize.y / 2.0f + MiscSettings.ReticlePosition.y,
										&ReticleSpawnLoc, &ReticleDir
									)) {
										P->SpawnLoc = ReticleSpawnLoc;
										P->Direction = UKismetMathLibrary::Conv_VectorToRotator(ReticleDir);
									}
								}
								if (CVars.SilentAim) Cheats::SilentAim(P, true);
							}
						}
						else if (FuncName == "OnFire") {
							auto* P = static_cast<Params::BaseMagazineWeapon_OnFire*>(Params);
							if (IsLocalPlayerShot) {
								if (CVars.ShootFromReticle && GVars.PlayerController && Utils::IsValidActor(GVars.PlayerController)) {
									FVector ReticleSpawnLoc, ReticleDir;
									if (GVars.PlayerController->DeprojectScreenPositionToWorld(
										GVars.ScreenSize.x / 2.0f + MiscSettings.ReticlePosition.x,
										GVars.ScreenSize.y / 2.0f + MiscSettings.ReticlePosition.y,
										&ReticleSpawnLoc, &ReticleDir
									)) {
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
							ShotStart = P->SpawnLoc;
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

							NewTracer.CreationTime = ImGui::GetTime();
							NewTracer.bClosed = bHitSolid;

							std::lock_guard<std::mutex> lock(TracerMutex);
							BulletTracersList.push_back(NewTracer);
						}
						}
					}
				}
			}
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

	if (MH_EnableHook(ProcessEventAddr) != MH_OK)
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
	const bool bEnabled = bCreated && (MH_EnableHook(Target) == MH_OK);
	DX12::Log("[Init] HookLobbyFiringRange target=%p (rva=0x%llX) ok=%d", Target, Rva, (int)bEnabled);
	return bEnabled;
}

