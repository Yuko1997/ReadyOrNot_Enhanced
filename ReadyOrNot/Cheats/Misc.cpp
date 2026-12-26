#include "pch.h"
#include "Hooks/DX12Backend.hpp"

using namespace SDK;

namespace
{
	std::mutex g_GameThreadActionMutex;
	std::vector<std::function<void()>> g_GameThreadActions;
	std::mutex g_PendingEvidenceMutex;
	std::vector<ABaseWeapon*> g_PendingEvidence;
	UWorld* g_PendingEvidenceWorld = nullptr;
	uint64_t g_LastEvidencePickupMs = 0;

	struct PendingArrestEntry
	{
		AReadyOrNotCharacter* Target = nullptr;
		uint64_t EnqueuedMs = 0;
	};
	std::mutex g_PendingArrestMutex;
	std::vector<PendingArrestEntry> g_PendingArrests;
	UWorld* g_PendingArrestWorld = nullptr;
	uint64_t g_LastPendingArrestCheckMs = 0;

	void SafePickupEvidence(AReadyOrNotCharacter* LocalChar, ABaseWeapon* Weapon)
	{
		if (!LocalChar || !Weapon) return;
		__try
		{
			LocalChar->PickupEvidence(Weapon);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] PickupEvidence exception 0x%08X (weapon=%p)", GetExceptionCode(), (void*)Weapon);
		}
	}

	void SafeInvokeAction(std::function<void()>* Action)
	{
		if (!Action || !*Action) return;
		__try
		{
			(*Action)();
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] GameThread action exception 0x%08X", GetExceptionCode());
		}
	}

	void SafeReportToTOC(AReadyOrNotCharacter* LocalChar, AReadyOrNotCharacter* TargetChar)
	{
		if (!LocalChar || !TargetChar) return;
		__try
		{
			LocalChar->Server_ReportToTOC(TargetChar, false, false);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] ReportToTOC exception 0x%08X (target=%p)", GetExceptionCode(), (void*)TargetChar);
		}
	}

	AZipcuffs* SafeGetLocalZipcuffs(AReadyOrNotCharacter* LocalChar)
	{
		if (!LocalChar || !Utils::IsValidActor(LocalChar)) return nullptr;
		__try
		{
			UInventoryComponent* Inv = LocalChar->InventoryComp;
			if (!Inv || IsBadReadPtr(Inv, sizeof(void*)) || !UKismetSystemLibrary::IsValid(Inv))
				return nullptr;

			UClass* ZipcuffsClass = AZipcuffs::StaticClass();
			ABaseItem* Item = Inv->GetInventoryItemOfClass(ZipcuffsClass, true);
			if (!Item)
				Item = Inv->GetInventoryItemOfClass(ZipcuffsClass, false);

			if (!Item)
			{
				TArray<ABaseItem*> Items = Inv->GetInventoryItems();
				const int32 Count = Items.Num();
				for (int32 i = 0; i < Count; ++i)
				{
					ABaseItem* Candidate = Items[i];
					if (Candidate && Utils::IsValidActor(Candidate) && Candidate->IsA(ZipcuffsClass))
					{
						Item = Candidate;
						break;
					}
				}
			}

			return (Item && Utils::IsValidActor(Item)) ? static_cast<AZipcuffs*>(Item) : nullptr;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] GetLocalZipcuffs exception 0x%08X", GetExceptionCode());
			return nullptr;
		}
	}

	void SafeSurrenderCharacter(ACyberneticCharacter* CyberChar)
	{
		if (!CyberChar || !CyberChar->VTable) return;
		__try
		{
			if (CyberChar->IsArrestedOrSurrendered() || CyberChar->bSurrendered || CyberChar->bSurrenderComplete ||
				CyberChar->IsDeadOrUnconscious() || CyberChar->IsIncapacitated())
				return;

			CyberChar->Surrender();
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SurrenderCharacter exception 0x%08X (target=%p)", GetExceptionCode(), (void*)CyberChar);
		}
	}

	bool IsValidInfoActor(AActor* Actor)
	{
		if (!Actor || IsBadReadPtr(Actor, sizeof(void*))) return false;
		if (!Actor->VTable || !Actor->Class) return false;
		if (Actor->bActorIsBeingDestroyed) return false;
		return true;
	}

	AScoringManager* SafeFindScoringManager()
	{
		__try
		{
			AScoringManager* Mgr = AScoringManager::Get();
			if (IsValidInfoActor(Mgr))
				return Mgr;

			UWorld* World = GVars.World;
			if (!World || !World->VTable || !World->PersistentLevel || !World->PersistentLevel->VTable)
				return nullptr;

			TArray<AActor*>& Actors = World->PersistentLevel->Actors;
			const int32 Count = Actors.Num();
			if (Count > 0 && Count < 100000)
			{
				for (int32 i = 0; i < Count; ++i)
				{
					AActor* Actor = Actors[i];
					if (IsValidInfoActor(Actor) && Actor->IsA(AScoringManager::StaticClass()))
						return static_cast<AScoringManager*>(Actor);
				}
			}
			return nullptr;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] FindScoringManager exception 0x%08X", GetExceptionCode());
			return nullptr;
		}
	}

	bool HasScoringEntryInManager(AScoringManager* ScoringMgr, UScoringComponent* Comp)
	{
		if (!ScoringMgr || !Comp) return false;
		__try
		{
			const TArray<FScoreGroup>& Groups = ScoringMgr->ObjectiveScoreGroups;
			const int32 GroupCount = Groups.Num();
			if (GroupCount <= 0 || GroupCount > 1024) return false;

			for (int32 g = 0; g < GroupCount; ++g)
			{
				const TArray<FScoreData>& Scores = Groups[g].Scores;
				const int32 ScoreCount = Scores.Num();
				if (ScoreCount <= 0 || ScoreCount > 4096) continue;

				for (int32 i = 0; i < ScoreCount; ++i)
				{
					if (Scores[i].FromScoringComponent == Comp && Scores[i].Bonuses.Num() > 0)
						return true;
				}
			}
			return false;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] HasScoringEntryInManager exception 0x%08X (comp=%p)", GetExceptionCode(), (void*)Comp);
			return false;
		}
	}

	bool HasInitializedScoringBonuses(ACyberneticCharacter* CyberChar)
	{
		if (!CyberChar || !CyberChar->VTable) return false;
		UScoringComponent* Comp = nullptr;
		__try
		{
			Comp = CyberChar->ScoringComponent;
			if (!Comp || IsBadReadPtr(Comp, sizeof(void*)) || !UKismetSystemLibrary::IsValid(Comp))
				return false;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] HasInitializedScoringBonuses exception 0x%08X (target=%p)", GetExceptionCode(), (void*)CyberChar);
			return false;
		}

		AScoringManager* ScoringMgr = SafeFindScoringManager();
		if (ScoringMgr)
			return HasScoringEntryInManager(ScoringMgr, Comp);

		__try
		{
			return Comp->ScoringData.Bonuses.Num() > 0;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] HasInitializedScoringBonuses fallback exception 0x%08X (target=%p)", GetExceptionCode(), (void*)CyberChar);
			return false;
		}
	}

	FText SafeGetEmptyText()
	{
		FText Result{};
		__try
		{
			Result = UKismetTextLibrary::GetEmptyText();
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] GetEmptyText exception 0x%08X", GetExceptionCode());
		}
		return Result;
	}

	void SafeGiveAllScoresRaw(AScoringManager* ScoringMgr, UScoringComponent* Comp, const FText* EmptyText)
	{
		if (!ScoringMgr || !Comp || !EmptyText || !EmptyText->TextData) return;
		__try
		{
			ScoringMgr->GiveAllScores(Comp, true, false, *EmptyText, 0.0f, -1);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] GiveAllScores exception 0x%08X (comp=%p)", GetExceptionCode(), (void*)Comp);
		}
	}

	UScoringComponent* GetLiveScoringComponent(ACyberneticCharacter* CyberChar)
	{
		if (!CyberChar || !CyberChar->VTable) return nullptr;
		__try
		{
			if (CyberChar->IsDeadOrUnconscious() || CyberChar->IsIncapacitated())
				return nullptr;

			UScoringComponent* Comp = CyberChar->ScoringComponent;
			if (!Comp || IsBadReadPtr(Comp, sizeof(void*)) || !UKismetSystemLibrary::IsValid(Comp))
				return nullptr;

			return Comp;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] GetLiveScoringComponent exception 0x%08X (target=%p)", GetExceptionCode(), (void*)CyberChar);
			return nullptr;
		}
	}

	void MarkManagerBonusesGiven(
		AScoringManager* ScoringMgr,
		UScoringComponent* Comp,
		int32* OutBonuses,
		int32* OutEnabled,
		int32* OutGiven,
		int32* OutGivenScore,
		int32* OutEnabledScore)
	{
		*OutBonuses = 0;
		*OutEnabled = 0;
		*OutGiven = 0;
		*OutGivenScore = 0;
		*OutEnabledScore = 0;
		if (!ScoringMgr || !Comp) return;

		__try
		{
			TArray<FScoreGroup>& Groups = ScoringMgr->ObjectiveScoreGroups;
			const int32 GroupCount = Groups.Num();
			if (GroupCount <= 0 || GroupCount > 1024) return;

			for (int32 g = 0; g < GroupCount; ++g)
			{
				TArray<FScoreData>& Scores = Groups[g].Scores;
				const int32 ScoreCount = Scores.Num();
				if (ScoreCount <= 0 || ScoreCount > 4096) continue;

				for (int32 i = 0; i < ScoreCount; ++i)
				{
					FScoreData& Data = Scores[i];
					if (Data.FromScoringComponent != Comp) continue;

					TArray<FScoreBonus>& Bonuses = Data.Bonuses;
					const int32 BonusCount = Bonuses.Num();
					if (BonusCount <= 0 || BonusCount > 256) continue;

					for (int32 b = 0; b < BonusCount; ++b)
					{
						FScoreBonus& Bonus = Bonuses[b];
						++(*OutBonuses);
						if (Bonus.bEnabled)
						{
							++(*OutEnabled);
							*OutEnabledScore += Bonus.Score;
							if (!Bonus.bGiven)
								Bonus.bGiven = 1;
							++(*OutGiven);
							*OutGivenScore += Bonus.Score;
						}
						else if (Bonus.bGiven)
						{
							++(*OutGiven);
						}
					}
				}
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] MarkManagerBonusesGiven exception 0x%08X (comp=%p)", GetExceptionCode(), (void*)Comp);
		}
	}

	void SafeEnsureLiveArrestScore(ACyberneticCharacter* CyberChar)
	{
		UScoringComponent* Comp = GetLiveScoringComponent(CyberChar);
		if (!Comp)
			return;

		AScoringManager* ScoringMgr = SafeFindScoringManager();
		if (!ScoringMgr)
		{
			DX12::Log("[ArrestScore] ScoringManager not found (target=%p)", (void*)CyberChar);
			return;
		}

		const FText EmptyText = SafeGetEmptyText();
		if (EmptyText.TextData)
			SafeGiveAllScoresRaw(ScoringMgr, Comp, &EmptyText);

		int32 BonusCount = 0;
		int32 EnabledCount = 0;
		int32 GivenCount = 0;
		int32 GivenScore = 0;
		int32 EnabledScore = 0;
		MarkManagerBonusesGiven(ScoringMgr, Comp, &BonusCount, &EnabledCount, &GivenCount, &GivenScore, &EnabledScore);

		DX12::Log("[ArrestScore] target=%p bonuses=%d enabled=%d given=%d score=%d/%d",
			(void*)CyberChar, BonusCount, EnabledCount, GivenCount, GivenScore, EnabledScore);
	}

	void SafeArrestCharacter(AReadyOrNotCharacter* LocalChar, AReadyOrNotCharacter* TargetChar, AZipcuffs* Zipcuffs)
	{
		if (!LocalChar || !TargetChar) return;
		bool bIsCyber = false;
		__try
		{
			bIsCyber = TargetChar->IsA(ACyberneticCharacter::StaticClass());
			if (bIsCyber)
			{
				ACyberneticCharacter* CyberChar = static_cast<ACyberneticCharacter*>(TargetChar);
				if (!CyberChar->IsSurrendered() && !CyberChar->bSurrendered)
					CyberChar->Surrender();

				CyberChar->bSurrendered = true;
				CyberChar->bSurrenderComplete = true;
			}

			TargetChar->bArrestedAsRagdoll = false;
			TargetChar->Arrest(LocalChar);
			TargetChar->ArrestComplete(LocalChar, Zipcuffs);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] ArrestCharacter exception 0x%08X (target=%p)", GetExceptionCode(), (void*)TargetChar);
			return;
		}

		if (bIsCyber)
			SafeEnsureLiveArrestScore(static_cast<ACyberneticCharacter*>(TargetChar));

		__try
		{
			if (!TargetChar->HasBeenReported())
				LocalChar->Server_ReportToTOC(TargetChar, false, false);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] ArrestCharacter ReportToTOC exception 0x%08X (target=%p)", GetExceptionCode(), (void*)TargetChar);
		}
	}
}

void Cheats::EnqueueGameThreadAction(std::function<void()> Action)
{
	if (!Action) return;
	std::lock_guard<std::mutex> Lock(g_GameThreadActionMutex);
	g_GameThreadActions.push_back(std::move(Action));
	g_HasPendingGameThreadActions.store(true, std::memory_order_release);
}

void Cheats::FlushGameThreadActions()
{
	std::vector<std::function<void()>> Pending;
	{
		std::lock_guard<std::mutex> Lock(g_GameThreadActionMutex);
		if (g_GameThreadActions.empty())
		{
			g_HasPendingGameThreadActions.store(false, std::memory_order_release);
			return;
		}
		Pending.swap(g_GameThreadActions);
		g_HasPendingGameThreadActions.store(false, std::memory_order_release);
	}

	DX12::Log("[Action] Flushing %zu GameThread action(s)", Pending.size());
	for (auto& Action : Pending)
	{
		SafeInvokeAction(&Action);
	}
}

FRChatMessage Msg;
std::vector<AActor*> ActorsCopy;

std::vector<bool> CheatToggles;

ImVec2 CheatOptionsWindowSize = ImVec2(0, 0);



void Cheats::ToggleInfAmmo() {
	if (!GVars.ReadyOrNotChar || !GVars.ReadyOrNotChar->GetEquippedWeapon()) return;
	ABaseMagazineWeapon* Gun = GVars.ReadyOrNotChar->GetEquippedWeapon();
	Gun->bInfiniteAmmo = CVars.InfAmmo;

}

void Cheats::PenetrateWalls()
{
	if (!GVars.ReadyOrNotChar)
	{
		Utils::Error("Character Invalid: RemoveSpread ; Misc.cpp");
		return;
	}
	if (!GVars.ReadyOrNotChar->GetEquippedWeapon())
	{
		Utils::Error("Weapon Invalid: RemoveSpread ; Misc.cpp");
		return;
	}
	auto* Character = reinterpret_cast<APlayerCharacter*>(GVars.ReadyOrNotChar);
	auto* Gun = Character->GetEquippedWeapon();

	Gun->CurrentAmmoType.PenetrationDistance = 100000;
	Gun->CurrentAmmoType.PenetrationLevel = 10;
	Gun->PenetrationDistance = 10000; // Move this

}

void Cheats::AddAutoFire()
{
	if (!GVars.ReadyOrNotChar)
	{
		Utils::Error("Character Invalid: AddAutoFire ; Misc.cpp");
		return;
	}
	if (!GVars.ReadyOrNotChar->GetEquippedWeapon())
	{
		Utils::Error("Weapon Invalid: AddAutoFire ; Misc.cpp");
		return;
	}
	auto* Character = reinterpret_cast<APlayerCharacter*>(GVars.ReadyOrNotChar);
	auto* Gun = Character->GetEquippedWeapon();

	Gun->AvailableFireModes.Add(EFireMode::FM_Auto);
}

void Cheats::InstaKill()
{
	if (!GVars.ReadyOrNotChar)
	{
		Utils::Error("Character Invalid: InstaKill ; Misc.cpp");
		return;
	}
	if (!GVars.ReadyOrNotChar->GetEquippedWeapon())
	{
		Utils::Error("Weapon Invalid: InstaKill ; Misc.cpp");
		return;
	}

	auto* Character = reinterpret_cast<APlayerCharacter*>(GVars.ReadyOrNotChar);
	auto* Gun = Character->GetEquippedWeapon();
	Gun->CurrentAmmoType.DismembermentDamage = 100000;
	Gun->CurrentAmmoType.Damage = 10000;
	Gun->CurrentAmmoType.DurabilityDamage = 10000;
}

void Cheats::SetFireRate(float FireRateMult)
{
	if (!GVars.ReadyOrNotChar)
	{
		Utils::Error("Character Invalid: SetFireRate ; Misc.cpp");
		return;
	}
	if (!GVars.ReadyOrNotChar->GetEquippedWeapon())
	{
		Utils::Error("Weapon Invalid: SetFireRate ; Misc.cpp");
		return;
	}

	auto* Character = reinterpret_cast<APlayerCharacter*>(GVars.ReadyOrNotChar);
	auto* Gun = Character->GetEquippedWeapon();
	
	Gun->FireRate = 60 / FireRateMult; // Fire rate has to be adjusted from RPM to delay between shots

	//Gun->RefireDelay = 0.0f;
}

void Cheats::RemoveSpread()
{
	if (!GVars.ReadyOrNotChar)
	{
		Utils::Error("Character Invalid: RemoveSpread ; Misc.cpp");
		return;
	}
	if (!GVars.ReadyOrNotChar->GetEquippedWeapon())
	{
		Utils::Error("Weapon Invalid: RemoveSpread ; Misc.cpp");
		return;
	}

	ABaseMagazineWeapon* Gun = GVars.ReadyOrNotChar->GetEquippedWeapon();

	// Spread removal
	Gun->SpreadPattern = FRotator();
	Gun->PendingSpread = FRotator();
	Gun->SpreadReturnRate = 0.0f;
	Gun->FirstShotSpread = 0.0f;
	Gun->VelocitySpreadMultiplier = 0.0f;
	Gun->VelocityRecoilMultiplier = 0.0f;
	Gun->ADSSpreadMultiplier = 0.0f;
	Gun->bIgnoreAmmoTypeSpread = true;
}

void Cheats::RemoveRecoil()
{
	if (!GVars.ReadyOrNotChar)
	{
		Utils::Error("Character Invalid: RemoveRecoil ; Misc.cpp");
		return;
	}
	if (!GVars.ReadyOrNotChar->GetEquippedWeapon())
	{
		Utils::Error("Weapon Invalid: RemoveRecoil ; Misc.cpp");
		return;
	}

	APlayerCharacter* Character = reinterpret_cast<APlayerCharacter*>(GVars.ReadyOrNotChar);
	ABaseMagazineWeapon * Gun = GVars.ReadyOrNotChar->GetEquippedWeapon();

	// Recoil removal
	Gun->RecoilMultiplierPitch = 0.0f;
	Gun->RecoilMultiplierYaw = 0.0f;
	Gun->FirstShotRecoil = 0.0f;
	Gun->RecoilFireStrength = 0.0f;
	Gun->RecoilFireStrengthFirst = 0.0f;
	Gun->RecoilAngleStrength = 0.0f;
	Gun->RecoilRandomness = 0.0f;
	Gun->RecoilFireADSModifier = 0.0f;
	Gun->RecoilAngleADSModifier = 0.0f;
	Gun->RecoilBuildupADSModifier = 0.0f;
	Gun->RecoilHasBuildup = false;
	Gun->RecoilBuildupDampStrength = 0.0f;
	Gun->Wobble = 0.0f;
	Gun->FirstShotRecoil = 0.0f;
	Gun->FirstShotResetTime = 0.0f;
	Gun->RecoilPattern = TArray<FRotator>();
	Gun->RecoilPositionBuildup = FVector();
	Gun->RecoilRotationBuildup = FRotator();
	Gun->VelocityRecoilMultiplier = 0.0f;
	Gun->ADSRecoilMultiplier = 0.0f;
	Gun->FireCameraShake = nullptr;
	Gun->FireCameraShakeInst = nullptr;
	Gun->Reload_CameraShake = nullptr;
	Gun->ReloadEmpty_CameraShake = nullptr;
	Gun->ProcRecoil_Trans = FVector();
	Gun->ProcRecoil_Rot = FRotator();
	Gun->ProcRecoil_Trans_Buildup = FVector();
	Gun->ProcRecoil_Rot_Buildup = FRotator();
	Gun->bCalculateProcRecoil = false;
	Gun->CurrentHighTimer = 0.0f;
	Gun->FireHighTimer = 0.0f;
	Gun->RecoilFireTime = 0.0f;
	Gun->RecoilReturnRate = 0.0f;
	Gun->RecoilReturnInterpSpeed = 0.0f;
	Gun->RecoilReturnPercentage = 0.0f;
	Gun->RecoilDampStrength = 0.0f;
	Character->WeaponBobRot = FRotator();
	Character->WeaponBobTrans = FVector();
	Gun->bUseFireLoopAnims = false;
	Character->CameraBobRot = FRotator();
	Character->CameraBobTrans = FVector();
	Character->MeshspaceRecoilMovementMultiplier = FVector();
	Character->RecoilSpeed = 0.0f;
}

void Cheats::SetPlayerSpeed()
{
	APlayerCharacter* PlayerChar = reinterpret_cast<APlayerCharacter*>(GVars.ReadyOrNotChar);

	if (PlayerChar)
	{
		if (GVars.PlayerController->HasAuthority())
			PlayerChar->Server_SetWalkSpeed(240.0f * CVars.Speed, 240.0f * CVars.Speed); // 240 is default walk speed
		else
			PlayerChar->Client_SetWalkSpeed(240.0f * CVars.Speed, 240.0f * CVars.Speed); // 240 is default walk speed
	}
}

void Cheats::AddMag()
{
	if (!GVars.ReadyOrNotChar || !GVars.PlayerController) return;
	auto* Gun = GVars.ReadyOrNotChar->GetEquippedWeapon();
	if (!Gun) return;
	if (!GVars.PlayerController->HasAuthority()) return; // Server_AddMagazine is server-only
	FMagazine NewMag;
	NewMag.Ammo = 30;
	NewMag.AmmoType = 1;
	Gun->Server_AddMagazine(NewMag);
}

void Cheats::ArrestAll(ETeam Team)
{
	if (!GVars.PlayerController || !GVars.PlayerController->HasAuthority() || !GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
		return;

	const std::vector<AActor*> Actors = Utils::GetActorsSnapshot();
	if (Actors.empty()) return;

	AZipcuffs* Zipcuffs = SafeGetLocalZipcuffs(GVars.ReadyOrNotChar);
	const uint64_t NowMs = GetTickCount64();
	int ImmediateCount = 0;
	int DeferredCount = 0;
	std::vector<AReadyOrNotCharacter*> ToDefer;

	for (AActor* Actor : Actors)
	{
		if (!Actor || !Utils::IsValidActor(Actor) || Actor == GVars.ReadyOrNotChar) continue;

		if ((Team == ETeam::TEAM_CIVILIAN && Actor->IsA(ACivilianCharacter::StaticClass())) ||
			(Team == ETeam::TEAM_SUSPECT && Actor->IsA(ASuspectCharacter::StaticClass())) ||
			(Team == ETeam::TEAM_SWAT && Actor->IsA(ASWATCharacter::StaticClass())))
		{
			AReadyOrNotCharacter* Char = reinterpret_cast<AReadyOrNotCharacter*>(Actor);
			if (!Char || !Char->VTable) continue;

			if (Char->IsDeadOrUnconscious() || Char->IsIncapacitated())
			{
				if (!Char->HasBeenReported())
					SafeReportToTOC(GVars.ReadyOrNotChar, Char);
				continue;
			}

			if (Char->IsArrested())
			{
				if (Char->IsA(ACyberneticCharacter::StaticClass()))
					SafeEnsureLiveArrestScore(static_cast<ACyberneticCharacter*>(Char));
				if (!Char->HasBeenReported())
					SafeReportToTOC(GVars.ReadyOrNotChar, Char);
				continue;
			}

			if (Char->IsA(ACyberneticCharacter::StaticClass()))
			{
				ACyberneticCharacter* CyberChar = static_cast<ACyberneticCharacter*>(Char);
				if (!HasInitializedScoringBonuses(CyberChar))
				{
					SafeSurrenderCharacter(CyberChar);
					ToDefer.push_back(Char);
					++DeferredCount;
					continue;
				}
			}

			SafeArrestCharacter(GVars.ReadyOrNotChar, Char, Zipcuffs);
			++ImmediateCount;
		}
	}

	if (!ToDefer.empty())
	{
		std::lock_guard<std::mutex> Lock(g_PendingArrestMutex);
		if (g_PendingArrestWorld != GVars.World)
		{
			g_PendingArrests.clear();
			g_PendingArrestWorld = GVars.World;
		}

		for (AReadyOrNotCharacter* Target : ToDefer)
		{
			bool bExists = false;
			for (const PendingArrestEntry& Entry : g_PendingArrests)
			{
				if (Entry.Target == Target)
				{
					bExists = true;
					break;
				}
			}
			if (!bExists)
				g_PendingArrests.push_back({ Target, NowMs });
		}

		g_LastPendingArrestCheckMs = 0;
		g_HasPendingArrests.store(!g_PendingArrests.empty(), std::memory_order_release);
	}

	DX12::Log("[ArrestAll] team=%d zipcuffs=%p mgr=%p immediate=%d deferred=%d", (int)Team, (void*)Zipcuffs, (void*)SafeFindScoringManager(), ImmediateCount, DeferredCount);
}

void Cheats::TickPendingArrests()
{
	std::vector<PendingArrestEntry> Snapshot;
	{
		std::lock_guard<std::mutex> Lock(g_PendingArrestMutex);
		if (g_PendingArrests.empty() || Utils::bIsLoading || !GVars.World ||
			GVars.World != g_PendingArrestWorld || !GVars.PlayerController ||
			!GVars.PlayerController->HasAuthority() || !GVars.ReadyOrNotChar ||
			!Utils::IsValidActor(GVars.ReadyOrNotChar))
		{
			g_PendingArrests.clear();
			g_PendingArrestWorld = nullptr;
			g_HasPendingArrests.store(false, std::memory_order_release);
			return;
		}

		const uint64_t NowMs = GetTickCount64();
		if (g_LastPendingArrestCheckMs != 0 && (NowMs - g_LastPendingArrestCheckMs) < 100)
			return;
		g_LastPendingArrestCheckMs = NowMs;

		Snapshot.swap(g_PendingArrests);
	}

	const uint64_t NowMs = GetTickCount64();
	std::vector<AReadyOrNotCharacter*> Ready;
	std::vector<PendingArrestEntry> Keep;

	for (const PendingArrestEntry& Entry : Snapshot)
	{
		AReadyOrNotCharacter* Target = Entry.Target;
		if (!Target || !Utils::IsValidActor(Target) || !Target->VTable)
			continue;

		if (Target->IsDeadOrUnconscious() || Target->IsIncapacitated())
		{
			if (!Target->HasBeenReported())
				SafeReportToTOC(GVars.ReadyOrNotChar, Target);
			continue;
		}

		if (Target->IsArrested())
		{
			if (Target->IsA(ACyberneticCharacter::StaticClass()))
				SafeEnsureLiveArrestScore(static_cast<ACyberneticCharacter*>(Target));
			if (!Target->HasBeenReported())
				SafeReportToTOC(GVars.ReadyOrNotChar, Target);
			continue;
		}

		const bool bScoringReady = !Target->IsA(ACyberneticCharacter::StaticClass()) ||
			HasInitializedScoringBonuses(static_cast<ACyberneticCharacter*>(Target));
		if (bScoringReady || (NowMs - Entry.EnqueuedMs) >= 3000)
			Ready.push_back(Target);
		else
			Keep.push_back(Entry);
	}

	if (!Ready.empty())
	{
		AZipcuffs* Zipcuffs = SafeGetLocalZipcuffs(GVars.ReadyOrNotChar);
		for (AReadyOrNotCharacter* Target : Ready)
		{
			if (Target && Utils::IsValidActor(Target) && Target->VTable)
				SafeArrestCharacter(GVars.ReadyOrNotChar, Target, Zipcuffs);
		}
		DX12::Log("[ArrestAll] TickPendingArrests processed=%zu remaining=%zu zipcuffs=%p", Ready.size(), Keep.size(), (void*)Zipcuffs);
	}

	{
		std::lock_guard<std::mutex> Lock(g_PendingArrestMutex);
		if (g_PendingArrestWorld != GVars.World)
		{
			g_PendingArrests.clear();
			g_HasPendingArrests.store(false, std::memory_order_release);
			return;
		}
		for (const PendingArrestEntry& Entry : Keep)
		{
			bool bExists = false;
			for (const PendingArrestEntry& Existing : g_PendingArrests)
			{
				if (Existing.Target == Entry.Target)
				{
					bExists = true;
					break;
				}
			}
			if (!bExists)
				g_PendingArrests.push_back(Entry);
		}
		g_HasPendingArrests.store(!g_PendingArrests.empty(), std::memory_order_release);
	}
}

void Cheats::KillAll(ETeam Team)
{
	if (!GVars.PlayerController) return;

	const std::vector<AActor*> Actors = Utils::GetActorsSnapshot();
	if (Actors.empty()) return;

	const bool bHasAuthority = GVars.PlayerController->HasAuthority();
	const bool bHasLocalChar = GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar);

	for (AActor* Actor : Actors)
	{
		if (!Actor || !Utils::IsValidActor(Actor) || Actor == GVars.ReadyOrNotChar) continue;

		if ((Team == ETeam::TEAM_SUSPECT && Actor->IsA(ASuspectCharacter::StaticClass())) ||
			(Team == ETeam::TEAM_CIVILIAN && Actor->IsA(ACivilianCharacter::StaticClass())) ||
			(Team == ETeam::TEAM_SWAT && Actor->IsA(ASWATCharacter::StaticClass())))
		{
			AReadyOrNotCharacter* Char = reinterpret_cast<AReadyOrNotCharacter*>(Actor);
			if (!Char || !Char->VTable || Char->IsDeadOrUnconscious()) continue;

			if (bHasAuthority)
				reinterpret_cast<APlayerCharacter*>(Actor)->Server_Kill();
			else
				reinterpret_cast<APlayerCharacter*>(Actor)->Kill();

			if (bHasLocalChar)
				GVars.ReadyOrNotChar->Server_ReportToTOC(Actor, false, false);
		}
	}
}

void Cheats::DrawReticle()
{
	if (!CVars.Reticle) return;

	if (!GVars.ReadyOrNotChar) return;

	if (MiscSettings.ReticleWhenThrowing && (!reinterpret_cast<APlayerCharacter*>(GVars.ReadyOrNotChar)->bQuickThrowing || !(reinterpret_cast<APlayerCharacter*>(GVars.ReadyOrNotChar)->GetEquippedItem() && (reinterpret_cast<APlayerCharacter*>(GVars.ReadyOrNotChar)->GetEquippedItem()->ItemType == EItemType::IT_Grenade || reinterpret_cast<APlayerCharacter*>(GVars.ReadyOrNotChar)->GetEquippedItem()->ItemType == EItemType::IT_GrenadeNonLethal)))) 
		return;

	if (MiscSettings.CrossReticle)
	{
		ImGui::GetBackgroundDrawList()->AddLine(
			ImVec2((GVars.ScreenSize.x / 2 + MiscSettings.ReticlePosition.x) - 5, GVars.ScreenSize.y / 2 + MiscSettings.ReticlePosition.y),
			ImVec2((GVars.ScreenSize.x / 2 + MiscSettings.ReticlePosition.x) + 5, GVars.ScreenSize.y / 2 + MiscSettings.ReticlePosition.y), Utils::ConvertImVec4toU32(MiscSettings.ReticleColor));
		ImGui::GetBackgroundDrawList()->AddLine(
			ImVec2(GVars.ScreenSize.x / 2 + MiscSettings.ReticlePosition.x, (GVars.ScreenSize.y / 2 + MiscSettings.ReticlePosition.y) - 5),
			ImVec2(GVars.ScreenSize.x / 2 + MiscSettings.ReticlePosition.x, (GVars.ScreenSize.y / 2 + MiscSettings.ReticlePosition.y) + 5), Utils::ConvertImVec4toU32(MiscSettings.ReticleColor));
	}
	else
	{
		ImGui::GetBackgroundDrawList()->AddCircleFilled(
			ImVec2(GVars.ScreenSize.x / 2 + MiscSettings.ReticlePosition.x, GVars.ScreenSize.y / 2 + MiscSettings.ReticlePosition.y),
			MiscSettings.ReticleSize,
			Utils::ConvertImVec4toU32(MiscSettings.ReticleColor));
	}
}

void Cheats::GetAllEvidence()
{
	if (!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar) || !GVars.World) return;

	const std::vector<AActor*> Actors = Utils::GetActorsSnapshot();
	if (Actors.empty()) return;

	std::vector<ABaseWeapon*> Weapons;

	for (AActor* Actor : Actors)
	{
		if (!Actor || !Utils::IsValidActor(Actor)) continue;

		if (Actor->IsA(ABaseWeapon::StaticClass()))
		{
			ABaseWeapon* Weapon = reinterpret_cast<ABaseWeapon*>(Actor);
			if (Weapon && Weapon->EvidenceComponent && !IsBadReadPtr(Weapon->EvidenceComponent, sizeof(void*)) &&
				UKismetSystemLibrary::IsValid(Weapon->EvidenceComponent))
			{
				if (Weapon->EvidenceComponent->CanBeCollected() &&
					!Weapon->EvidenceComponent->IsBeingCollected() &&
					!Weapon->EvidenceComponent->IsEvidenceCollected())
				{
					Weapons.push_back(Weapon);
				}
			}
		}
	}

	if (Weapons.empty()) return;

	std::lock_guard<std::mutex> Lock(g_PendingEvidenceMutex);
	if (g_PendingEvidenceWorld != GVars.World)
	{
		g_PendingEvidence.clear();
		g_PendingEvidenceWorld = GVars.World;
	}

	for (ABaseWeapon* Weapon : Weapons)
	{
		if (std::find(g_PendingEvidence.begin(), g_PendingEvidence.end(), Weapon) == g_PendingEvidence.end())
			g_PendingEvidence.push_back(Weapon);
	}

	g_LastEvidencePickupMs = 0;
	g_HasPendingEvidence.store(!g_PendingEvidence.empty(), std::memory_order_release);
}

void Cheats::TickPendingEvidence()
{
	ABaseWeapon* WeaponToPickup = nullptr;
	{
		std::lock_guard<std::mutex> Lock(g_PendingEvidenceMutex);
		if (g_PendingEvidence.empty() || Utils::bIsLoading || !GVars.World ||
			GVars.World != g_PendingEvidenceWorld || !GVars.ReadyOrNotChar ||
			!Utils::IsValidActor(GVars.ReadyOrNotChar))
		{
			g_PendingEvidence.clear();
			g_PendingEvidenceWorld = nullptr;
			g_HasPendingEvidence.store(false, std::memory_order_release);
			return;
		}

		const uint64_t NowMs = GetTickCount64();
		if (g_LastEvidencePickupMs != 0 && (NowMs - g_LastEvidencePickupMs) < 150)
			return;

		while (!g_PendingEvidence.empty())
		{
			ABaseWeapon* Candidate = g_PendingEvidence.back();
			g_PendingEvidence.pop_back();

			if (Candidate && Utils::IsValidActor(Candidate) &&
				Candidate->EvidenceComponent && !IsBadReadPtr(Candidate->EvidenceComponent, sizeof(void*)) &&
				UKismetSystemLibrary::IsValid(Candidate->EvidenceComponent) &&
				Candidate->EvidenceComponent->CanBeCollected() &&
				!Candidate->EvidenceComponent->IsBeingCollected() &&
				!Candidate->EvidenceComponent->IsEvidenceCollected())
			{
				WeaponToPickup = Candidate;
				g_LastEvidencePickupMs = NowMs;
				break;
			}
		}

		if (g_PendingEvidence.empty())
			g_HasPendingEvidence.store(false, std::memory_order_release);
	}

	if (WeaponToPickup)
		SafePickupEvidence(GVars.ReadyOrNotChar, WeaponToPickup);
}

void Cheats::TriggerBot()
{
	if (!CVars.TriggerBot || Utils::bIsLoading) return;
	if (!GVars.World || !GVars.PlayerController || !GVars.ReadyOrNotChar) return;

	TArray<FHitResult> HitResults;

	// Use SphereTraceMulti to support wall penetration (TriggerBot Wallbang)
	// This allows the TriggerBot to "see" through objects and fire if an enemy is found in the path.
	if (UKismetSystemLibrary::SphereTraceMulti(
		GVars.World,
		GVars.PlayerController->PlayerCameraManager->GetCameraLocation(),
		GVars.PlayerController->PlayerCameraManager->GetCameraLocation() + (GVars.PlayerController->PlayerCameraManager->GetActorForwardVector() * 10000.0f),
		6.0f,
		ETraceTypeQuery::TraceTypeQuery1,
		false,
		TArray<AActor*>(),
		EDrawDebugTrace::None,
		&HitResults,
		true,
		FLinearColor(),
		FLinearColor(),
		0.0f
	))
	{
		for (int i = 0; i < HitResults.Num(); i++)
		{
			FHitResult& HitResult = HitResults[i];
			if (HitResult.bBlockingHit && HitResult.HitObjectHandle.Actor.Get())
			{
				AActor* HitActor = HitResult.HitObjectHandle.Actor.Get();
				if (HitActor && Utils::IsValidActor(HitActor) && (HitActor->IsA(ASuspectCharacter::StaticClass()) || MiscSettings.TriggerBotTargetsCivilians && HitActor->IsA(ACivilianCharacter::StaticClass())))
				{
					// Skip mission target suspects if exclusion is enabled
					if (MiscSettings.TriggerBotExcludeTargetSuspects && Utils::IsTargetSuspect(HitActor))
						continue;

					AReadyOrNotCharacter* Target = reinterpret_cast<AReadyOrNotCharacter*>(HitActor);
					if (Target->IsDeadOrUnconscious() || Target->IsIncapacitated() || Target->IsArrestedOrSurrendered())
						continue;

					// If we found a valid enemy anywhere in the trace results, trigger a shot
					if (MiscSettings.TriggerBotUsesSilentAim && GVars.ReadyOrNotChar->GetEquippedWeapon())
					{
						GVars.ReadyOrNotChar->GetEquippedWeapon()->OnFire(FRotator(), HitResult.ImpactPoint);
						return; 
					}
					if (GVars.ReadyOrNotChar->GetEquippedWeapon())
					{
						GVars.ReadyOrNotChar->GetEquippedWeapon()->OnFire(
							GVars.PlayerController->PlayerCameraManager->GetCameraRotation(), 
							GVars.PlayerController->PlayerCameraManager->GetCameraLocation());
						return;
					}
				}
			}
		}
	}
}

void Cheats::RenderEnabledOptions()
{
	if (!CVars.RenderOptions) return;
	float Hue = fmodf((float)ImGui::GetTime() * 0.2f, 1.0f); // cycles every 5s
	ImVec4 Color = ImColor::HSV(Hue, 1.f, 1.f);

	ImGui::SetNextWindowBgAlpha(0.3f);

	ImGui::Begin(Localization::T("ACTIVE_FEATURES_LIST"), nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoTitleBar);

	ImGui::SetWindowPos(ImVec2(10, 30));

	ImGui::TextColored(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), Localization::T("ACTIVE_FEATURES"));
	if (CVars.GodMode)
		ImGui::TextColored(Color, Localization::T("GODMODE"));
	if (CVars.InfAmmo)
		ImGui::TextColored(Color, Localization::T("INF_AMMO"));
	if (CVars.Aimbot)
		ImGui::TextColored(Color, Localization::T("AIMBOT"));
	if (CVars.ESP)
		ImGui::TextColored(Color, Localization::T("ESP"));
	if (CVars.SpeedEnabled)
		ImGui::TextColored(Color, Localization::T("SPEED_X_1F"), CVars.Speed);
	if (CVars.SilentAim)
		ImGui::TextColored(Color, Localization::T("SILENT_AIM"));
	if (CVars.NoClip)
		ImGui::TextColored(Color, Localization::T("NOCLIP"));
	if (CVars.Reticle)
		ImGui::TextColored(Color, Localization::T("CUSTOM_RETICLE"));
	if (CVars.TriggerBot)
		ImGui::TextColored(Color, Localization::T("TRIGGERBOT"));
	if (CVars.ForceOfficialScore)
		ImGui::TextColored(Color, Localization::T("FORCE_OFFICIAL_SCORE"));

	CheatOptionsWindowSize = ImGui::GetWindowSize();

	ImGui::End();
}

void Cheats::Lean()
{
	if (!GVars.ReadyOrNotChar) return;

	GVars.ReadyOrNotChar->QuickLeanAmount = 100000.0f;
	GVars.ReadyOrNotChar->QuickLeanIntensity = 1000000.0f;
}

void Cheats::ChangeFOV()
{
	if (!GVars.ReadyOrNotChar || !GVars.PlayerController) return;

		GVars.PlayerController->FOV(CVars.FOV);
}

void Cheats::AutoWin()
{
	if (!GVars.GameState || !GVars.ReadyOrNotChar) return;

	AReadyOrNotGameState* GameState = GVars.GameState;

	ArrestAll(ETeam::TEAM_CIVILIAN);
	ArrestAll(ETeam::TEAM_SUSPECT);
	GetAllEvidence();

	for (AEvidenceActor* Evidence : GameState->AllEvidenceActors)
	{
		if (!Evidence) continue;
		if (Evidence->EvidenceComponent&& Evidence->EvidenceComponent->CanBeCollected())
		{
			for (FScoreBonus& Bonus : Evidence->ScoringComponent->ScoringData.Bonuses)
			{
				Bonus.bEnabled = true;
				Bonus.bGiven = true;
				Bonus.Score = 10000;
			}
			for (FScorePenalty& Penalty : Evidence->ScoringComponent->ScoringData.Penalties)
			{
				Penalty.bEnabled = false;
				Penalty.bGiven = false;
				Penalty.Score = 0;
			}
			Evidence->OnEvidenceStateChanged(EEvidenceActorState::Collected);
		}
	}
	for (AReportableActor* Actor : GameState->AllReportableActors)
	{
		GVars.ReadyOrNotChar->Server_ReportToTOC(Actor, false ,false);
		GVars.ReadyOrNotChar->Server_ReportTarget(Actor);
		Actor->InteractableComponent->OnInteract(((APlayerCharacter*)GVars.ReadyOrNotChar));
	}
	for (AObjective* Objective : GameState->MissionObjectives)
	{
		if (!Objective) continue;
		for (FScoreBonus &Bonus : Objective->ScoringComponent->ScoringData.Bonuses)
		{
			Bonus.bEnabled = true;
			Bonus.bGiven = true;
			Bonus.Score = 10000;
			
		}
		for (FScorePenalty& Penalty : Objective->ScoringComponent->ScoringData.Penalties)
		{
			Penalty.bEnabled = false;
			Penalty.bGiven = false;
			Penalty.Score = 0;
		}
	}
}

void Cheats::UnlockDoors()
{
	if (!GVars.GameState) return;

	AReadyOrNotGameState* GameState = GVars.GameState;

	if (!GameState) return;

	for (ADoor* Door : GameState->AllDoors)
	{
		if (!Door) continue;

		Door->bLocked = false;
	}
}

void Cheats::ListPlayers()
{
	if (!GVars.GameState || !GVars.PlayerController) return;

	float Hue = fmodf((float)ImGui::GetTime() * 0.2f, 1.0f); // cycles every 5s
	ImVec4 Color = ImColor::HSV(Hue, 1.f, 1.f);

	ImGui::SetNextWindowBgAlpha(0.3f);

	ImGui::SetNextWindowPos(ImVec2(10, CheatOptionsWindowSize.y + 30));

	ImGui::Begin(Localization::T("PLAYER_LIST"), nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoTitleBar);

	ImGui::TextColored(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), Localization::T("CURRENT_PLAYERS"));

	TArray<APlayerCharacter*>& GamePlayers = GVars.GameState->AllPlayerCharacters;
	if (GamePlayers.Num() == 0)
	{
		ImGui::End();
		return;
	}

	for (int i = 0; i < GamePlayers.Num(); i++)
	{
		APlayerCharacter* Player = GamePlayers[i];
		if (!Player || !Utils::IsValidActor(Player)) continue;
		if (!Player->PlayerState) continue;
		if (!Player->PlayerState->GetPlayerName()) continue;

		ImGui::TextColored(Color, "%s", Player->PlayerState->GetPlayerName().ToString().c_str());

		if (Player->GetController() && Player->GetController() == GVars.PlayerController || Player == GVars.ReadyOrNotChar) continue; // skip ourselves

		if (GVars.PlayerController && GVars.PlayerController->HasAuthority())
		{
			ImGui::SameLine();
			std::string ID = Player->PlayerState->GetPlayerName().ToString();
			ImGui::PushID((ID + "GodMode").c_str());
			if (ImGui::Checkbox(Localization::T("GODMODE"), &Utils::GetPlayerCheats(Player).GodMode))
			{
				Player->bGodMode = Utils::GetPlayerCheats(Player).GodMode;
			}
			ImGui::PopID();
			ImGui::SameLine();
			ImGui::PushID((ID + "InfAmmo").c_str());
			if (ImGui::Checkbox(Localization::T("INF_AMMO"), &Utils::GetPlayerCheats(Player).InfAmmo))
			{
				if (Player->GetEquippedWeapon())
				{
					Player->GetEquippedWeapon()->bInfiniteAmmo = Utils::GetPlayerCheats(Player).InfAmmo;
				}
			}
			ImGui::PopID();
			ImGui::PushID((ID + "Teleport").c_str());
			if (ImGui::Button(Localization::T("TELEPORT_TO_ME")))
			{
				if (GVars.ReadyOrNotChar)
					Player->Server_TeleportPlayerToLocation(GVars.ReadyOrNotChar->K2_GetActorLocation(), GVars.ReadyOrNotChar->K2_GetActorLocation());
			}
			ImGui::PopID();
			ImGui::PushID((ID + "Speed").c_str());
			ImGui::SameLine();
			if (ImGui::Button(Localization::T("GIVE_SUPER_SPEED")))
			{
				Player->Server_SetWalkSpeed(240.0f * 10, 1000);
			}
			ImGui::PopID();
		}
	}
	ImGui::End();
}

void Cheats::NoClipToggle()
{
	if (!GVars.ReadyOrNotChar || !GVars.PlayerController)
	{
		Utils::Error("[ERROR]: NoClipToggle ; Invalid Player Character or Controller");
		return;
	}

	auto* RONMovementComponent = GVars.ReadyOrNotChar->CharacterMovement;
	auto* RONCharacter = GVars.ReadyOrNotChar;

	RONMovementComponent->MovementState.bCanFly = true;
	RONMovementComponent->SetMovementMode(EMovementMode::MOVE_Flying, 5);
	RONCharacter->CapsuleComponent->SetCollisionResponseToAllChannels(ECollisionResponse::ECR_Ignore);
}

void Cheats::SurrenderAll(ETeam Team)
{
	const std::vector<AActor*> Actors = Utils::GetActorsSnapshot();
	if (Actors.empty()) return;

	for (AActor* Actor : Actors)
	{
		if (!Actor || !Utils::IsValidActor(Actor) || Actor == GVars.ReadyOrNotChar) continue;
		if ((Team == ETeam::TEAM_CIVILIAN && Actor->IsA(ACivilianCharacter::StaticClass())) ||
			(Team == ETeam::TEAM_SUSPECT && Actor->IsA(ASuspectCharacter::StaticClass())))
		{
			if (!Actor->IsA(ACyberneticCharacter::StaticClass())) continue;
			ACyberneticCharacter* CyberChar = reinterpret_cast<ACyberneticCharacter*>(Actor);
			if (!CyberChar || !CyberChar->VTable) continue;
			SafeSurrenderCharacter(CyberChar);
		}
	}
}

void Cheats::UpdateOfficialScore()
{
	if (!CVars.ForceOfficialScore) return;

	static uint64_t LastUpdateMs = 0;
	const uint64_t NowMs = GetTickCount64();
	if (NowMs - LastUpdateMs < 250) return;
	LastUpdateMs = NowMs;

	UWorld* World = GVars.World;
	if (!World || !World->VTable || !World->PersistentLevel || !World->PersistentLevel->VTable)
		return;

	static AScoringManager* CachedManager = nullptr;
	static ULevel* LastLevel = nullptr;
	static bool bStateInitialized = false;
	static bool LastKnownOfficialState = false;

	if (World->PersistentLevel != LastLevel)
	{
		CachedManager = nullptr;
		LastLevel = World->PersistentLevel;
		bStateInitialized = false;
	}

	if (CachedManager && !Utils::IsValidActor(CachedManager))
	{
		CachedManager = nullptr;
	}

	// 1. Patch AScoringManager
	if (!CachedManager)
	{
		TArray<AActor*>& Actors = World->PersistentLevel->Actors;
		const int32 Count = Actors.Num();
		if (Count > 0 && Count < 100000)
		{
			for (int32 i = 0; i < Count; i++)
			{
				AActor* Actor = Actors[i];
				if (Actor && Utils::IsValidActor(Actor) && Actor->IsA(AScoringManager::StaticClass()))
				{
					CachedManager = static_cast<AScoringManager*>(Actor);
					printf("[OfficialScore] Found ScoringManager at %p\n", (void*)CachedManager);
					break;
				}
			}
		}
	}

	if (CachedManager)
	{
		const bool bCurrent = CachedManager->bIsOfficialScoring;
		if (!bStateInitialized)
		{
			LastKnownOfficialState = bCurrent;
			bStateInitialized = true;
			printf("[OfficialScore] Initial Official Score State: %s\n", bCurrent ? "TRUE" : "FALSE");
		}
		else if (bCurrent != LastKnownOfficialState)
		{
			printf("[OfficialScore] Official Score Changed: %s -> %s\n",
				LastKnownOfficialState ? "TRUE" : "FALSE",
				bCurrent ? "TRUE" : "FALSE");
			LastKnownOfficialState = bCurrent;
		}

		if (!bCurrent)
		{
			CachedManager->bIsOfficialScoring = true;
			LastKnownOfficialState = true;
			printf("[OfficialScore] Forced bIsOfficialScoring = true\n");
		}
	}

	// 2. Patch AReadyOrNotPlayerController
	if (World->OwningGameInstance && World->OwningGameInstance->LocalPlayers.Num() > 0 && World->OwningGameInstance->LocalPlayers[0])
	{
		APlayerController* PC = World->OwningGameInstance->LocalPlayers[0]->PlayerController;
		if (PC && Utils::IsValidActor(PC) && PC->IsA(AReadyOrNotPlayerController::StaticClass()))
		{
			AReadyOrNotPlayerController* RonPC = static_cast<AReadyOrNotPlayerController*>(PC);
			if (RonPC->bClientModded)
			{
				RonPC->bClientModded = false;
				printf("[OfficialScore] Un-modded Local PlayerController\n");
			}
		}
	}

	// 3. Patch UCommanderProfile
	if (World->AuthorityGameMode && Utils::IsValidActor(World->AuthorityGameMode))
	{
		AGameModeBase* GM = World->AuthorityGameMode;
		UCommanderProfile* Profile = nullptr;

		if (GM->IsA(ACommanderGM::StaticClass()))
		{
			Profile = static_cast<ACommanderGM*>(GM)->CommanderProfile;
		}
		else if (GM->IsA(ALobbyGM::StaticClass()))
		{
			Profile = static_cast<ALobbyGM*>(GM)->CommanderProfile;
		}

		if (Profile && Profile->VTable && Profile->bIsModded)
		{
			Profile->bIsModded = false;
			printf("[OfficialScore] Un-modded Commander Profile\n");
		}
	}

	// 4. Patch UReadyOrNotGameInstance
	if (World->OwningGameInstance && World->OwningGameInstance->VTable && World->OwningGameInstance->IsA(UReadyOrNotGameInstance::StaticClass()))
	{
		UReadyOrNotGameInstance* GI = static_cast<UReadyOrNotGameInstance*>(World->OwningGameInstance);
		if (GI->ModdedLevelDataAssets.Num() > 0)
		{
			GI->ModdedLevelDataAssets.Clear();
			printf("[OfficialScore] Cleared ModdedLevelDataAssets\n");
		}
	}
}
