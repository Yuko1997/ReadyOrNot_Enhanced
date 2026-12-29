#include "pch.h"
#include "Engine.h"
#include "Hooks/DX12Backend.hpp"

using namespace SDK;

namespace
{
	std::mutex g_GameThreadActionMutex;
	std::vector<std::function<void()>> g_GameThreadActions;
	std::atomic<bool> g_LobbyWeaponsPending{ false };
	std::atomic<bool> g_NonLethalPending{ false };
	std::atomic<bool> g_CustomPlayerNamePending{ false };
	std::atomic<uint64_t> g_CustomNameRevision{ 0 };
	std::atomic<bool> g_ArmourSlotsPending{ false };
	std::mutex g_ArmourSlotsBackupMutex;
	std::unordered_map<ASWATArmour*, int32> g_SavedArmourSlots;
	std::atomic<bool> g_FullScoreOnKillPending{ false };
	std::atomic<bool> g_InfAmmoPending{ false };
	uint64_t g_LastClientAddMagMs = 0;
	uint64_t g_LastAutoReloadPollMs = 0;
	uint64_t g_LastAutoReloadTriggerMs = 0;
	uint64_t g_LastAutoHealMs = 0;
	uint64_t g_LastAutoHealRpcMs = 0;
	UCharacterHealthComponent* g_AutoHealSavedComp = nullptr;
	bool g_AutoHealUnlimitedApplied = false;
	uint64_t g_LastInstantToolPollMs = 0;
	uint64_t g_LastInstantToolCompleteMs = 0;
	void* g_LastInstantToolPtr = nullptr;
	void* g_LastInstantToolTarget = nullptr;
	uint64_t g_LastInstantArrestPollMs = 0;
	uint64_t g_LastInstantArrestCompleteMs = 0;
	void* g_LastInstantArrestPtr = nullptr;
	void* g_LastInstantArrestTarget = nullptr;

	APlayerCharacter* g_ThirdPersonSavedChar = nullptr;
	bool g_ThirdPersonActive = false;
	bool g_SavedFreeCamParams = false;
	float g_SavedFreeCamDistance = 256.0f;
	FVector g_SavedFreeCamOffset{ 0.0f, 0.0f, 0.0f };

	APlayerCharacter* g_SpinBotSavedChar = nullptr;
	bool g_SpinBotFlagsSaved = false;
	bool g_SpinBotMeshRotSaved = false;
	FRotator g_SavedMeshRelRot{ 0.0f, -90.0f, 0.0f };
	uint8 g_SavedUseControllerYaw = 1;
	uint8 g_SavedOrientToMovement = 0;
	uint8 g_SavedUseControllerDesiredRot = 0;
	float g_SpinYaw = 0.0f;
	float g_SpinPhase = 0.0f;
	uint64_t g_LastSpinFrameMs = 0;
	uint64_t g_LastSpinRpcMs = 0;
	void* g_SpinBotLoggedAnimInst = nullptr;
	std::mutex g_FullScoreOnKillMutex;
	std::unordered_map<UScoringComponent*, uint64_t> g_SavedSuspectScoreMasks;
	std::mutex g_CustomNameStateMutex;
	std::string g_OriginalPlayerName;
	std::string g_CurrentDisplayPlayerName;
	std::string g_ActiveCustomNameUtf8;
	APlayerState* g_LastCustomNamePlayerState = nullptr;
	std::string g_LastAttemptedPlayerName;
	int g_CustomNameRetryCount = 0;
	uint64_t g_LastCustomNameAttemptMs = 0;
	bool g_CustomNameApplied = false;

	bool g_InfAmmoInventoryModified = false;
	bool g_SpeedModified = false;
	bool g_FovModified = false;
	bool g_LobbyWeaponsApplied = false;
	bool g_OfficialScoreApplied = false;

	struct SavedWeaponModState
	{
		bool bSavedInfAmmo = false;
		uint8 OrigInfiniteAmmo = 0;

		bool bSavedSafeMode = false;
		bool OrigHasSafeMode = false;
		EFireMode OrigFireMode = EFireMode::FM_Single;

		bool bSavedPenetrate = false;
		float OrigAmmoPenDist = 0.0f;
		uint8 OrigAmmoPenLevel = 0;
		float OrigWeaponPenDist = 0.0f;

		bool bSavedAutoFire = false;
		std::vector<EFireMode> OrigAvailableFireModes;

		bool bSavedInstaKill = false;
		float OrigAmmoDismemberment = 0.0f;
		float OrigAmmoDamage = 0.0f;
		float OrigAmmoDurability = 0.0f;

		bool bSavedFireRate = false;
		float OrigFireRate = 0.0f;

		bool bSavedSpread = false;
		FRotator OrigSpreadPattern{};
		FRotator OrigPendingSpread{};
		float OrigSpreadReturnRate = 0.0f;
		float OrigFirstShotSpread = 0.0f;
		float OrigVelocitySpreadMultiplier = 0.0f;
		float OrigVelocityRecoilMultiplier_Spread = 0.0f;
		float OrigADSSpreadMultiplier = 0.0f;
		bool OrigIgnoreAmmoTypeSpread = false;

		bool bSavedRecoil = false;
		float OrigRecoilMultiplierPitch = 0.0f;
		float OrigRecoilMultiplierYaw = 0.0f;
		float OrigFirstShotRecoil = 0.0f;
		float OrigRecoilFireStrength = 0.0f;
		float OrigRecoilFireStrengthFirst = 0.0f;
		float OrigRecoilAngleStrength = 0.0f;
		float OrigRecoilRandomness = 0.0f;
		float OrigRecoilFireADSModifier = 0.0f;
		float OrigRecoilAngleADSModifier = 0.0f;
		float OrigRecoilBuildupADSModifier = 0.0f;
		bool OrigRecoilHasBuildup = false;
		float OrigRecoilBuildupDampStrength = 0.0f;
		float OrigWobble = 0.0f;
		float OrigFirstShotResetTime = 0.0f;
		std::vector<FRotator> OrigRecoilPattern;
		FVector OrigRecoilPositionBuildup{};
		FRotator OrigRecoilRotationBuildup{};
		float OrigVelocityRecoilMultiplier = 0.0f;
		float OrigADSRecoilMultiplier = 0.0f;
		TSubclassOf<ULegacyCameraShake> OrigFireCameraShake{};
		UCameraShakeBase* OrigFireCameraShakeInst = nullptr;
		TSubclassOf<ULegacyCameraShake> OrigReloadCameraShake{};
		TSubclassOf<ULegacyCameraShake> OrigReloadEmptyCameraShake{};
		FVector OrigProcRecoilTrans{};
		FRotator OrigProcRecoilRot{};
		FVector OrigProcRecoilTransBuildup{};
		FRotator OrigProcRecoilRotBuildup{};
		bool OrigCalculateProcRecoil = false;
		float OrigCurrentHighTimer = 0.0f;
		float OrigFireHighTimer = 0.0f;
		float OrigRecoilFireTime = 0.0f;
		float OrigRecoilReturnRate = 0.0f;
		float OrigRecoilReturnInterpSpeed = 0.0f;
		float OrigRecoilReturnPercentage = 0.0f;
		float OrigRecoilDampStrength = 0.0f;
		bool OrigUseFireLoopAnims = false;
	};

	struct SavedCharRecoilState
	{
		FRotator WeaponBobRot{};
		FVector WeaponBobTrans{};
		FRotator CameraBobRot{};
		FVector CameraBobTrans{};
		FVector MeshspaceRecoilMovementMultiplier{};
		float RecoilSpeed = 0.0f;
	};

	struct SavedLowReadyVolumeState
	{
		bool bInside = false;
		bool bAimingAt = false;
	};

	struct SavedDisableEquipState
	{
		AReadyOrNotGameState* GameState = nullptr;
		bool bSaved = false;
		bool bOrig = false;
	};

	struct SavedOfficialScoreState
	{
		AScoringManager* Mgr = nullptr;
		bool bSavedMgr = false;
		bool OrigOfficial = false;
		AReadyOrNotPlayerController* PC = nullptr;
		bool bSavedPC = false;
		bool OrigClientModded = false;
		UCommanderProfile* Profile = nullptr;
		bool bSavedProfile = false;
		bool OrigProfileModded = false;
	};

	std::mutex g_WeaponModBackupMutex;
	UWorld* g_WeaponModBackupWorld = nullptr;
	std::unordered_map<ABaseMagazineWeapon*, SavedWeaponModState> g_SavedWeaponMods;
	std::unordered_map<APlayerCharacter*, SavedCharRecoilState> g_SavedCharRecoil;

	std::mutex g_LobbyBackupMutex;
	UWorld* g_LobbyBackupWorld = nullptr;
	std::unordered_map<AForceLowReadyVolume*, SavedLowReadyVolumeState> g_SavedLowReadyVolumes;
	SavedDisableEquipState g_SavedDisableEquip;

	SavedOfficialScoreState g_SavedOfficialScore;
	UWorld* g_OfficialScoreBackupWorld = nullptr;

	struct SavedNonLethalWeaponState
	{
		float DismembermentDamage = 0.0f;
		float ArteryHitChance = 0.0f;
	};

	struct SavedNonLethalNpcState
	{
		uint8 bEnableIncapacitation = 0;
		bool bHasHealth = false;
		bool bGodMode = false;
		bool bAppliedHealthBuffer = false;
		float OrigMaxResource = 0.0f;
		float OrigMaxResourceLimit = 0.0f;
		std::vector<FName> HeadBones;
	};

	std::mutex g_NonLethalBackupMutex;
	UWorld* g_NonLethalBackupWorld = nullptr;
	std::unordered_map<ABaseMagazineWeapon*, SavedNonLethalWeaponState> g_SavedNonLethalWeapons;
	std::unordered_map<AReadyOrNotCharacter*, SavedNonLethalNpcState> g_SavedNonLethalNpcs;
	struct ClientInFlightEvidence
	{
		ABaseWeapon* Weapon = nullptr;
		UInteractableComponent* Comp = nullptr;
		uint64_t StartMs = 0;
	};
	std::mutex g_PendingEvidenceMutex;
	std::vector<ABaseWeapon*> g_PendingEvidence;
	UWorld* g_PendingEvidenceWorld = nullptr;
	uint64_t g_LastEvidencePickupMs = 0;
	ABaseWeapon* g_ActiveClientEvidence = nullptr;
	UInteractableComponent* g_ActiveClientInteractComp = nullptr;
	uint64_t g_ActiveClientEvidenceStartMs = 0;
	std::vector<ClientInFlightEvidence> g_ClientInFlightEvidence;
	std::vector<ABaseWeapon*> g_ClientBurstRetries;
	bool g_ClientEvidenceBurstMode = true;
	uint64_t g_ClientLastBurstSendMs = 0;
	int g_ClientBurstSentCount = 0;
	int g_ClientBurstCollectedCount = 0;

	struct PendingArrestEntry
	{
		AReadyOrNotCharacter* Target = nullptr;
		uint64_t EnqueuedMs = 0;
		bool bWaitForScoring = false;
	};
	std::mutex g_PendingArrestMutex;
	std::vector<PendingArrestEntry> g_PendingArrests;
	UWorld* g_PendingArrestWorld = nullptr;
	uint64_t g_LastPendingArrestCheckMs = 0;

	std::mutex g_PendingReportMutex;
	std::vector<AActor*> g_PendingReports;
	UWorld* g_PendingReportWorld = nullptr;
	uint64_t g_LastReportToTOCMs = 0;

	bool CanSafelyPickupWeaponEvidence(
		ABaseWeapon* Weapon,
		int* OutSkippedInv = nullptr,
		int* OutSkippedOwned = nullptr,
		int* OutSkippedState = nullptr)
	{
		if (!Weapon || !Utils::IsValidActor(Weapon))
			return false;
		__try
		{
			if (Weapon->bInInventory)
			{
				if (OutSkippedInv) ++(*OutSkippedInv);
				return false;
			}
			if (Weapon->Owner != nullptr || Weapon->GetAttachParentActor() != nullptr)
			{
				if (OutSkippedOwned) ++(*OutSkippedOwned);
				return false;
			}

			UEvidenceComponent* Ev = Weapon->EvidenceComponent;
			if (!Ev || IsBadReadPtr(Ev, sizeof(void*)) || !UKismetSystemLibrary::IsValid(Ev))
				return false;

			if (Ev->CollectingCharacter != nullptr || !Ev->CanBeCollected() ||
				Ev->IsBeingCollected() || Ev->IsEvidenceCollected())
			{
				if (OutSkippedState) ++(*OutSkippedState);
				return false;
			}

			const EEvidenceActorState State = Ev->GetEvidenceState();
			if (State != EEvidenceActorState::Unclaimed && State != EEvidenceActorState::Dropped)
			{
				if (OutSkippedState) ++(*OutSkippedState);
				return false;
			}

			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] CanSafelyPickupWeaponEvidence exception 0x%08X (weapon=%p)", GetExceptionCode(), (void*)Weapon);
			return false;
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

	void SafeReportActorToTOC(AReadyOrNotCharacter* LocalChar, AActor* TargetActor)
	{
		if (!LocalChar || !TargetActor || !Utils::IsValidActor(LocalChar) || !Utils::IsValidActor(TargetActor))
			return;
		__try
		{
			LocalChar->Server_ReportToTOC(TargetActor, false, false);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] ReportActorToTOC exception 0x%08X (target=%p)", GetExceptionCode(), (void*)TargetActor);
		}
	}

	bool CanReportActorToTOC(AActor* Actor, AReadyOrNotCharacter* LocalChar, bool* OutIsReportable = nullptr)
	{
		if (OutIsReportable) *OutIsReportable = false;
		if (!Actor || !Utils::IsValidActor(Actor))
			return false;
		__try
		{
			if (Actor->IsA(AReportableActor::StaticClass()))
			{
				AReportableActor* Rep = static_cast<AReportableActor*>(Actor);
				if (OutIsReportable) *OutIsReportable = true;
				return Rep->bReportableEnabled && !Rep->bHasBeenReported && !Utils::IsObjectiveCompletedForActor(Rep);
			}

			if (Actor != LocalChar &&
				(Actor->IsA(ASuspectCharacter::StaticClass()) ||
				 Actor->IsA(ACivilianCharacter::StaticClass()) ||
				 Actor->IsA(ASWATCharacter::StaticClass()) ||
				 Actor->IsA(APlayerCharacter::StaticClass())))
			{
				AReadyOrNotCharacter* Char = static_cast<AReadyOrNotCharacter*>(Actor);
				const bool bReported = Char->HasBeenReported() || Char->bHasBeenReported;
				if (bReported)
					return false;

				return Char->IsDeadOrUnconscious() ||
					Char->IsIncapacitated() ||
					Char->IsArrested() ||
					Char->IsArrestedAndDead() ||
					Char->IsArrestedAndIncapacitated();
			}

			return false;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] CanReportActorToTOC exception 0x%08X (actor=%p)", GetExceptionCode(), (void*)Actor);
			return false;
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
		static FText CachedEmptyText{};
		static bool bCached = false;
		if (bCached && CachedEmptyText.TextData)
			return CachedEmptyText;

		__try
		{
			FText Result = UKismetTextLibrary::GetEmptyText();
			if (Result.TextData)
			{
				CachedEmptyText = Result;
				bCached = true;
			}
			return Result;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] GetEmptyText exception 0x%08X", GetExceptionCode());
			return FText{};
		}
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

	bool HasUngivenEnabledManagerBonus(AScoringManager* ScoringMgr, UScoringComponent* Comp)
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
					const FScoreData& Data = Scores[i];
					if (Data.FromScoringComponent != Comp) continue;

					const TArray<FScoreBonus>& Bonuses = Data.Bonuses;
					const int32 BonusCount = Bonuses.Num();
					if (BonusCount <= 0 || BonusCount > 256) continue;

					for (int32 b = 0; b < BonusCount; ++b)
					{
						if (Bonuses[b].bEnabled && !Bonuses[b].bGiven)
							return true;
					}
				}
			}
			return false;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] HasUngivenEnabledManagerBonus exception 0x%08X (comp=%p)", GetExceptionCode(), (void*)Comp);
			return false;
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

		if (!HasUngivenEnabledManagerBonus(ScoringMgr, Comp))
			return;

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

	void SafeEnsureEvidenceScore(ABaseWeapon* Weapon)
	{
		if (!Weapon || !Utils::IsValidActor(Weapon)) return;
		UScoringComponent* Comp = nullptr;
		__try
		{
			Comp = Weapon->ScoringComponent;
			if (!Comp || IsBadReadPtr(Comp, sizeof(void*)) || !UKismetSystemLibrary::IsValid(Comp))
				return;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] GetEvidenceScoringComponent exception 0x%08X (weapon=%p)", GetExceptionCode(), (void*)Weapon);
			return;
		}

		AScoringManager* ScoringMgr = SafeFindScoringManager();
		if (!ScoringMgr)
		{
			DX12::Log("[EvidenceScore] ScoringManager not found (weapon=%p)", (void*)Weapon);
			return;
		}

		if (!HasUngivenEnabledManagerBonus(ScoringMgr, Comp))
			return;

		const FText EmptyText = SafeGetEmptyText();
		if (EmptyText.TextData)
			SafeGiveAllScoresRaw(ScoringMgr, Comp, &EmptyText);

		int32 BonusCount = 0;
		int32 EnabledCount = 0;
		int32 GivenCount = 0;
		int32 GivenScore = 0;
		int32 EnabledScore = 0;
		MarkManagerBonusesGiven(ScoringMgr, Comp, &BonusCount, &EnabledCount, &GivenCount, &GivenScore, &EnabledScore);

		DX12::Log("[EvidenceScore] weapon=%p bonuses=%d enabled=%d given=%d score=%d/%d",
			(void*)Weapon, BonusCount, EnabledCount, GivenCount, GivenScore, EnabledScore);
	}

	void SafeCollectWeaponEvidence(ABaseWeapon* Weapon)
	{
		if (!Weapon || !Utils::IsValidActor(Weapon)) return;
		bool bStateChanged = false;
		__try
		{
			UEvidenceComponent* Ev = Weapon->EvidenceComponent;
			if (!Ev || IsBadReadPtr(Ev, sizeof(void*)) || !UKismetSystemLibrary::IsValid(Ev))
				return;

			Ev->PreviousEvidenceState = Ev->EvidenceState;
			Ev->EvidenceState = EEvidenceActorState::Collected;
			Ev->bIsBeingCollected = false;
			Ev->CollectingCharacter = nullptr;
			Ev->OnRep_EvidenceState();
			Weapon->OnEvidenceStateChanged(EEvidenceActorState::Collected);
			bStateChanged = true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] CollectWeaponEvidence exception 0x%08X (weapon=%p)", GetExceptionCode(), (void*)Weapon);
			return;
		}

		if (bStateChanged)
			SafeEnsureEvidenceScore(Weapon);
	}

	UInteractableComponent* SafeGetEvidenceInteractable(ABaseWeapon* Weapon, float* OutMaxTime = nullptr)
	{
		if (OutMaxTime) *OutMaxTime = 0.0f;
		if (!Weapon || !Utils::IsValidActor(Weapon)) return nullptr;
		__try
		{
			UEvidenceComponent* Ev = Weapon->EvidenceComponent;
			if (Ev && !IsBadReadPtr(Ev, sizeof(void*)) && Ev->VTable && UKismetSystemLibrary::IsValid(Ev))
			{
				if (OutMaxTime) *OutMaxTime = Ev->MaxCollectionTime;
				UInteractableComponent* EvComp = Ev->EvidenceInteractableComponent;
				if (EvComp && !IsBadReadPtr(EvComp, sizeof(void*)) && EvComp->VTable && UKismetSystemLibrary::IsValid(EvComp))
					return EvComp;
			}
			UInteractableComponent* Fallback = Weapon->InteractableComponent;
			if (Fallback && !IsBadReadPtr(Fallback, sizeof(void*)) && Fallback->VTable && UKismetSystemLibrary::IsValid(Fallback))
				return Fallback;
			return nullptr;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] GetEvidenceInteractable exception 0x%08X (weapon=%p)", GetExceptionCode(), (void*)Weapon);
			return nullptr;
		}
	}

	bool SafeIsWeaponEvidenceCollected(ABaseWeapon* Weapon)
	{
		if (!Weapon || !Utils::IsValidActor(Weapon)) return true;
		__try
		{
			UEvidenceComponent* Ev = Weapon->EvidenceComponent;
			if (!Ev || IsBadReadPtr(Ev, sizeof(void*)) || !Ev->VTable || !UKismetSystemLibrary::IsValid(Ev))
				return true;
			if (Ev->IsEvidenceCollected())
				return true;
			return Ev->GetEvidenceState() == EEvidenceActorState::Collected;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] IsWeaponEvidenceCollected exception 0x%08X (weapon=%p)", GetExceptionCode(), (void*)Weapon);
			return true;
		}
	}

	bool SafeClientInteractEvidence(AReadyOrNotCharacter* LocalChar, ABaseWeapon* Weapon, UInteractableComponent* InteractComp)
	{
		if (!LocalChar || !Weapon || !InteractComp ||
			!Utils::IsValidActor(LocalChar) || !Utils::IsValidActor(Weapon))
			return false;
		__try
		{
			LocalChar->Server_Interact(Weapon, InteractComp);
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] ClientInteractEvidence exception 0x%08X (weapon=%p)", GetExceptionCode(), (void*)Weapon);
			return false;
		}
	}

	void SafeClientEndInteractEvidence(AReadyOrNotCharacter* LocalChar, ABaseWeapon* Weapon, UInteractableComponent* InteractComp)
	{
		if (!LocalChar || !Weapon || !InteractComp || !Utils::IsValidActor(LocalChar))
			return;
		__try
		{
			LocalChar->Server_EndInteract(Weapon, InteractComp);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] ClientEndInteractEvidence exception 0x%08X (weapon=%p)", GetExceptionCode(), (void*)Weapon);
		}
	}

	void SafeUnlockClientEvidenceControls(AReadyOrNotCharacter* LocalChar)
	{
		if (!LocalChar || !Utils::IsValidActor(LocalChar))
			return;
		__try
		{
			LocalChar->bMovementLocked = false;
			LocalChar->bLeaningLocked = false;
			LocalChar->bAimLocked = false;
			LocalChar->bActionsLocked = false;
			LocalChar->bItemSelectionLocked = false;

			if (LocalChar->CollectingLoopAnim1P && !IsBadReadPtr(LocalChar->CollectingLoopAnim1P, sizeof(void*)) && LocalChar->CollectingLoopAnim1P->VTable)
				LocalChar->StopFPAnimMontage(LocalChar->CollectingLoopAnim1P, 0.0f);

			if (LocalChar->CollectingLoopAnim3P && !IsBadReadPtr(LocalChar->CollectingLoopAnim3P, sizeof(void*)) && LocalChar->CollectingLoopAnim3P->VTable)
				LocalChar->StopTPAnimMontage(LocalChar->CollectingLoopAnim3P);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] UnlockClientEvidenceControls exception 0x%08X", GetExceptionCode());
		}
	}

	void SafeLogEvidenceCount()
	{
		int32 Collected = -1;
		int32 Total = -1;
		__try
		{
			AScoringManager::GetEvidenceCount(&Collected, &Total);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] GetEvidenceCount exception 0x%08X", GetExceptionCode());
			return;
		}
		DX12::Log("[GetAllEvidence] complete evidence=%d/%d", Collected, Total);
	}

	void SafeArrestCharacter(AReadyOrNotCharacter* LocalChar, AReadyOrNotCharacter* TargetChar)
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
			TargetChar->ArrestComplete(LocalChar, nullptr);

			if (LocalChar->CurrentlyArresting == TargetChar)
				LocalChar->CurrentlyArresting = nullptr;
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

void Cheats::ClearPendingWorldQueues()
{
	Utils::ClearObjectivesCache();
	{
		std::lock_guard<std::mutex> Lock(g_GameThreadActionMutex);
		g_GameThreadActions.clear();
		g_HasPendingGameThreadActions.store(false, std::memory_order_release);
		g_LobbyWeaponsPending.store(false, std::memory_order_release);
		g_NonLethalPending.store(false, std::memory_order_release);
		g_CustomPlayerNamePending.store(false, std::memory_order_release);
		g_ArmourSlotsPending.store(false, std::memory_order_release);
		g_FullScoreOnKillPending.store(false, std::memory_order_release);
		g_InfAmmoPending.store(false, std::memory_order_release);
		g_LastClientAddMagMs = 0;
		g_LastAutoReloadPollMs = 0;
		g_LastAutoReloadTriggerMs = 0;
		g_LastAutoHealMs = 0;
		g_LastAutoHealRpcMs = 0;
		g_AutoHealSavedComp = nullptr;
		g_AutoHealUnlimitedApplied = false;
		g_LastInstantToolPollMs = 0;
		g_LastInstantToolCompleteMs = 0;
		g_LastInstantToolPtr = nullptr;
		g_LastInstantToolTarget = nullptr;
		g_LastInstantArrestPollMs = 0;
		g_LastInstantArrestCompleteMs = 0;
		g_LastInstantArrestPtr = nullptr;
		g_LastInstantArrestTarget = nullptr;
		g_ThirdPersonSavedChar = nullptr;
		g_ThirdPersonActive = false;
		g_SavedFreeCamParams = false;
		g_SpinBotSavedChar = nullptr;
		g_SpinBotFlagsSaved = false;
		g_SpinBotMeshRotSaved = false;
		g_LastSpinFrameMs = 0;
		g_LastSpinRpcMs = 0;
		g_SpinBotLoggedAnimInst = nullptr;
		g_HasSilentAimClientSeed.store(false, std::memory_order_release);
		g_InfAmmoInventoryModified = false;
		g_SpeedModified = false;
		g_FovModified = false;
		g_LobbyWeaponsApplied = false;
		g_OfficialScoreApplied = false;
		g_SavedOfficialScore = SavedOfficialScoreState{};
		g_OfficialScoreBackupWorld = nullptr;
	}
	{
		std::lock_guard<std::mutex> Lock(g_WeaponModBackupMutex);
		g_SavedWeaponMods.clear();
		g_SavedCharRecoil.clear();
		g_WeaponModBackupWorld = nullptr;
	}
	{
		std::lock_guard<std::mutex> Lock(g_LobbyBackupMutex);
		g_SavedLowReadyVolumes.clear();
		g_SavedDisableEquip = SavedDisableEquipState{};
		g_LobbyBackupWorld = nullptr;
	}
	{
		std::lock_guard<std::mutex> Lock(g_FullScoreOnKillMutex);
		g_SavedSuspectScoreMasks.clear();
	}
	{
		std::lock_guard<std::mutex> Lock(g_PendingEvidenceMutex);
		g_PendingEvidence.clear();
		g_PendingEvidenceWorld = nullptr;
		g_LastEvidencePickupMs = 0;
		g_ActiveClientEvidence = nullptr;
		g_ActiveClientInteractComp = nullptr;
		g_ActiveClientEvidenceStartMs = 0;
		g_ClientInFlightEvidence.clear();
		g_ClientBurstRetries.clear();
		g_ClientEvidenceBurstMode = true;
		g_ClientLastBurstSendMs = 0;
		g_ClientBurstSentCount = 0;
		g_ClientBurstCollectedCount = 0;
		g_HasPendingEvidence.store(false, std::memory_order_release);
	}
	{
		std::lock_guard<std::mutex> Lock(g_PendingArrestMutex);
		g_PendingArrests.clear();
		g_PendingArrestWorld = nullptr;
		g_LastPendingArrestCheckMs = 0;
		g_HasPendingArrests.store(false, std::memory_order_release);
	}
	{
		std::lock_guard<std::mutex> Lock(g_PendingReportMutex);
		g_PendingReports.clear();
		g_PendingReportWorld = nullptr;
		g_LastReportToTOCMs = 0;
		g_HasPendingReports.store(false, std::memory_order_release);
	}
	{
		std::lock_guard<std::mutex> Lock(g_NonLethalBackupMutex);
		g_SavedNonLethalWeapons.clear();
		g_SavedNonLethalNpcs.clear();
		g_NonLethalBackupWorld = nullptr;
	}
	{
		extern void ResetKindGunClientDamageCache();
		ResetKindGunClientDamageCache();
	}
	{
		std::lock_guard<std::mutex> Lock(g_CustomNameStateMutex);
		g_LastCustomNamePlayerState = nullptr;
		g_LastAttemptedPlayerName.clear();
		g_CustomNameRetryCount = 0;
		g_LastCustomNameAttemptMs = 0;
	}
	g_CanDrawReticle.store(false, std::memory_order_relaxed);
	Cheats::ResetNetworkStabilizerWorldState();
	Cheats::ClearEspSnapshot();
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

	for (auto& Action : Pending)
	{
		SafeInvokeAction(&Action);
	}
}

ImVec2 CheatOptionsWindowSize = ImVec2(0, 0);



namespace
{
	bool SafeInspectGunMagsRaw(ABaseMagazineWeapon* Gun, int32* OutTotalMags, int32* OutNonEmptySpares)
	{
		if (OutTotalMags) *OutTotalMags = 0;
		if (OutNonEmptySpares) *OutNonEmptySpares = 0;
		if (!Gun || IsBadReadPtr(Gun, sizeof(void*)) || !Gun->VTable)
			return false;

		__try
		{
			const TArray<FMagazine>& Mags = Gun->Magazines;
			const int32 Count = Mags.Num();
			if (Count < 0 || Count > 128)
				return false;

			const int32 CurIdx = Gun->MagIndex;
			int32 NonEmptySpares = 0;
			for (int32 i = 0; i < Count; ++i)
			{
				if (i == CurIdx)
					continue;
				if (Mags[i].Ammo > 0)
					++NonEmptySpares;
			}

			if (OutTotalMags) *OutTotalMags = Count;
			if (OutNonEmptySpares) *OutNonEmptySpares = NonEmptySpares;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeInspectGunMagsRaw exception 0x%08X", GetExceptionCode());
			return false;
		}
	}

	bool SafeAddMagazineRaw(ABaseMagazineWeapon* Gun, uint16* OutAmmo, uint16* OutType, int32* OutMagCount)
	{
		if (OutAmmo) *OutAmmo = 0;
		if (OutType) *OutType = 0;
		if (OutMagCount) *OutMagCount = 0;
		if (!Gun || IsBadReadPtr(Gun, sizeof(void*)) || !Gun->VTable)
			return false;

		__try
		{
			const uint16 Ammo = (Gun->Capacity > 0 && Gun->Capacity <= 500)
				? static_cast<uint16>(Gun->Capacity)
				: static_cast<uint16>(30);

			uint16 AmmoType = static_cast<uint16>(Gun->DesiredAmmoType >= 0 ? Gun->DesiredAmmoType : 0);
			const int32 MagCount = Gun->Magazines.Num();
			if (MagCount > 0 && MagCount <= 128)
			{
				const int32 PickIdx = (Gun->MagIndex >= 0 && Gun->MagIndex < MagCount) ? Gun->MagIndex : 0;
				AmmoType = Gun->Magazines[PickIdx].AmmoType;
			}

			FMagazine NewMag{};
			NewMag.Ammo = Ammo;
			NewMag.AmmoType = AmmoType;
			Gun->Server_AddMagazine(NewMag);

			if (OutAmmo) *OutAmmo = Ammo;
			if (OutType) *OutType = AmmoType;
			if (OutMagCount) *OutMagCount = MagCount;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeAddMagazineRaw exception 0x%08X", GetExceptionCode());
			return false;
		}
	}

	bool SafeSyncUnlimitedResourceRaw(UResourceComponent* Comp, bool bEnable, bool* OutChanged)
	{
		if (OutChanged) *OutChanged = false;
		if (!Comp || IsBadReadPtr(Comp, sizeof(void*)) || !Comp->VTable)
			return false;

		__try
		{
			if (!UKismetSystemLibrary::IsValid(Comp))
				return false;

			const bool bCurUnlimited = (Comp->bUnlimited != 0);
			bool bChanged = false;

			if (bCurUnlimited != bEnable)
			{
				Comp->Server_SetUnlimitedResource(bEnable);
				bChanged = true;
			}
			if (bEnable && !Comp->IsFullResource())
			{
				Comp->Server_SetCurrentResourceToMax();
				bChanged = true;
			}

			if (OutChanged) *OutChanged = bChanged;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeSyncUnlimitedResourceRaw exception 0x%08X", GetExceptionCode());
			return false;
		}
	}

	bool SafeSyncInventoryResourcesRaw(AReadyOrNotCharacter* LocalChar, bool bEnable, int32* OutUpdatedCount)
	{
		if (OutUpdatedCount) *OutUpdatedCount = 0;
		if (!LocalChar || IsBadReadPtr(LocalChar, sizeof(void*)) || !LocalChar->VTable)
			return false;

		__try
		{
			UInventoryComponent* Inv = LocalChar->InventoryComp;
			if (!Inv || IsBadReadPtr(Inv, sizeof(void*)) || !Inv->VTable || !UKismetSystemLibrary::IsValid(Inv))
				return false;

			const int32 Count = Inv->InventoryItems.Num();
			if (Count <= 0 || Count > 64)
				return true;

			int32 Updated = 0;
			for (int32 i = 0; i < Count; ++i)
			{
				ABaseItem* Item = Inv->InventoryItems[i];
				if (!Item || IsBadReadPtr(Item, sizeof(void*)) || !Item->VTable || !UKismetSystemLibrary::IsValid(Item))
					continue;

				UResourceComponent* ResComp = nullptr;
				if (Item->IsA(AChemlight::StaticClass()))
					ResComp = static_cast<AChemlight*>(Item)->Ammo;
				else if (Item->IsA(APepperspray::StaticClass()))
					ResComp = static_cast<APepperspray*>(Item)->AmmoComponent;

				if (ResComp)
				{
					bool bChanged = false;
					if (SafeSyncUnlimitedResourceRaw(ResComp, bEnable, &bChanged) && bChanged)
						++Updated;
				}
			}

			if (OutUpdatedCount) *OutUpdatedCount = Updated;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeSyncInventoryResourcesRaw exception 0x%08X", GetExceptionCode());
			return false;
		}
	}

	bool SafeTryAutoReloadRaw(APlayerCharacter* PlayerChar, bool* OutTriggered)
	{
		if (OutTriggered) *OutTriggered = false;
		if (!PlayerChar || IsBadReadPtr(PlayerChar, sizeof(void*)) || !PlayerChar->VTable)
			return false;

		__try
		{
			if (PlayerChar->IsDeadOrUnconscious() || PlayerChar->IsIncapacitated() || PlayerChar->IsArrested())
				return true;

			ABaseMagazineWeapon* Gun = PlayerChar->GetEquippedWeapon();
			if (!Gun || !Utils::IsValidActor(Gun) || IsBadReadPtr(Gun, sizeof(void*)) || !Gun->VTable)
				return true;

			// Only auto-reload when the firearm (or shield+pistol) is actively equipped
			ABaseItem* EquippedItem = PlayerChar->GetEquippedItem();
			if (EquippedItem != static_cast<ABaseItem*>(Gun) && !Gun->IsPistolWithShield())
				return true;

			if (Gun->bReloading || Gun->bCancelReloading)
				return true;

			const TArray<FMagazine>& Mags = Gun->Magazines;
			const int32 Count = Mags.Num();
			const int32 CurIdx = Gun->MagIndex;
			if (Count <= 1 || Count > 128 || CurIdx < 0 || CurIdx >= Count)
				return true;

			if (Mags[CurIdx].Ammo > 0)
				return true;

			bool bHasNonEmptySpare = false;
			for (int32 i = 0; i < Count; ++i)
			{
				if (i != CurIdx && Mags[i].Ammo > 0)
				{
					bHasNonEmptySpare = true;
					break;
				}
			}
			if (!bHasNonEmptySpare)
				return true;

			if (!Gun->CanReload())
				return true;

			PlayerChar->Reload();
			if (OutTriggered) *OutTriggered = true;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeTryAutoReloadRaw exception 0x%08X", GetExceptionCode());
			return false;
		}
	}
}

void Cheats::ToggleInfAmmo()
{
	if (Utils::bIsLoading.load())
		return;

	static bool s_WasEnabled = false;
	const bool bEnabled = CVars.InfAmmo;
	const bool bToggled = (bEnabled != s_WasEnabled);

	if (!bEnabled && !bToggled)
		return;

	static uint64_t s_LastEnqueueMs = 0;
	const uint64_t NowMs = GetTickCount64();
	if (!bToggled && s_LastEnqueueMs != 0 && (NowMs - s_LastEnqueueMs) < 400)
		return;

	bool bExpected = false;
	if (!g_InfAmmoPending.compare_exchange_strong(bExpected, true, std::memory_order_acq_rel))
		return;

	s_WasEnabled = bEnabled;
	s_LastEnqueueMs = NowMs;

	Cheats::EnqueueGameThreadAction([]()
	{
		g_InfAmmoPending.store(false, std::memory_order_release);
		if (Utils::bIsLoading.load())
			return;

		UWorld* LiveWorld = UWorld::GetWorld();
		if (!LiveWorld || LiveWorld != GVars.World || !GVars.PlayerController ||
			!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
			return;

		int32 UpdatedResources = 0;
		if (SafeSyncInventoryResourcesRaw(GVars.ReadyOrNotChar, CVars.InfAmmo, &UpdatedResources) && UpdatedResources > 0)
		{
			g_InfAmmoInventoryModified = CVars.InfAmmo;
			DX12::Log("[InfAmmo] Synced UResourceComponent items=%d enabled=%d",
				UpdatedResources, (int)CVars.InfAmmo);
		}
		else if (!CVars.InfAmmo)
		{
			g_InfAmmoInventoryModified = false;
		}

		ABaseMagazineWeapon* Gun = GVars.ReadyOrNotChar->GetEquippedWeapon();
		if (!Gun || !Utils::IsValidActor(Gun))
			return;

		if (GVars.PlayerController->HasAuthority())
		{
			if (CVars.InfAmmo)
			{
				std::lock_guard<std::mutex> Lock(g_WeaponModBackupMutex);
				if (g_WeaponModBackupWorld != LiveWorld)
				{
					g_SavedWeaponMods.clear();
					g_SavedCharRecoil.clear();
					g_WeaponModBackupWorld = LiveWorld;
				}
				auto& S = g_SavedWeaponMods[Gun];
				if (!S.bSavedInfAmmo)
				{
					S.bSavedInfAmmo = true;
					S.OrigInfiniteAmmo = Gun->bInfiniteAmmo;
				}
			}
			Gun->bInfiniteAmmo = CVars.InfAmmo;
			return;
		}

		// Client mode: keep local bInfiniteAmmo disabled to avoid mag desync with host,
		// and top up magazines via the client-callable Server_AddMagazine RPC instead.
		Gun->bInfiniteAmmo = false;
		if (!CVars.InfAmmo)
			return;

		int32 TotalMags = 0;
		int32 NonEmptySpares = 0;
		if (!SafeInspectGunMagsRaw(Gun, &TotalMags, &NonEmptySpares))
			return;

		if (TotalMags >= 3 && NonEmptySpares >= 2)
			return;

		const uint64_t NowMsInner = GetTickCount64();
		if (g_LastClientAddMagMs != 0 && (NowMsInner - g_LastClientAddMagMs) < 800)
			return;

		uint16 AddedAmmo = 0;
		uint16 AddedType = 0;
		int32 BeforeCount = 0;
		if (SafeAddMagazineRaw(Gun, &AddedAmmo, &AddedType, &BeforeCount))
		{
			g_LastClientAddMagMs = NowMsInner;
			DX12::Log("[InfAmmo][Client] Server_AddMagazine ammo=%u type=%u mags=%d spares=%d",
				(unsigned)AddedAmmo, (unsigned)AddedType, BeforeCount, NonEmptySpares);
		}
	});
}

void Cheats::UpdateAutoReload()
{
	if (!CVars.AutoReload || Utils::bIsLoading.load())
		return;

	const uint64_t NowMs = GetTickCount64();
	if (g_LastAutoReloadPollMs != 0 && (NowMs - g_LastAutoReloadPollMs) < 50)
		return;
	g_LastAutoReloadPollMs = NowMs;

	if (g_LastAutoReloadTriggerMs != 0 && (NowMs - g_LastAutoReloadTriggerMs) < 350)
		return;

	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World ||
		!GVars.PlayerController || !Utils::IsValidActor(GVars.PlayerController) ||
		!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar) ||
		!GVars.ReadyOrNotChar->IsA(APlayerCharacter::StaticClass()))
		return;

	bool bTriggered = false;
	if (SafeTryAutoReloadRaw(static_cast<APlayerCharacter*>(GVars.ReadyOrNotChar), &bTriggered) && bTriggered)
	{
		g_LastAutoReloadTriggerMs = NowMs;
	}
}

namespace
{
	bool SafeHealAndRestorePlayerRaw(AReadyOrNotCharacter* LocalChar, uint8* OutPrevStatus)
	{
		if (OutPrevStatus) *OutPrevStatus = 0;
		if (!LocalChar || IsBadReadPtr(LocalChar, sizeof(void*)) || !LocalChar->VTable)
			return false;

		__try
		{
			UCharacterHealthComponent* Health = LocalChar->CharacterHealth;
			if (!Health || IsBadReadPtr(Health, sizeof(void*)) || !Health->VTable || !UKismetSystemLibrary::IsValid(Health))
				return false;

			if (OutPrevStatus) *OutPrevStatus = static_cast<uint8>(Health->HealthStatus);

			Health->Server_SetCurrentResourceToMax();
			Health->Server_ResetAllLimbHealth();
			Health->Server_ResetAllLimbTickets();
			Health->Server_SetHealthStatus(EPlayerHealthStatus::HS_Healthy);
			Health->Server_SetRemainingRevives(99);
			Health->Server_ResetReviveHealth();
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeHealAndRestorePlayerRaw exception 0x%08X", GetExceptionCode());
			return false;
		}
	}

	bool SafeAutoHealTickRaw(AReadyOrNotCharacter* LocalChar, bool bEnabled, bool bHasAuthority,
		uint64_t NowMs, uint64_t LastRpcMs,
		int32* OutRpcCount, uint8* OutStatus, float* OutHp, float* OutMaxHp, int32* OutUnlim)
	{
		if (OutRpcCount) *OutRpcCount = 0;
		if (OutStatus) *OutStatus = 0;
		if (OutHp) *OutHp = 0.0f;
		if (OutMaxHp) *OutMaxHp = 0.0f;
		if (OutUnlim) *OutUnlim = 0;
		if (!LocalChar || IsBadReadPtr(LocalChar, sizeof(void*)) || !LocalChar->VTable)
			return false;

		__try
		{
			UCharacterHealthComponent* Health = LocalChar->CharacterHealth;
			if (!Health || IsBadReadPtr(Health, sizeof(void*)) || !Health->VTable || !UKismetSystemLibrary::IsValid(Health))
				return false;

			if (Health != g_AutoHealSavedComp)
			{
				g_AutoHealSavedComp = Health;
				g_AutoHealUnlimitedApplied = false;
			}

			int32 Rpcs = 0;
			const EPlayerHealthStatus CurStatus = Health->HealthStatus;
			if (OutStatus) *OutStatus = static_cast<uint8>(CurStatus);
			if (OutHp) *OutHp = Health->Resource;
			if (OutMaxHp) *OutMaxHp = Health->MaxResource;
			if (OutUnlim) *OutUnlim = (Health->bUnlimited != 0) ? 1 : 0;

			if (bEnabled)
			{
				const float MissingHp = Health->MaxResource - Health->Resource;
				ELimbType DummyLimb = ELimbType::LT_None;
				const bool bLimbNeedsFix = Health->IsAnyLimbBelowFullHealth(&DummyLimb) || Health->IsAnyLimbBroken(&DummyLimb);
				const bool bNeedsStatusFix = (CurStatus != EPlayerHealthStatus::HS_Healthy &&
					CurStatus != EPlayerHealthStatus::HS_Dead &&
					CurStatus != EPlayerHealthStatus::HS_NotAvailable);
				const bool bNeedsReviveFix = (Health->MaxRevives > 0 && Health->RemainingRevives < Health->MaxRevives);
				const bool bNeedsHpFix = (MissingHp >= 1.0f);

				// Throttle client RPCs so high-latency connections do not flood the reliable channel while waiting for replication.
				if (!bHasAuthority && (bNeedsHpFix || bLimbNeedsFix || bNeedsStatusFix || bNeedsReviveFix))
				{
					const bool bUrgent = (MissingHp >= 10.0f) || (Health->MaxResource > 0.0f && Health->Resource < Health->MaxResource * 0.7f) || bLimbNeedsFix;
					const uint64_t CooldownMs = bUrgent ? 150 : 350;
					if (LastRpcMs != 0 && (NowMs - LastRpcMs) < CooldownMs)
					{
						if (OutRpcCount) *OutRpcCount = 0;
						return true;
					}
				}

				// Only Host may call Server_SetUnlimitedResource; never send Server_SetMaxResource/Server_SetMaxLimbHealth
				// with out-of-range values as a Client or UE5 NetValidate immediately kicks the player.
				if (bHasAuthority && (!g_AutoHealUnlimitedApplied || Health->bUnlimited == 0))
				{
					Health->Server_SetUnlimitedResource(true);
					g_AutoHealUnlimitedApplied = true;
					++Rpcs;
				}

				if (bNeedsHpFix)
				{
					Health->Server_SetCurrentResourceToMax();
					++Rpcs;
				}

				if (bLimbNeedsFix)
				{
					Health->Server_ResetAllLimbHealth();
					Health->Server_ResetAllLimbTickets();
					Rpcs += 2;
				}

				if (bNeedsStatusFix)
				{
					Health->Server_SetHealthStatus(EPlayerHealthStatus::HS_Healthy);
					++Rpcs;
				}

				if (bNeedsReviveFix)
				{
					Health->Server_ResetRevives();
					Health->Server_ResetReviveHealth();
					Rpcs += 2;
				}
			}
			else if (g_AutoHealUnlimitedApplied)
			{
				if (bHasAuthority)
				{
					Health->Server_SetUnlimitedResource(false);
					++Rpcs;
				}
				g_AutoHealUnlimitedApplied = false;
			}

			if (OutRpcCount) *OutRpcCount = Rpcs;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeAutoHealTickRaw exception 0x%08X", GetExceptionCode());
			return false;
		}
	}
}

void Cheats::HealAndRestorePlayer()
{
	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World || Utils::bIsLoading.load())
		return;
	if (!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
		return;

	uint8 PrevStatus = 0;
	const bool bOk = SafeHealAndRestorePlayerRaw(GVars.ReadyOrNotChar, &PrevStatus);
	const bool bAuth = (GVars.PlayerController && GVars.PlayerController->HasAuthority());
	DX12::Log("[Health] HealAndRestorePlayer ok=%d auth=%d prevStatus=%u", (int)bOk, (int)bAuth, (unsigned)PrevStatus);
}

void Cheats::UpdateAutoHeal()
{
	if ((!CVars.AutoHeal && !g_AutoHealUnlimitedApplied) || Utils::bIsLoading.load())
		return;

	const uint64_t NowMs = GetTickCount64();
	if (CVars.AutoHeal && g_LastAutoHealMs != 0 && (NowMs - g_LastAutoHealMs) < 30)
		return;
	g_LastAutoHealMs = NowMs;

	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World)
		return;
	if (!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
		return;

	const bool bAuth = (GVars.PlayerController && GVars.PlayerController->HasAuthority());
	int32 RpcCount = 0;
	uint8 Status = 0;
	float Hp = 0.0f;
	float MaxHp = 0.0f;
	int32 Unlim = 0;
	if (SafeAutoHealTickRaw(GVars.ReadyOrNotChar, CVars.AutoHeal, bAuth, NowMs, g_LastAutoHealRpcMs, &RpcCount, &Status, &Hp, &MaxHp, &Unlim) && RpcCount > 0)
	{
		g_LastAutoHealRpcMs = NowMs;
		DX12::Log("[AutoHeal] rpcs=%d auth=%d hp=%.1f/%.1f unlim=%d status=%u",
			RpcCount, (int)bAuth, Hp, MaxHp, Unlim, (unsigned)Status);
	}
}

namespace
{
	bool SafeInstantToolTickRaw(AReadyOrNotCharacter* LocalChar, uint64_t NowMs, bool* OutCompleted, void** OutToolPtr, void** OutTargetPtr)
	{
		if (OutCompleted) *OutCompleted = false;
		if (OutToolPtr) *OutToolPtr = nullptr;
		if (OutTargetPtr) *OutTargetPtr = nullptr;
		if (!LocalChar || IsBadReadPtr(LocalChar, sizeof(void*)) || !LocalChar->VTable)
			return false;

		__try
		{
			UInventoryComponent* Inv = LocalChar->InventoryComp;
			if (!Inv || IsBadReadPtr(Inv, sizeof(void*)) || !Inv->VTable || !UKismetSystemLibrary::IsValid(Inv))
				return false;

			ATool* ActiveTool = nullptr;
			ABaseItem* Equipped = Inv->GetEquippedItem();
			if (Equipped && !IsBadReadPtr(Equipped, sizeof(void*)) && Equipped->VTable &&
				UKismetSystemLibrary::IsValid(Equipped) && Equipped->IsA(ATool::StaticClass()))
			{
				ATool* Tool = static_cast<ATool*>(Equipped);
				if (Tool->bOperating != 0)
					ActiveTool = Tool;
			}

			if (!ActiveTool)
			{
				const int32 Count = Inv->InventoryItems.Num();
				if (Count > 0 && Count <= 64)
				{
					for (int32 i = 0; i < Count; ++i)
					{
						ABaseItem* Item = Inv->InventoryItems[i];
						if (!Item || IsBadReadPtr(Item, sizeof(void*)) || !Item->VTable || !UKismetSystemLibrary::IsValid(Item))
							continue;
						if (!Item->IsA(ATool::StaticClass()))
							continue;

						ATool* Tool = static_cast<ATool*>(Item);
						if (Tool->bOperating != 0)
						{
							ActiveTool = Tool;
							break;
						}
					}
				}
			}

			if (!ActiveTool)
				return true;

			AActor* Target = ActiveTool->TargetActor;
			if (!Target || IsBadReadPtr(Target, sizeof(void*)) || !Target->VTable || !UKismetSystemLibrary::IsValid(Target))
				return true;

			if (g_LastInstantToolPtr == ActiveTool &&
				g_LastInstantToolTarget == Target &&
				g_LastInstantToolCompleteMs != 0 &&
				(NowMs - g_LastInstantToolCompleteMs) < 400)
			{
				return true;
			}

			ActiveTool->CurrentOperatingTime = ActiveTool->MaxOperatingTime;
			ActiveTool->Server_ToolComplete();

			g_LastInstantToolPtr = ActiveTool;
			g_LastInstantToolTarget = Target;
			g_LastInstantToolCompleteMs = NowMs;

			if (OutCompleted) *OutCompleted = true;
			if (OutToolPtr) *OutToolPtr = ActiveTool;
			if (OutTargetPtr) *OutTargetPtr = Target;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeInstantToolTickRaw exception 0x%08X", GetExceptionCode());
			return false;
		}
	}

	bool SafeUnlockDoorsRaw(AReadyOrNotGameState* GameState, AReadyOrNotCharacter* LocalChar, bool bHasAuthority, int32* OutUnlocked, bool* OutUsedTool)
	{
		if (OutUnlocked) *OutUnlocked = 0;
		if (OutUsedTool) *OutUsedTool = false;
		if (!GameState || IsBadReadPtr(GameState, sizeof(void*)) || !GameState->VTable)
			return false;

		__try
		{
			ATool* Tool = nullptr;
			if (!bHasAuthority && LocalChar && !IsBadReadPtr(LocalChar, sizeof(void*)) && LocalChar->VTable)
			{
				UInventoryComponent* Inv = LocalChar->InventoryComp;
				if (Inv && !IsBadReadPtr(Inv, sizeof(void*)) && Inv->VTable && UKismetSystemLibrary::IsValid(Inv))
				{
					const int32 InvCount = Inv->InventoryItems.Num();
					if (InvCount > 0 && InvCount <= 64)
					{
						for (int32 i = 0; i < InvCount; ++i)
						{
							ABaseItem* Item = Inv->InventoryItems[i];
							if (!Item || IsBadReadPtr(Item, sizeof(void*)) || !Item->VTable || !UKismetSystemLibrary::IsValid(Item))
								continue;

							if (Item->IsA(AMultitool::StaticClass()) || Item->IsA(ALockpickGun::StaticClass()))
							{
								Tool = static_cast<ATool*>(Item);
								break;
							}
							if (!Tool && Item->IsA(ATool::StaticClass()))
							{
								Tool = static_cast<ATool*>(Item);
							}
						}
					}
				}
			}

			const int32 DoorCount = GameState->AllDoors.Num();
			if (DoorCount <= 0 || DoorCount > 512)
				return true;

			int32 Unlocked = 0;
			int32 ToolRpcCount = 0;
			for (int32 i = 0; i < DoorCount; ++i)
			{
				ADoor* Door = GameState->AllDoors[i];
				if (!Door || IsBadReadPtr(Door, sizeof(void*)) || !Door->VTable || !UKismetSystemLibrary::IsValid(Door))
					continue;
				if (!Door->bLocked)
					continue;

				Door->bLocked = false;
				if (!bHasAuthority && Tool && ToolRpcCount < 32)
				{
					Tool->Server_StartUsingTool(Door);
					Tool->Server_ToolComplete();
					++ToolRpcCount;
					if (OutUsedTool) *OutUsedTool = true;
				}
				++Unlocked;
			}

			if (OutUnlocked) *OutUnlocked = Unlocked;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeUnlockDoorsRaw exception 0x%08X", GetExceptionCode());
			return false;
		}
	}
}

void Cheats::UpdateInstantTool()
{
	if (!CVars.InstantTool || Utils::bIsLoading.load())
		return;

	const uint64_t NowMs = GetTickCount64();
	if (g_LastInstantToolPollMs != 0 && (NowMs - g_LastInstantToolPollMs) < 50)
		return;
	g_LastInstantToolPollMs = NowMs;

	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World)
		return;
	if (!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
		return;

	bool bCompleted = false;
	void* ToolPtr = nullptr;
	void* TargetPtr = nullptr;
	if (SafeInstantToolTickRaw(GVars.ReadyOrNotChar, NowMs, &bCompleted, &ToolPtr, &TargetPtr) && bCompleted)
	{
		const bool bAuth = (GVars.PlayerController && GVars.PlayerController->HasAuthority());
		DX12::Log("[InstantTool] Server_ToolComplete tool=%p target=%p auth=%d", ToolPtr, TargetPtr, (int)bAuth);
	}
}

namespace
{
	AZipcuffs* SafeFindLocalZipcuffsRaw(AReadyOrNotCharacter* LocalChar)
	{
		if (!LocalChar || IsBadReadPtr(LocalChar, sizeof(void*)) || !LocalChar->VTable)
			return nullptr;

		__try
		{
			UInventoryComponent* Inv = LocalChar->InventoryComp;
			if (!Inv || IsBadReadPtr(Inv, sizeof(void*)) || !Inv->VTable || !UKismetSystemLibrary::IsValid(Inv))
				return nullptr;

			ABaseItem* Equipped = Inv->GetEquippedItem();
			if (Equipped && !IsBadReadPtr(Equipped, sizeof(void*)) && Equipped->VTable &&
				UKismetSystemLibrary::IsValid(Equipped) && Equipped->IsA(AZipcuffs::StaticClass()))
			{
				return static_cast<AZipcuffs*>(Equipped);
			}

			const int32 Count = Inv->InventoryItems.Num();
			if (Count > 0 && Count <= 64)
			{
				for (int32 i = 0; i < Count; ++i)
				{
					ABaseItem* Item = Inv->InventoryItems[i];
					if (!Item || IsBadReadPtr(Item, sizeof(void*)) || !Item->VTable || !UKismetSystemLibrary::IsValid(Item))
						continue;
					if (Item->IsA(AZipcuffs::StaticClass()))
						return static_cast<AZipcuffs*>(Item);
				}
			}

			return nullptr;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return nullptr;
		}
	}

	bool SafeClientArrestCharacterRaw(AReadyOrNotCharacter* LocalChar, AReadyOrNotCharacter* TargetChar, void** OutCuffsPtr)
	{
		if (OutCuffsPtr) *OutCuffsPtr = nullptr;
		if (!LocalChar || !TargetChar ||
			IsBadReadPtr(LocalChar, sizeof(void*)) || IsBadReadPtr(TargetChar, sizeof(void*)) ||
			!LocalChar->VTable || !TargetChar->VTable)
			return false;

		AZipcuffs* Cuffs = SafeFindLocalZipcuffsRaw(LocalChar);
		if (!Cuffs)
			return false;

		if (OutCuffsPtr) *OutCuffsPtr = Cuffs;

		__try
		{
			Cuffs->Server_ArrestStart(TargetChar);
			Cuffs->Server_ArrestComplete();
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] ClientArrestCharacter exception 0x%08X (target=%p)", GetExceptionCode(), (void*)TargetChar);
			return false;
		}

		__try
		{
			if (!TargetChar->HasBeenReported())
				LocalChar->Server_ReportToTOC(TargetChar, false, false);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] ClientArrestCharacter ReportToTOC exception 0x%08X (target=%p)", GetExceptionCode(), (void*)TargetChar);
		}

		return true;
	}

	bool SafeInstantArrestTickRaw(AReadyOrNotCharacter* LocalChar, uint64_t NowMs, bool* OutCompleted, void** OutCuffsPtr, void** OutTargetPtr)
	{
		if (OutCompleted) *OutCompleted = false;
		if (OutCuffsPtr) *OutCuffsPtr = nullptr;
		if (OutTargetPtr) *OutTargetPtr = nullptr;
		if (!LocalChar || IsBadReadPtr(LocalChar, sizeof(void*)) || !LocalChar->VTable)
			return false;

		AZipcuffs* Cuffs = SafeFindLocalZipcuffsRaw(LocalChar);
		if (!Cuffs)
			return true;

		__try
		{
			if (!Cuffs->bArresting)
				return true;

			AReadyOrNotCharacter* Target = Cuffs->TargetedCharacter ? Cuffs->TargetedCharacter : LocalChar->CurrentlyArresting;
			if (g_LastInstantArrestPtr == Cuffs &&
				g_LastInstantArrestTarget == Target &&
				g_LastInstantArrestCompleteMs != 0 &&
				(NowMs - g_LastInstantArrestCompleteMs) < 400)
			{
				return true;
			}

			Cuffs->Server_ArrestComplete();

			g_LastInstantArrestPtr = Cuffs;
			g_LastInstantArrestTarget = Target;
			g_LastInstantArrestCompleteMs = NowMs;

			if (OutCompleted) *OutCompleted = true;
			if (OutCuffsPtr) *OutCuffsPtr = Cuffs;
			if (OutTargetPtr) *OutTargetPtr = Target;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeInstantArrestTickRaw exception 0x%08X", GetExceptionCode());
			return false;
		}
	}
}

void Cheats::UpdateInstantArrest()
{
	if (!CVars.InstantArrest || Utils::bIsLoading.load())
		return;

	const uint64_t NowMs = GetTickCount64();
	if (g_LastInstantArrestPollMs != 0 && (NowMs - g_LastInstantArrestPollMs) < 50)
		return;
	g_LastInstantArrestPollMs = NowMs;

	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World)
		return;
	if (!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
		return;

	bool bCompleted = false;
	void* CuffsPtr = nullptr;
	void* TargetPtr = nullptr;
	if (SafeInstantArrestTickRaw(GVars.ReadyOrNotChar, NowMs, &bCompleted, &CuffsPtr, &TargetPtr) && bCompleted)
	{
		const bool bAuth = (GVars.PlayerController && GVars.PlayerController->HasAuthority());
		DX12::Log("[InstantArrest] Server_ArrestComplete cuffs=%p target=%p auth=%d", CuffsPtr, TargetPtr, (int)bAuth);
	}
}

namespace
{
	inline bool IsValidCompRaw(UObject* Obj)
	{
		return Obj && !IsBadReadPtr(Obj, sizeof(void*)) && Obj->VTable && UKismetSystemLibrary::IsValid(Obj);
	}

	inline void SetMeshOwnerNoSeeRaw(UPrimitiveComponent* Comp, bool bOwnerNoSee)
	{
		if (IsValidCompRaw(Comp))
			Comp->SetOwnerNoSee(bOwnerNoSee);
	}

	void ApplyThirdPersonMeshVisRaw(APlayerCharacter* PC, bool bThirdPerson)
	{
		SetMeshOwnerNoSeeRaw(PC->Mesh, !bThirdPerson);
		SetMeshOwnerNoSeeRaw(PC->FaceMesh, !bThirdPerson);
		SetMeshOwnerNoSeeRaw(PC->CustomizationFaceMesh, !bThirdPerson);
		SetMeshOwnerNoSeeRaw(PC->Mesh1P, bThirdPerson);
		SetMeshOwnerNoSeeRaw(PC->MeshBody1P, bThirdPerson);

		const int32 FpCount = PC->CustomizationFirstPersonMeshes.Num();
		if (FpCount > 0 && FpCount <= 32)
		{
			for (int32 i = 0; i < FpCount; ++i)
				SetMeshOwnerNoSeeRaw(PC->CustomizationFirstPersonMeshes[i], bThirdPerson);
		}

		const int32 FpBodyCount = PC->CustomizationFirstPersonBodyMeshes.Num();
		if (FpBodyCount > 0 && FpBodyCount <= 32)
		{
			for (int32 i = 0; i < FpBodyCount; ++i)
				SetMeshOwnerNoSeeRaw(PC->CustomizationFirstPersonBodyMeshes[i], bThirdPerson);
		}

		const int32 CustomTpCount = PC->CustomizationSkeletalMeshes.Num();
		if (CustomTpCount > 0 && CustomTpCount <= 64)
		{
			for (int32 i = 0; i < CustomTpCount; ++i)
				SetMeshOwnerNoSeeRaw(PC->CustomizationSkeletalMeshes[i], !bThirdPerson);
		}

		const int32 TpCount = PC->MeshComps.Num();
		if (TpCount > 0 && TpCount <= 64)
		{
			for (int32 i = 0; i < TpCount; ++i)
				SetMeshOwnerNoSeeRaw(PC->MeshComps[i], !bThirdPerson);
		}
	}

	bool SafeUpdateThirdPersonRaw(AReadyOrNotCharacter* LocalChar, APlayerController* Controller, bool bWantThirdPerson, float Distance, FName FreeCamName, FName DefaultCamName)
	{
		if (!LocalChar || IsBadReadPtr(LocalChar, sizeof(void*)) || !LocalChar->VTable)
			return false;
		if (!Controller || IsBadReadPtr(Controller, sizeof(void*)) || !Controller->VTable)
			return false;

		__try
		{
			if (!LocalChar->IsA(APlayerCharacter::StaticClass()))
				return false;

			APlayerCharacter* PC = static_cast<APlayerCharacter*>(LocalChar);
			APlayerCameraManager* CamMgr = Controller->PlayerCameraManager;
			if (!IsValidCompRaw(CamMgr))
				return false;

			if (PC != g_ThirdPersonSavedChar)
			{
				g_ThirdPersonSavedChar = PC;
				g_ThirdPersonActive = false;
				g_SavedFreeCamParams = false;
			}

			if (bWantThirdPerson)
			{
				if (!g_ThirdPersonActive)
				{
					g_SavedFreeCamDistance = CamMgr->FreeCamDistance;
					g_SavedFreeCamOffset = CamMgr->FreeCamOffset;
					g_SavedFreeCamParams = true;

					Controller->ClientSetCameraMode(FreeCamName);
					PC->bIsThirdPerson = true;
					ApplyThirdPersonMeshVisRaw(PC, true);
					g_ThirdPersonActive = true;

					DX12::Log("[ThirdPerson] FreeCam enabled camMgr=%p dist=%.1f mesh=%p",
						(void*)CamMgr, Distance, (void*)PC->Mesh);
				}

				CamMgr->FreeCamDistance = Distance;
				CamMgr->FreeCamOffset = FVector{ 0.0f, 0.0f, 55.0f };
				ApplyThirdPersonMeshVisRaw(PC, true);
			}
			else if (g_ThirdPersonActive)
			{
				Controller->ClientSetCameraMode(DefaultCamName);
				if (g_SavedFreeCamParams)
				{
					CamMgr->FreeCamDistance = g_SavedFreeCamDistance;
					CamMgr->FreeCamOffset = g_SavedFreeCamOffset;
					g_SavedFreeCamParams = false;
				}
				PC->bIsThirdPerson = false;
				ApplyThirdPersonMeshVisRaw(PC, false);
				g_ThirdPersonActive = false;

				DX12::Log("[ThirdPerson] FreeCam disabled");
			}

			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeUpdateThirdPersonRaw exception 0x%08X", GetExceptionCode());
			return false;
		}
	}

	void SafeApplySpinBotAnimPoseRaw(UAnimInstance* AnimInst, float LeanY)
	{
		if (!IsValidCompRaw(AnimInst))
			return;

		__try
		{
			if (AnimInst->IsA(URoNAnimInstance_PlayerTP_V3::StaticClass()))
			{
				auto* TP = static_cast<URoNAnimInstance_PlayerTP_V3*>(AnimInst);
				TP->AimOffsetAlpha = 1.0f;
				TP->AimOffsets.X = 0.0;
				TP->AimOffsets.Y = -89.0;
				TP->LeanAngleY = LeanY;
				TP->LeanAngleZ = -12.0f;
			}
			else if (AnimInst->IsA(URoNAnimInstance_PlayerTP_V2::StaticClass()))
			{
				auto* TP = static_cast<URoNAnimInstance_PlayerTP_V2*>(AnimInst);
				TP->AimOffsetAlpha = 1.0f;
				TP->AimOffsets.X = 0.0;
				TP->AimOffsets.Y = -89.0;
				TP->LeanAngleY = LeanY;
				TP->LeanAngleZ = -12.0f;
			}
			else if (AnimInst->IsA(URoNAnimInstance_PlayerTP::StaticClass()))
			{
				auto* TP = static_cast<URoNAnimInstance_PlayerTP*>(AnimInst);
				TP->AimOffsetAlpha = 1.0f;
				TP->AimOffsets.X = 0.0;
				TP->AimOffsets.Y = -89.0;
				TP->LeanAngleY = LeanY;
				TP->LeanAngleZ = -12.0f;
			}
			else if (AnimInst->IsA(URoNAnimInstance_HumanBase_V2::StaticClass()))
			{
				auto* HB = static_cast<URoNAnimInstance_HumanBase_V2*>(AnimInst);
				HB->bEnableAimOffset = true;
				HB->AimOffsetAlpha = 1.0f;
				HB->FinalAimOffsetAlpha = 1.0f;
				HB->AimOffsetInterpolated.X = 0.0;
				HB->AimOffsetInterpolated.Y = -89.0;
				HB->AO_2DVector.X = 0.0;
				HB->AO_2DVector.Y = -89.0;
			}
			else if (AnimInst->IsA(URoNAnimInstance_HumanBase::StaticClass()))
			{
				auto* HB = static_cast<URoNAnimInstance_HumanBase*>(AnimInst);
				HB->bEnableAimOffset = true;
				HB->AimOffsetAlpha = 1.0f;
				HB->FinalAimOffsetAlpha = 1.0f;
				HB->AimOffsetInterpolated.X = 0.0;
				HB->AimOffsetInterpolated.Y = -89.0;
				HB->AO_2DVector.X = 0.0;
				HB->AO_2DVector.Y = -89.0;
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	bool SafeUpdateSpinBotRaw(AReadyOrNotCharacter* LocalChar, APlayerController* Controller, bool bEnabled, float Speed, uint64_t NowMs)
	{
		if (!LocalChar || IsBadReadPtr(LocalChar, sizeof(void*)) || !LocalChar->VTable)
			return false;

		__try
		{
			if (!LocalChar->IsA(APlayerCharacter::StaticClass()))
				return false;

			APlayerCharacter* PC = static_cast<APlayerCharacter*>(LocalChar);
			UCharacterMovementComponent* MoveComp = PC->CharacterMovement;
			const bool bMoveValid = IsValidCompRaw(MoveComp);
			const bool bMeshValid = IsValidCompRaw(PC->Mesh);
			const bool bCtrlValid = (Controller && !IsBadReadPtr(Controller, sizeof(void*)) && Controller->VTable);

			if (PC != g_SpinBotSavedChar)
			{
				g_SpinBotSavedChar = PC;
				g_SpinBotFlagsSaved = false;
				g_SpinBotMeshRotSaved = false;
			}

			if (bEnabled)
			{
				float Dt = 0.016f;
				if (g_LastSpinFrameMs != 0 && NowMs > g_LastSpinFrameMs)
				{
					Dt = static_cast<float>(NowMs - g_LastSpinFrameMs) * 0.001f;
					if (Dt > 0.05f) Dt = 0.05f;
				}
				g_LastSpinFrameMs = NowMs;

				g_SpinYaw = fmodf(g_SpinYaw + Speed * Dt, 360.0f);
				if (g_SpinYaw < 0.0f) g_SpinYaw += 360.0f;
				g_SpinPhase = fmodf(g_SpinPhase + Dt * 8.0f, 6.2831853f);

				if (g_ThirdPersonActive)
				{
					if (!g_SpinBotFlagsSaved)
					{
						g_SavedUseControllerYaw = PC->bUseControllerRotationYaw;
						if (bMoveValid)
						{
							g_SavedOrientToMovement = MoveComp->bOrientRotationToMovement;
							g_SavedUseControllerDesiredRot = MoveComp->bUseControllerDesiredRotation;
						}
						g_SpinBotFlagsSaved = true;
					}

					PC->bUseControllerRotationYaw = 0;
					if (bMoveValid)
					{
						MoveComp->bUseControllerDesiredRotation = 0;
						MoveComp->bOrientRotationToMovement = 0;
					}

					if (g_SpinBotMeshRotSaved && bMeshValid)
					{
						FHitResult DummyHit{};
						PC->Mesh->K2_SetRelativeRotation(g_SavedMeshRelRot, false, &DummyHit, true);
						g_SpinBotMeshRotSaved = false;
					}

					PC->K2_SetActorRotation(FRotator{ 0.0f, g_SpinYaw, 0.0f }, true);
				}
				else
				{
					// First-person mode: never rotate RootComponent (which drags FirstPersonCameraComponent & Mesh1P).
					if (g_SpinBotFlagsSaved)
					{
						PC->bUseControllerRotationYaw = g_SavedUseControllerYaw;
						if (bMoveValid)
						{
							MoveComp->bOrientRotationToMovement = g_SavedOrientToMovement;
							MoveComp->bUseControllerDesiredRotation = g_SavedUseControllerDesiredRot;
						}
						if (bCtrlValid)
						{
							const FRotator CtrlRot = Controller->GetControlRotation();
							PC->K2_SetActorRotation(FRotator{ 0.0f, CtrlRot.Yaw, 0.0f }, true);
						}
						g_SpinBotFlagsSaved = false;
					}

					if (bMeshValid)
					{
						if (!g_SpinBotMeshRotSaved)
						{
							g_SavedMeshRelRot = PC->Mesh->RelativeRotation;
							g_SpinBotMeshRotSaved = true;
						}
						FHitResult DummyHit{};
						PC->Mesh->K2_SetRelativeRotation(FRotator{ 0.0f, g_SpinYaw - 90.0f, 0.0f }, false, &DummyHit, true);
					}
				}

				PC->Server_BaseAimRotation = FRotator{ -89.0f, g_SpinYaw, 0.0f };
				PC->RemoteViewPitch = 192;

				if (bMeshValid)
				{
					UAnimInstance* AnimInst = PC->Mesh->GetAnimInstance();
					if (AnimInst && IsValidCompRaw(AnimInst))
					{
						if (g_SpinBotLoggedAnimInst != AnimInst)
						{
							g_SpinBotLoggedAnimInst = AnimInst;
							DX12::Log("[SpinBot] animInst=%p tpV3=%d tpV2=%d tp=%d hbV2=%d hb=%d",
								(void*)AnimInst,
								(int)AnimInst->IsA(URoNAnimInstance_PlayerTP_V3::StaticClass()),
								(int)AnimInst->IsA(URoNAnimInstance_PlayerTP_V2::StaticClass()),
								(int)AnimInst->IsA(URoNAnimInstance_PlayerTP::StaticClass()),
								(int)AnimInst->IsA(URoNAnimInstance_HumanBase_V2::StaticClass()),
								(int)AnimInst->IsA(URoNAnimInstance_HumanBase::StaticClass()));
						}
						SafeApplySpinBotAnimPoseRaw(AnimInst, sinf(g_SpinPhase) * 35.0f);
					}
				}

				if (g_LastSpinRpcMs == 0 || (NowMs - g_LastSpinRpcMs) >= 33)
				{
					g_LastSpinRpcMs = NowMs;
					PC->Server_UpdateFreeLookCache(FRotator{ -89.0f, g_SpinYaw, 0.0f });
					PC->Server_UpdateCameraRotationRate(FRotator{ 0.0f, Speed, 0.0f });
				}
			}
			else if (g_SpinBotFlagsSaved || g_SpinBotMeshRotSaved)
			{
				if (g_SpinBotFlagsSaved)
				{
					PC->bUseControllerRotationYaw = g_SavedUseControllerYaw;
					if (bMoveValid)
					{
						MoveComp->bOrientRotationToMovement = g_SavedOrientToMovement;
						MoveComp->bUseControllerDesiredRotation = g_SavedUseControllerDesiredRot;
					}
					if (bCtrlValid)
					{
						const FRotator CtrlRot = Controller->GetControlRotation();
						PC->K2_SetActorRotation(FRotator{ 0.0f, CtrlRot.Yaw, 0.0f }, true);
					}
					g_SpinBotFlagsSaved = false;
				}

				if (g_SpinBotMeshRotSaved && bMeshValid)
				{
					FHitResult DummyHit{};
					PC->Mesh->K2_SetRelativeRotation(g_SavedMeshRelRot, false, &DummyHit, true);
					g_SpinBotMeshRotSaved = false;
				}

				PC->Server_UpdateFreeLookCache(FRotator{ 0.0f, 0.0f, 0.0f });
				PC->Server_UpdateCameraRotationRate(FRotator{ 0.0f, 0.0f, 0.0f });

				g_LastSpinFrameMs = 0;
				g_LastSpinRpcMs = 0;
			}

			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeUpdateSpinBotRaw exception 0x%08X", GetExceptionCode());
			return false;
		}
	}
}

void Cheats::UpdateThirdPerson()
{
	if (Utils::bIsLoading.load())
		return;

	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World)
		return;
	if (!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
		return;

	static const FName FreeCamName = UKismetStringLibrary::Conv_StringToName(L"FreeCam");
	static const FName DefaultCamName = UKismetStringLibrary::Conv_StringToName(L"Default");
	SafeUpdateThirdPersonRaw(GVars.ReadyOrNotChar, GVars.PlayerController, CVars.ThirdPerson, CVars.ThirdPersonDistance, FreeCamName, DefaultCamName);
}

void Cheats::UpdateSpinBot()
{
	if (Utils::bIsLoading.load())
		return;

	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World)
		return;
	if (!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
		return;

	SafeUpdateSpinBotRaw(GVars.ReadyOrNotChar, GVars.PlayerController, CVars.SpinBot, CVars.SpinBotSpeed, GetTickCount64());
}

void Cheats::ApplySpinBotAnimPose(UAnimInstance* AnimInst)
{
	if (!CVars.SpinBot || !AnimInst)
		return;

	SafeApplySpinBotAnimPoseRaw(AnimInst, sinf(g_SpinPhase) * 35.0f);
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
	auto* Gun = GVars.ReadyOrNotChar->GetEquippedWeapon();
	{
		std::lock_guard<std::mutex> Lock(g_WeaponModBackupMutex);
		if (g_WeaponModBackupWorld != GVars.World)
		{
			g_SavedWeaponMods.clear();
			g_SavedCharRecoil.clear();
			g_WeaponModBackupWorld = GVars.World;
		}
		auto& S = g_SavedWeaponMods[Gun];
		if (!S.bSavedPenetrate)
		{
			S.bSavedPenetrate = true;
			S.OrigAmmoPenDist = Gun->CurrentAmmoType.PenetrationDistance;
			S.OrigAmmoPenLevel = Gun->CurrentAmmoType.PenetrationLevel;
			S.OrigWeaponPenDist = Gun->PenetrationDistance;
		}
	}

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
	auto* Gun = GVars.ReadyOrNotChar->GetEquippedWeapon();
	{
		std::lock_guard<std::mutex> Lock(g_WeaponModBackupMutex);
		if (g_WeaponModBackupWorld != GVars.World)
		{
			g_SavedWeaponMods.clear();
			g_SavedCharRecoil.clear();
			g_WeaponModBackupWorld = GVars.World;
		}
		auto& S = g_SavedWeaponMods[Gun];
		if (!S.bSavedAutoFire)
		{
			S.bSavedAutoFire = true;
			S.OrigAvailableFireModes.clear();
			const int32 Num = Gun->AvailableFireModes.Num();
			if (Num > 0 && Num < 32)
			{
				for (int32 i = 0; i < Num; ++i)
					S.OrigAvailableFireModes.push_back(Gun->AvailableFireModes[i]);
			}
		}
	}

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

	auto* Gun = GVars.ReadyOrNotChar->GetEquippedWeapon();
	{
		std::lock_guard<std::mutex> Lock(g_WeaponModBackupMutex);
		if (g_WeaponModBackupWorld != GVars.World)
		{
			g_SavedWeaponMods.clear();
			g_SavedCharRecoil.clear();
			g_WeaponModBackupWorld = GVars.World;
		}
		auto& S = g_SavedWeaponMods[Gun];
		if (!S.bSavedInstaKill)
		{
			S.bSavedInstaKill = true;
			S.OrigAmmoDismemberment = Gun->CurrentAmmoType.DismembermentDamage;
			S.OrigAmmoDamage = Gun->CurrentAmmoType.Damage;
			S.OrigAmmoDurability = Gun->CurrentAmmoType.DurabilityDamage;
		}
	}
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

	auto* Gun = GVars.ReadyOrNotChar->GetEquippedWeapon();
	{
		std::lock_guard<std::mutex> Lock(g_WeaponModBackupMutex);
		if (g_WeaponModBackupWorld != GVars.World)
		{
			g_SavedWeaponMods.clear();
			g_SavedCharRecoil.clear();
			g_WeaponModBackupWorld = GVars.World;
		}
		auto& S = g_SavedWeaponMods[Gun];
		if (!S.bSavedFireRate)
		{
			S.bSavedFireRate = true;
			S.OrigFireRate = Gun->FireRate;
		}
	}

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
	{
		std::lock_guard<std::mutex> Lock(g_WeaponModBackupMutex);
		if (g_WeaponModBackupWorld != GVars.World)
		{
			g_SavedWeaponMods.clear();
			g_SavedCharRecoil.clear();
			g_WeaponModBackupWorld = GVars.World;
		}
		auto& S = g_SavedWeaponMods[Gun];
		if (!S.bSavedSpread)
		{
			S.bSavedSpread = true;
			S.OrigSpreadPattern = Gun->SpreadPattern;
			S.OrigPendingSpread = Gun->PendingSpread;
			S.OrigSpreadReturnRate = Gun->SpreadReturnRate;
			S.OrigFirstShotSpread = Gun->FirstShotSpread;
			S.OrigVelocitySpreadMultiplier = Gun->VelocitySpreadMultiplier;
			S.OrigVelocityRecoilMultiplier_Spread = Gun->VelocityRecoilMultiplier;
			S.OrigADSSpreadMultiplier = Gun->ADSSpreadMultiplier;
			S.OrigIgnoreAmmoTypeSpread = Gun->bIgnoreAmmoTypeSpread;
		}
	}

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
	ABaseMagazineWeapon* Gun = GVars.ReadyOrNotChar->GetEquippedWeapon();
	{
		std::lock_guard<std::mutex> Lock(g_WeaponModBackupMutex);
		if (g_WeaponModBackupWorld != GVars.World)
		{
			g_SavedWeaponMods.clear();
			g_SavedCharRecoil.clear();
			g_WeaponModBackupWorld = GVars.World;
		}
		auto& S = g_SavedWeaponMods[Gun];
		if (!S.bSavedRecoil)
		{
			S.bSavedRecoil = true;
			S.OrigRecoilMultiplierPitch = Gun->RecoilMultiplierPitch;
			S.OrigRecoilMultiplierYaw = Gun->RecoilMultiplierYaw;
			S.OrigFirstShotRecoil = Gun->FirstShotRecoil;
			S.OrigRecoilFireStrength = Gun->RecoilFireStrength;
			S.OrigRecoilFireStrengthFirst = Gun->RecoilFireStrengthFirst;
			S.OrigRecoilAngleStrength = Gun->RecoilAngleStrength;
			S.OrigRecoilRandomness = Gun->RecoilRandomness;
			S.OrigRecoilFireADSModifier = Gun->RecoilFireADSModifier;
			S.OrigRecoilAngleADSModifier = Gun->RecoilAngleADSModifier;
			S.OrigRecoilBuildupADSModifier = Gun->RecoilBuildupADSModifier;
			S.OrigRecoilHasBuildup = Gun->RecoilHasBuildup;
			S.OrigRecoilBuildupDampStrength = Gun->RecoilBuildupDampStrength;
			S.OrigWobble = Gun->Wobble;
			S.OrigFirstShotResetTime = Gun->FirstShotResetTime;
			S.OrigRecoilPattern.clear();
			const int32 PatNum = Gun->RecoilPattern.Num();
			if (PatNum > 0 && PatNum < 256)
			{
				for (int32 i = 0; i < PatNum; ++i)
					S.OrigRecoilPattern.push_back(Gun->RecoilPattern[i]);
			}
			S.OrigRecoilPositionBuildup = Gun->RecoilPositionBuildup;
			S.OrigRecoilRotationBuildup = Gun->RecoilRotationBuildup;
			S.OrigVelocityRecoilMultiplier = Gun->VelocityRecoilMultiplier;
			S.OrigADSRecoilMultiplier = Gun->ADSRecoilMultiplier;
			S.OrigFireCameraShake = Gun->FireCameraShake;
			S.OrigFireCameraShakeInst = Gun->FireCameraShakeInst;
			S.OrigReloadCameraShake = Gun->Reload_CameraShake;
			S.OrigReloadEmptyCameraShake = Gun->ReloadEmpty_CameraShake;
			S.OrigProcRecoilTrans = Gun->ProcRecoil_Trans;
			S.OrigProcRecoilRot = Gun->ProcRecoil_Rot;
			S.OrigProcRecoilTransBuildup = Gun->ProcRecoil_Trans_Buildup;
			S.OrigProcRecoilRotBuildup = Gun->ProcRecoil_Rot_Buildup;
			S.OrigCalculateProcRecoil = Gun->bCalculateProcRecoil;
			S.OrigCurrentHighTimer = Gun->CurrentHighTimer;
			S.OrigFireHighTimer = Gun->FireHighTimer;
			S.OrigRecoilFireTime = Gun->RecoilFireTime;
			S.OrigRecoilReturnRate = Gun->RecoilReturnRate;
			S.OrigRecoilReturnInterpSpeed = Gun->RecoilReturnInterpSpeed;
			S.OrigRecoilReturnPercentage = Gun->RecoilReturnPercentage;
			S.OrigRecoilDampStrength = Gun->RecoilDampStrength;
			S.OrigUseFireLoopAnims = Gun->bUseFireLoopAnims;
		}
		if (g_SavedCharRecoil.find(Character) == g_SavedCharRecoil.end())
		{
			SavedCharRecoilState CS{};
			CS.WeaponBobRot = Character->WeaponBobRot;
			CS.WeaponBobTrans = Character->WeaponBobTrans;
			CS.CameraBobRot = Character->CameraBobRot;
			CS.CameraBobTrans = Character->CameraBobTrans;
			CS.MeshspaceRecoilMovementMultiplier = Character->MeshspaceRecoilMovementMultiplier;
			CS.RecoilSpeed = Character->RecoilSpeed;
			g_SavedCharRecoil.emplace(Character, CS);
		}
	}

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
	Gun->RecoilPattern.Clear();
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
	if (!GVars.ReadyOrNotChar || !GVars.PlayerController || !Utils::IsValidActor(GVars.ReadyOrNotChar))
		return;
	APlayerCharacter* PlayerChar = reinterpret_cast<APlayerCharacter*>(GVars.ReadyOrNotChar);
	if (CVars.SpeedEnabled)
	{
		if (GVars.PlayerController->HasAuthority())
			PlayerChar->Server_SetWalkSpeed(240.0f * CVars.Speed, 240.0f * CVars.Speed); // 240 is default walk speed
		else
			PlayerChar->Client_SetWalkSpeed(240.0f * CVars.Speed, 240.0f * CVars.Speed); // 240 is default walk speed
		g_SpeedModified = true;
	}
	else if (g_SpeedModified)
	{
		if (GVars.PlayerController->HasAuthority())
			PlayerChar->Server_SetWalkSpeed(240.0f, 240.0f);
		else
			PlayerChar->Client_SetWalkSpeed(240.0f, 240.0f);
		g_SpeedModified = false;
	}
}

void Cheats::AddMag()
{
	if (!GVars.ReadyOrNotChar || !GVars.PlayerController) return;
	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World || Utils::bIsLoading.load()) return;

	auto* Gun = GVars.ReadyOrNotChar->GetEquippedWeapon();
	if (!Gun || !Utils::IsValidActor(Gun)) return;

	uint16 AddedAmmo = 0;
	uint16 AddedType = 0;
	int32 BeforeCount = 0;
	if (SafeAddMagazineRaw(Gun, &AddedAmmo, &AddedType, &BeforeCount))
	{
		DX12::Log("[AddMag] Server_AddMagazine ammo=%u type=%u mags=%d auth=%d",
			(unsigned)AddedAmmo, (unsigned)AddedType, BeforeCount,
			(int)GVars.PlayerController->HasAuthority());
	}
}

namespace
{
	bool SafeRefillLoadoutRaw(AReadyOrNotCharacter* LocalChar)
	{
		if (!LocalChar || IsBadReadPtr(LocalChar, sizeof(void*)) || !LocalChar->VTable)
			return false;

		__try
		{
			UInventoryComponent* Inv = LocalChar->InventoryComp;
			if (!Inv || IsBadReadPtr(Inv, sizeof(void*)) || !Inv->VTable || !UKismetSystemLibrary::IsValid(Inv))
				return false;

			Inv->Server_AttemptEquipNewLoadout(Inv->LastEquippedLoadout);
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeRefillLoadoutRaw exception 0x%08X", GetExceptionCode());
			return false;
		}
	}
}

void Cheats::RefillLoadout()
{
	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World || Utils::bIsLoading.load())
		return;
	if (!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
		return;

	const bool bOk = SafeRefillLoadoutRaw(GVars.ReadyOrNotChar);
	const bool bAuth = (GVars.PlayerController && GVars.PlayerController->HasAuthority());
	DX12::Log("[RefillLoadout] Server_AttemptEquipNewLoadout ok=%d auth=%d", (int)bOk, (int)bAuth);
}

void Cheats::ArrestAll(ETeam Team)
{
	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World || !GVars.PlayerController ||
		!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
		return;

	const bool bHasAuthority = GVars.PlayerController->HasAuthority();

	const std::vector<AActor*> Actors = Utils::GetActorsSnapshot();
	if (Actors.empty()) return;

	const uint64_t NowMs = GetTickCount64();
	int QueuedCount = 0;
	int WaitScoreCount = 0;
	std::vector<PendingArrestEntry> ToQueue;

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
				if (bHasAuthority && Char->IsA(ACyberneticCharacter::StaticClass()))
					SafeEnsureLiveArrestScore(static_cast<ACyberneticCharacter*>(Char));
				if (!Char->HasBeenReported())
					SafeReportToTOC(GVars.ReadyOrNotChar, Char);
				continue;
			}

			bool bWaitForScoring = false;
			if (bHasAuthority && Char->IsA(ACyberneticCharacter::StaticClass()))
			{
				ACyberneticCharacter* CyberChar = static_cast<ACyberneticCharacter*>(Char);
				if (!HasInitializedScoringBonuses(CyberChar))
				{
					SafeSurrenderCharacter(CyberChar);
					bWaitForScoring = true;
					++WaitScoreCount;
				}
			}

			ToQueue.push_back({ Char, NowMs, bWaitForScoring });
			++QueuedCount;
		}
	}

	if (!ToQueue.empty())
	{
		std::lock_guard<std::mutex> Lock(g_PendingArrestMutex);
		if (g_PendingArrestWorld != GVars.World)
		{
			g_PendingArrests.clear();
			g_PendingArrestWorld = GVars.World;
		}

		for (const PendingArrestEntry& Entry : ToQueue)
		{
			bool bExists = false;
			for (PendingArrestEntry& Existing : g_PendingArrests)
			{
				if (Existing.Target == Entry.Target)
				{
					Existing.bWaitForScoring = Existing.bWaitForScoring && Entry.bWaitForScoring;
					bExists = true;
					break;
				}
			}
			if (!bExists)
				g_PendingArrests.push_back(Entry);
		}

		g_LastPendingArrestCheckMs = 0;
		g_HasPendingArrests.store(!g_PendingArrests.empty(), std::memory_order_release);
	}

	DX12::Log("[ArrestAll] team=%d auth=%d mgr=%p queued=%d waitScore=%d",
		(int)Team, (int)bHasAuthority, (void*)SafeFindScoringManager(), QueuedCount, WaitScoreCount);
}

void Cheats::ArrestVIP()
{
	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World || !GVars.PlayerController ||
		!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar) || !GVars.GameState)
		return;

	Utils::CacheObjectives(true);

	const bool bHasAuthority = GVars.PlayerController->HasAuthority();

	const std::vector<AActor*> Actors = Utils::GetActorsSnapshot();
	if (Actors.empty())
		return;

	const uint64_t NowMs = GetTickCount64();
	int MatchedCount = 0;
	int QueuedCount = 0;
	int WaitScoreCount = 0;
	std::vector<PendingArrestEntry> ToQueue;

	for (AActor* Actor : Actors)
	{
		if (!Actor || !Utils::IsValidActor(Actor) || Actor == GVars.ReadyOrNotChar)
			continue;

		if (!Actor->IsA(ASuspectCharacter::StaticClass()) && !Actor->IsA(ACivilianCharacter::StaticClass()))
			continue;

		if (!Utils::IsMissionTarget(Actor))
			continue;

		++MatchedCount;

		AReadyOrNotCharacter* Char = reinterpret_cast<AReadyOrNotCharacter*>(Actor);
		if (!Char || !Char->VTable)
			continue;

		if (Char->IsDeadOrUnconscious() || Char->IsIncapacitated())
		{
			if (!Char->HasBeenReported())
				SafeReportToTOC(GVars.ReadyOrNotChar, Char);
			continue;
		}

		if (Char->IsArrested())
		{
			if (bHasAuthority && Char->IsA(ACyberneticCharacter::StaticClass()))
				SafeEnsureLiveArrestScore(static_cast<ACyberneticCharacter*>(Char));
			if (!Char->HasBeenReported())
				SafeReportToTOC(GVars.ReadyOrNotChar, Char);
			continue;
		}

		bool bWaitForScoring = false;
		if (bHasAuthority && Char->IsA(ACyberneticCharacter::StaticClass()))
		{
			ACyberneticCharacter* CyberChar = static_cast<ACyberneticCharacter*>(Char);
			if (!HasInitializedScoringBonuses(CyberChar))
			{
				SafeSurrenderCharacter(CyberChar);
				bWaitForScoring = true;
				++WaitScoreCount;
			}
		}

		ToQueue.push_back({ Char, NowMs, bWaitForScoring });
		++QueuedCount;
	}

	if (!ToQueue.empty())
	{
		std::lock_guard<std::mutex> Lock(g_PendingArrestMutex);
		if (g_PendingArrestWorld != GVars.World)
		{
			g_PendingArrests.clear();
			g_PendingArrestWorld = GVars.World;
		}

		for (const PendingArrestEntry& Entry : ToQueue)
		{
			bool bExists = false;
			for (PendingArrestEntry& Existing : g_PendingArrests)
			{
				if (Existing.Target == Entry.Target)
				{
					Existing.bWaitForScoring = Existing.bWaitForScoring && Entry.bWaitForScoring;
					bExists = true;
					break;
				}
			}
			if (!bExists)
				g_PendingArrests.push_back(Entry);
		}

		g_LastPendingArrestCheckMs = 0;
		g_HasPendingArrests.store(!g_PendingArrests.empty(), std::memory_order_release);
	}

	DX12::Log("[ArrestVIP] matched=%d auth=%d queued=%d waitScore=%d",
		MatchedCount, (int)bHasAuthority, QueuedCount, WaitScoreCount);
	if (MatchedCount == 0)
		Utils::LogMissionTargetDiagnostics();
}

void Cheats::TickPendingArrests()
{
	AReadyOrNotCharacter* TargetToArrest = nullptr;
	std::vector<AReadyOrNotCharacter*> ToReport;
	std::vector<ACyberneticCharacter*> ToScore;
	size_t RemainingCount = 0;
	bool bHasAuthority = false;

	{
		std::lock_guard<std::mutex> Lock(g_PendingArrestMutex);
		UWorld* LiveWorld = UWorld::GetWorld();
		if (g_PendingArrests.empty() || Utils::bIsLoading.load() || !LiveWorld ||
			!GVars.World || LiveWorld != GVars.World || LiveWorld != g_PendingArrestWorld ||
			!GVars.PlayerController ||
			!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
		{
			g_PendingArrests.clear();
			g_PendingArrestWorld = nullptr;
			g_LastPendingArrestCheckMs = 0;
			g_HasPendingArrests.store(false, std::memory_order_release);
			return;
		}

		bHasAuthority = GVars.PlayerController->HasAuthority();

		const uint64_t NowMs = GetTickCount64();
		if (g_LastPendingArrestCheckMs != 0 && (NowMs - g_LastPendingArrestCheckMs) < 150)
			return;

		std::vector<PendingArrestEntry> Keep;
		Keep.reserve(g_PendingArrests.size());

		for (const PendingArrestEntry& Entry : g_PendingArrests)
		{
			AReadyOrNotCharacter* Target = Entry.Target;
			if (!Target || !Utils::IsValidActor(Target) || !Target->VTable)
				continue;

			if (Target->IsDeadOrUnconscious() || Target->IsIncapacitated())
			{
				if (!Target->HasBeenReported())
					ToReport.push_back(Target);
				continue;
			}

			if (Target->IsArrested())
			{
				if (bHasAuthority && Target->IsA(ACyberneticCharacter::StaticClass()))
					ToScore.push_back(static_cast<ACyberneticCharacter*>(Target));
				if (!Target->HasBeenReported())
					ToReport.push_back(Target);
				continue;
			}

			if (!TargetToArrest)
			{
				const bool bScoringReady = !bHasAuthority || !Entry.bWaitForScoring ||
					!Target->IsA(ACyberneticCharacter::StaticClass()) ||
					HasInitializedScoringBonuses(static_cast<ACyberneticCharacter*>(Target));
				if (bScoringReady || (NowMs - Entry.EnqueuedMs) >= 3000)
				{
					TargetToArrest = Target;
					g_LastPendingArrestCheckMs = NowMs;
					continue;
				}
			}

			Keep.push_back(Entry);
		}

		g_PendingArrests.swap(Keep);
		RemainingCount = g_PendingArrests.size();
		g_HasPendingArrests.store(RemainingCount != 0, std::memory_order_release);
	}

	if (bHasAuthority)
	{
		for (ACyberneticCharacter* Cyber : ToScore)
		{
			if (Cyber && Utils::IsValidActor(Cyber) && Cyber->VTable)
				SafeEnsureLiveArrestScore(Cyber);
		}
	}

	for (AReadyOrNotCharacter* Target : ToReport)
	{
		if (Target && Utils::IsValidActor(Target) && Target->VTable)
			SafeReportToTOC(GVars.ReadyOrNotChar, Target);
	}

	if (TargetToArrest && Utils::IsValidActor(TargetToArrest) && TargetToArrest->VTable)
	{
		if (bHasAuthority)
		{
			SafeArrestCharacter(GVars.ReadyOrNotChar, TargetToArrest);
			DX12::Log("[ArrestAll] TickPendingArrests target=%p remaining=%zu zipcuffs=nullptr",
				(void*)TargetToArrest, RemainingCount);
		}
		else
		{
			void* CuffsPtr = nullptr;
			const bool bOk = SafeClientArrestCharacterRaw(GVars.ReadyOrNotChar, TargetToArrest, &CuffsPtr);
			DX12::Log("[ArrestAll][Client] TickPendingArrests target=%p cuffs=%p ok=%d remaining=%zu",
				(void*)TargetToArrest, CuffsPtr, (int)bOk, RemainingCount);
		}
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
	if (!CVars.Reticle || !g_CanDrawReticle.load(std::memory_order_relaxed)) return;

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
	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World || Utils::bIsLoading.load() ||
		!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar) ||
		!GVars.PlayerController)
		return;

	const int bHasAuth = GVars.PlayerController->HasAuthority() ? 1 : 0;

	const std::vector<AActor*> Actors = Utils::GetActorsSnapshot();
	if (Actors.empty()) return;

	std::vector<ABaseWeapon*> Weapons;
	int Scanned = 0;
	int SkippedInv = 0;
	int SkippedOwned = 0;
	int SkippedState = 0;

	for (AActor* Actor : Actors)
	{
		if (!Actor || !Utils::IsValidActor(Actor)) continue;

		if (Actor->IsA(ABaseWeapon::StaticClass()))
		{
			++Scanned;
			ABaseWeapon* Weapon = reinterpret_cast<ABaseWeapon*>(Actor);
			if (CanSafelyPickupWeaponEvidence(Weapon, &SkippedInv, &SkippedOwned, &SkippedState))
				Weapons.push_back(Weapon);
		}
	}

	if (Weapons.empty())
	{
		DX12::Log("[GetAllEvidence] scanned=%d queued=0 skippedInv=%d skippedOwned=%d skippedState=%d auth=%d",
			Scanned, SkippedInv, SkippedOwned, SkippedState, bHasAuth);
		return;
	}

	std::lock_guard<std::mutex> Lock(g_PendingEvidenceMutex);
	if (g_PendingEvidenceWorld != GVars.World)
	{
		g_PendingEvidence.clear();
		g_PendingEvidenceWorld = GVars.World;
		g_ActiveClientEvidence = nullptr;
		g_ActiveClientInteractComp = nullptr;
		g_ActiveClientEvidenceStartMs = 0;
		g_ClientInFlightEvidence.clear();
		g_ClientBurstRetries.clear();
		g_ClientEvidenceBurstMode = true;
		g_ClientLastBurstSendMs = 0;
		g_ClientBurstSentCount = 0;
		g_ClientBurstCollectedCount = 0;
	}
	else if (g_PendingEvidence.empty() && g_ClientInFlightEvidence.empty() && g_ActiveClientEvidence == nullptr)
	{
		g_ClientBurstRetries.clear();
		g_ClientEvidenceBurstMode = true;
		g_ClientLastBurstSendMs = 0;
		g_ClientBurstSentCount = 0;
		g_ClientBurstCollectedCount = 0;
	}

	for (ABaseWeapon* Weapon : Weapons)
	{
		if (Weapon == g_ActiveClientEvidence)
			continue;
		bool bInFlight = false;
		for (const auto& Entry : g_ClientInFlightEvidence)
		{
			if (Entry.Weapon == Weapon)
			{
				bInFlight = true;
				break;
			}
		}
		if (bInFlight)
			continue;
		if (std::find(g_PendingEvidence.begin(), g_PendingEvidence.end(), Weapon) == g_PendingEvidence.end())
		{
			g_PendingEvidence.push_back(Weapon);
		}
	}

	g_LastEvidencePickupMs = 0;
	g_HasPendingEvidence.store(!g_PendingEvidence.empty() || !g_ClientInFlightEvidence.empty() || g_ActiveClientEvidence != nullptr, std::memory_order_release);
	DX12::Log("[GetAllEvidence] scanned=%d queued=%zu skippedInv=%d skippedOwned=%d skippedState=%d auth=%d",
		Scanned, Weapons.size(), SkippedInv, SkippedOwned, SkippedState, bHasAuth);
}

void Cheats::TickPendingEvidence()
{
	if (!GVars.PlayerController)
		return;

	const bool bHasAuthority = GVars.PlayerController->HasAuthority();

	if (bHasAuthority)
	{
		ABaseWeapon* WeaponToPickup = nullptr;
		size_t RemainingCount = 0;
		{
			std::lock_guard<std::mutex> Lock(g_PendingEvidenceMutex);
			UWorld* LiveWorld = UWorld::GetWorld();
			if (g_PendingEvidence.empty() || Utils::bIsLoading.load() || !LiveWorld ||
				!GVars.World || LiveWorld != GVars.World || LiveWorld != g_PendingEvidenceWorld ||
				!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
			{
				g_PendingEvidence.clear();
				g_PendingEvidenceWorld = nullptr;
				g_ActiveClientEvidence = nullptr;
				g_ActiveClientInteractComp = nullptr;
				g_ActiveClientEvidenceStartMs = 0;
				g_ClientInFlightEvidence.clear();
				g_ClientBurstRetries.clear();
				g_ClientEvidenceBurstMode = true;
				g_ClientLastBurstSendMs = 0;
				g_ClientBurstSentCount = 0;
				g_ClientBurstCollectedCount = 0;
				g_HasPendingEvidence.store(false, std::memory_order_release);
				return;
			}

			if (GVars.ReadyOrNotChar->bIsCollectingEvidence)
				return;

			const uint64_t NowMs = GetTickCount64();
			if (g_LastEvidencePickupMs != 0 && (NowMs - g_LastEvidencePickupMs) < 150)
				return;

			while (!g_PendingEvidence.empty())
			{
				ABaseWeapon* Candidate = g_PendingEvidence.back();
				g_PendingEvidence.pop_back();

				if (CanSafelyPickupWeaponEvidence(Candidate))
				{
					WeaponToPickup = Candidate;
					g_LastEvidencePickupMs = NowMs;
					break;
				}
			}

			RemainingCount = g_PendingEvidence.size();
			if (g_PendingEvidence.empty())
				g_HasPendingEvidence.store(false, std::memory_order_release);
		}

		if (WeaponToPickup)
		{
			DX12::Log("[GetAllEvidence] collect weapon=%p (%s) state=%d remaining=%zu",
				(void*)WeaponToPickup, WeaponToPickup->GetName().c_str(),
				(int)WeaponToPickup->EvidenceComponent->GetEvidenceState(), RemainingCount);
			SafeCollectWeaponEvidence(WeaponToPickup);
			DX12::Log("[GetAllEvidence] collect done weapon=%p", (void*)WeaponToPickup);
			if (RemainingCount == 0)
				SafeLogEvidenceCount();
		}
		return;
	}

	// Client path: unlock movement/actions + cancel bagging montages every tick,
	// burst Server_Interact at 50ms intervals with automatic sequential fallback.
	if (GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar))
		SafeUnlockClientEvidenceControls(GVars.ReadyOrNotChar);

	std::vector<ClientInFlightEvidence> ToEnd;
	ABaseWeapon* NextWeapon = nullptr;
	UInteractableComponent* NextComp = nullptr;
	float NextMaxTime = 0.0f;
	size_t RemainingCount = 0;
	bool bBurstSend = false;
	bool bFinishedQueue = false;

	{
		std::lock_guard<std::mutex> Lock(g_PendingEvidenceMutex);
		UWorld* LiveWorld = UWorld::GetWorld();
		if (Utils::bIsLoading.load() || !LiveWorld ||
			!GVars.World || LiveWorld != GVars.World || LiveWorld != g_PendingEvidenceWorld ||
			!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
		{
			g_PendingEvidence.clear();
			g_PendingEvidenceWorld = nullptr;
			g_ActiveClientEvidence = nullptr;
			g_ActiveClientInteractComp = nullptr;
			g_ActiveClientEvidenceStartMs = 0;
			g_ClientInFlightEvidence.clear();
			g_ClientBurstRetries.clear();
			g_ClientEvidenceBurstMode = true;
			g_ClientLastBurstSendMs = 0;
			g_ClientBurstSentCount = 0;
			g_ClientBurstCollectedCount = 0;
			g_HasPendingEvidence.store(false, std::memory_order_release);
			return;
		}

		const uint64_t NowMs = GetTickCount64();

		if (g_ClientEvidenceBurstMode)
		{
			for (auto it = g_ClientInFlightEvidence.begin(); it != g_ClientInFlightEvidence.end(); )
			{
				if (SafeIsWeaponEvidenceCollected(it->Weapon))
				{
					++g_ClientBurstCollectedCount;
					DX12::Log("[GetAllEvidence][Client] collected weapon=%p (burst %d/%d)",
						(void*)it->Weapon, g_ClientBurstCollectedCount, g_ClientBurstSentCount);
					it = g_ClientInFlightEvidence.erase(it);
				}
				else if ((NowMs - it->StartMs) >= 2200)
				{
					ToEnd.push_back(*it);
					g_ClientBurstRetries.push_back(it->Weapon);
					it = g_ClientInFlightEvidence.erase(it);
				}
				else
				{
					++it;
				}
			}

			if (!g_PendingEvidence.empty() &&
				(g_ClientLastBurstSendMs == 0 || (NowMs - g_ClientLastBurstSendMs) >= 50))
			{
				while (!g_PendingEvidence.empty())
				{
					ABaseWeapon* Candidate = g_PendingEvidence.back();
					g_PendingEvidence.pop_back();

					if (!CanSafelyPickupWeaponEvidence(Candidate))
						continue;

					UInteractableComponent* Comp = SafeGetEvidenceInteractable(Candidate, &NextMaxTime);
					if (!Comp)
						continue;

					NextWeapon = Candidate;
					NextComp = Comp;
					g_ClientInFlightEvidence.push_back({ Candidate, Comp, NowMs });
					g_ClientLastBurstSendMs = NowMs;
					++g_ClientBurstSentCount;
					bBurstSend = true;
					break;
				}
				RemainingCount = g_PendingEvidence.size();
			}

			if (g_PendingEvidence.empty() && g_ClientInFlightEvidence.empty())
			{
				if (g_ClientBurstRetries.empty())
				{
					DX12::Log("[GetAllEvidence][Client] burst complete collected=%d/%d",
						g_ClientBurstCollectedCount, g_ClientBurstSentCount);
					g_ClientEvidenceBurstMode = true;
					g_ClientLastBurstSendMs = 0;
					g_ClientBurstSentCount = 0;
					g_ClientBurstCollectedCount = 0;
					g_HasPendingEvidence.store(false, std::memory_order_release);
					bFinishedQueue = true;
				}
				else
				{
					DX12::Log("[GetAllEvidence][Client] burst partial collected=%d/%d, retrying %zu sequentially",
						g_ClientBurstCollectedCount, g_ClientBurstSentCount, g_ClientBurstRetries.size());
					for (ABaseWeapon* Retry : g_ClientBurstRetries)
					{
						if (CanSafelyPickupWeaponEvidence(Retry))
							g_PendingEvidence.push_back(Retry);
					}
					g_ClientBurstRetries.clear();
					g_ClientEvidenceBurstMode = false;
					g_LastEvidencePickupMs = 0;
					if (g_PendingEvidence.empty())
					{
						g_ClientEvidenceBurstMode = true;
						g_HasPendingEvidence.store(false, std::memory_order_release);
						bFinishedQueue = true;
					}
				}
			}
		}
		else
		{
			if (g_ActiveClientEvidence != nullptr)
			{
				if (SafeIsWeaponEvidenceCollected(g_ActiveClientEvidence))
				{
					DX12::Log("[GetAllEvidence][Client] collected weapon=%p", (void*)g_ActiveClientEvidence);
					g_ActiveClientEvidence = nullptr;
					g_ActiveClientInteractComp = nullptr;
					g_ActiveClientEvidenceStartMs = 0;
					g_LastEvidencePickupMs = NowMs;
				}
				else if ((NowMs - g_ActiveClientEvidenceStartMs) >= 2200)
				{
					DX12::Log("[GetAllEvidence][Client] timeout weapon=%p", (void*)g_ActiveClientEvidence);
					ToEnd.push_back({ g_ActiveClientEvidence, g_ActiveClientInteractComp, g_ActiveClientEvidenceStartMs });
					g_ActiveClientEvidence = nullptr;
					g_ActiveClientInteractComp = nullptr;
					g_ActiveClientEvidenceStartMs = 0;
					g_LastEvidencePickupMs = NowMs;
				}
			}

			if (g_ActiveClientEvidence == nullptr && !g_PendingEvidence.empty())
			{
				while (!g_PendingEvidence.empty())
				{
					ABaseWeapon* Candidate = g_PendingEvidence.back();
					g_PendingEvidence.pop_back();

					if (!CanSafelyPickupWeaponEvidence(Candidate))
						continue;

					UInteractableComponent* Comp = SafeGetEvidenceInteractable(Candidate, &NextMaxTime);
					if (!Comp)
						continue;

					NextWeapon = Candidate;
					NextComp = Comp;
					g_ActiveClientEvidence = Candidate;
					g_ActiveClientInteractComp = Comp;
					g_ActiveClientEvidenceStartMs = NowMs;
					g_LastEvidencePickupMs = NowMs;
					break;
				}
				RemainingCount = g_PendingEvidence.size();
			}

			if (g_ActiveClientEvidence == nullptr && g_PendingEvidence.empty())
			{
				g_ClientEvidenceBurstMode = true;
				g_ClientBurstSentCount = 0;
				g_ClientBurstCollectedCount = 0;
				g_HasPendingEvidence.store(false, std::memory_order_release);
				bFinishedQueue = true;
			}
		}
	}

	for (const auto& Entry : ToEnd)
	{
		if (Entry.Weapon && Entry.Comp)
			SafeClientEndInteractEvidence(GVars.ReadyOrNotChar, Entry.Weapon, Entry.Comp);
	}

	if (NextWeapon && NextComp)
	{
		const bool bOk = SafeClientInteractEvidence(GVars.ReadyOrNotChar, NextWeapon, NextComp);
		DX12::Log("[GetAllEvidence][Client] Server_Interact ok=%d mode=%s weapon=%p (%s) comp=%p maxTime=%.2f remaining=%zu",
			(int)bOk, bBurstSend ? "burst" : "seq", (void*)NextWeapon, NextWeapon->GetName().c_str(), (void*)NextComp, NextMaxTime, RemainingCount);
		SafeUnlockClientEvidenceControls(GVars.ReadyOrNotChar);
		if (!bOk)
		{
			std::lock_guard<std::mutex> Lock(g_PendingEvidenceMutex);
			if (bBurstSend)
			{
				for (auto it = g_ClientInFlightEvidence.begin(); it != g_ClientInFlightEvidence.end(); ++it)
				{
					if (it->Weapon == NextWeapon)
					{
						g_ClientInFlightEvidence.erase(it);
						break;
					}
				}
				if (g_PendingEvidence.empty() && g_ClientInFlightEvidence.empty() && g_ClientBurstRetries.empty())
				{
					g_HasPendingEvidence.store(false, std::memory_order_release);
					bFinishedQueue = true;
				}
			}
			else if (g_ActiveClientEvidence == NextWeapon)
			{
				g_ActiveClientEvidence = nullptr;
				g_ActiveClientInteractComp = nullptr;
				g_ActiveClientEvidenceStartMs = 0;
				if (g_PendingEvidence.empty())
				{
					g_ClientEvidenceBurstMode = true;
					g_HasPendingEvidence.store(false, std::memory_order_release);
					bFinishedQueue = true;
				}
			}
		}
	}

	if (bFinishedQueue)
	{
		if (GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar))
			SafeUnlockClientEvidenceControls(GVars.ReadyOrNotChar);
		SafeLogEvidenceCount();
	}
}

void Cheats::ReportAllToTOC()
{
	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World || Utils::bIsLoading.load() ||
		!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar) ||
		!GVars.GameState || !GVars.GameState->VTable)
		return;

	AReadyOrNotCharacter* LocalChar = GVars.ReadyOrNotChar;
	std::vector<AActor*> Targets;
	int ReportableCount = 0;
	int CharCount = 0;

	auto TryAddTarget = [&](AActor* Actor)
	{
		bool bIsReportable = false;
		if (!CanReportActorToTOC(Actor, LocalChar, &bIsReportable))
			return;
		if (std::find(Targets.begin(), Targets.end(), Actor) != Targets.end())
			return;

		Targets.push_back(Actor);
		if (bIsReportable) ++ReportableCount;
		else ++CharCount;
	};

	TArray<AReportableActor*> Reportables = GVars.GameState->AllReportableActors;
	const int32 RepNum = Reportables.Num();
	if (RepNum > 0 && RepNum < 4096)
	{
		for (int32 i = 0; i < RepNum; ++i)
			TryAddTarget(Reportables[i]);
	}

	const std::vector<AActor*> Actors = Utils::GetActorsSnapshot();
	for (AActor* Actor : Actors)
		TryAddTarget(Actor);

	const int bHasAuth = (GVars.PlayerController && GVars.PlayerController->HasAuthority()) ? 1 : 0;
	{
		std::lock_guard<std::mutex> Lock(g_PendingReportMutex);
		g_PendingReports = std::move(Targets);
		g_PendingReportWorld = LiveWorld;
		g_LastReportToTOCMs = 0;
		g_HasPendingReports.store(!g_PendingReports.empty(), std::memory_order_release);
	}

	DX12::Log("[ReportAllToTOC] queued=%d (reportables=%d chars=%d) auth=%d",
		ReportableCount + CharCount, ReportableCount, CharCount, bHasAuth);
}

void Cheats::TickPendingReports()
{
	AActor* TargetToReport = nullptr;
	size_t RemainingCount = 0;
	{
		std::lock_guard<std::mutex> Lock(g_PendingReportMutex);
		UWorld* LiveWorld = UWorld::GetWorld();
		if (g_PendingReports.empty() || Utils::bIsLoading.load() || !LiveWorld ||
			!GVars.World || LiveWorld != GVars.World || LiveWorld != g_PendingReportWorld ||
			!GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
		{
			g_PendingReports.clear();
			g_PendingReportWorld = nullptr;
			g_HasPendingReports.store(false, std::memory_order_release);
			return;
		}

		const uint64_t NowMs = GetTickCount64();
		if (g_LastReportToTOCMs != 0 && (NowMs - g_LastReportToTOCMs) < 150)
			return;

		while (!g_PendingReports.empty())
		{
			AActor* Candidate = g_PendingReports.back();
			g_PendingReports.pop_back();

			if (CanReportActorToTOC(Candidate, GVars.ReadyOrNotChar))
			{
				TargetToReport = Candidate;
				g_LastReportToTOCMs = NowMs;
				break;
			}
		}

		RemainingCount = g_PendingReports.size();
		if (g_PendingReports.empty())
			g_HasPendingReports.store(false, std::memory_order_release);
	}

	if (TargetToReport)
	{
		DX12::Log("[ReportAllToTOC] report target=%p (%s) remaining=%zu",
			(void*)TargetToReport, TargetToReport->GetName().c_str(), RemainingCount);
		SafeReportActorToTOC(GVars.ReadyOrNotChar, TargetToReport);
		if (RemainingCount == 0)
			DX12::Log("[ReportAllToTOC] complete");
	}
}

void Cheats::ForceAllReady()
{
	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World || Utils::bIsLoading.load() ||
		!GVars.PlayerController || !Utils::IsValidActor(GVars.PlayerController) ||
		!GVars.PlayerController->HasAuthority() ||
		!GVars.GameState || !GVars.GameState->VTable)
		return;

	int AppliedCount = 0;
	int AlreadyReadyCount = 0;
	int SkippedCount = 0;

	TArray<APlayerState*>& Players = GVars.GameState->PlayerArray;
	const int32 PlayerCount = Players.Num();
	for (int32 i = 0; i < PlayerCount; ++i)
	{
		APlayerState* PS = Players[i];
		if (!PS || !Utils::IsValidActor(PS) || !PS->IsA(AReadyOrNotPlayerState::StaticClass()))
		{
			++SkippedCount;
			continue;
		}

		AReadyOrNotPlayerState* RonPS = static_cast<AReadyOrNotPlayerState*>(PS);
		if (RonPS->bReady)
		{
			++AlreadyReadyCount;
			continue;
		}

		APlayerController* PC = RonPS->GetPlayerController();
		if (PC && Utils::IsValidActor(PC) && PC->IsA(AReadyOrNotPlayerController::StaticClass()))
			static_cast<AReadyOrNotPlayerController*>(PC)->Server_SetReadyState(true);

		RonPS->bReady = true;
		++AppliedCount;
	}

	DX12::Log("[ForceAllReady] applied=%d alreadyReady=%d skipped=%d",
		AppliedCount, AlreadyReadyCount, SkippedCount);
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

	ImGui::SetWindowPos(ImVec2(10.0f * Engine::UIScale, 30.0f * Engine::UIScale));

	ImGui::TextColored(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), Localization::T("ACTIVE_FEATURES"));
	if (CVars.GodMode)
		ImGui::TextColored(Color, Localization::T("GODMODE"));
	if (CVars.AutoHeal)
		ImGui::TextColored(Color, Localization::T("AUTO_HEAL"));
	if (CVars.InstantTool)
		ImGui::TextColored(Color, Localization::T("INSTANT_TOOL"));
	if (CVars.InstantArrest)
		ImGui::TextColored(Color, Localization::T("INSTANT_ARREST"));
	if (CVars.ThirdPerson)
		ImGui::TextColored(Color, Localization::T("THIRD_PERSON"));
	if (CVars.SpinBot)
		ImGui::TextColored(Color, Localization::T("SPINBOT"));
	if (CVars.InfAmmo)
		ImGui::TextColored(Color, Localization::T("INF_AMMO"));
	if (CVars.Aimbot)
		ImGui::TextColored(Color, Localization::T("AIMBOT"));
	if (CVars.ESP)
		ImGui::TextColored(Color, Localization::T("ESP"));
	if (CVars.NetworkStabilizer)
		ImGui::TextColored(Color, Localization::T("NETWORK_STABILIZER"));
	if (CVars.SpeedEnabled)
		ImGui::TextColored(Color, Localization::T("SPEED_X_1F"), CVars.Speed);
	if (CVars.SilentAim)
		ImGui::TextColored(Color, Localization::T("SILENT_AIM"));
	if (CVars.Reticle)
		ImGui::TextColored(Color, Localization::T("CUSTOM_RETICLE"));
	if (CVars.TriggerBot)
		ImGui::TextColored(Color, Localization::T("TRIGGERBOT"));
	if (CVars.ForceOfficialScore)
		ImGui::TextColored(Color, Localization::T("FORCE_OFFICIAL_SCORE"));
	if (CVars.LobbyWeapons)
		ImGui::TextColored(Color, Localization::T("LOBBY_WEAPONS"));
	if (CVars.NonLethalBullets)
		ImGui::TextColored(Color, Localization::T("NON_LETHAL_BULLETS"));
	if (CVars.KindGun)
		ImGui::TextColored(Color, Localization::T("KIND_GUN"));

	CheatOptionsWindowSize = ImGui::GetWindowSize();

	ImGui::End();
}

void Cheats::ChangeFOV()
{
	if (!GVars.ReadyOrNotChar || !GVars.PlayerController) return;

	GVars.PlayerController->FOV(CVars.FOV);
	g_FovModified = true;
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
	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != GVars.World || Utils::bIsLoading.load())
		return;
	if (!GVars.GameState)
		return;

	const bool bAuth = (GVars.PlayerController && GVars.PlayerController->HasAuthority());
	int32 Unlocked = 0;
	bool bUsedTool = false;
	SafeUnlockDoorsRaw(GVars.GameState, GVars.ReadyOrNotChar, bAuth, &Unlocked, &bUsedTool);
	DX12::Log("[UnlockDoors] unlocked=%d viaTool=%d auth=%d", Unlocked, (int)bUsedTool, (int)bAuth);
}

void Cheats::ListPlayers()
{
	if (!GVars.GameState || !GVars.PlayerController) return;

	float Hue = fmodf((float)ImGui::GetTime() * 0.2f, 1.0f); // cycles every 5s
	ImVec4 Color = ImColor::HSV(Hue, 1.f, 1.f);

	ImGui::SetNextWindowBgAlpha(0.3f);

	ImGui::SetNextWindowPos(ImVec2(10.0f * Engine::UIScale, CheatOptionsWindowSize.y + 30.0f * Engine::UIScale));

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
				const bool bVal = Utils::GetPlayerCheats(Player).GodMode;
				Cheats::EnqueueGameThreadAction([Player, bVal]()
				{
					if (Utils::IsValidActor(Player))
						Player->bGodMode = bVal;
				});
			}
			ImGui::PopID();
			ImGui::SameLine();
			ImGui::PushID((ID + "InfAmmo").c_str());
			if (ImGui::Checkbox(Localization::T("INF_AMMO"), &Utils::GetPlayerCheats(Player).InfAmmo))
			{
				const bool bVal = Utils::GetPlayerCheats(Player).InfAmmo;
				Cheats::EnqueueGameThreadAction([Player, bVal]()
				{
					if (Utils::IsValidActor(Player) && Player->GetEquippedWeapon())
						Player->GetEquippedWeapon()->bInfiniteAmmo = bVal;
				});
			}
			ImGui::PopID();
			ImGui::PushID((ID + "Teleport").c_str());
			if (ImGui::Button(Localization::T("TELEPORT_TO_ME")))
			{
				Cheats::EnqueueGameThreadAction([Player]()
				{
					if (GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar) && Utils::IsValidActor(Player))
					{
						const FVector Loc = GVars.ReadyOrNotChar->K2_GetActorLocation();
						Player->Server_TeleportPlayerToLocation(Loc, Loc);
					}
				});
			}
			ImGui::PopID();
			ImGui::PushID((ID + "Speed").c_str());
			ImGui::SameLine();
			if (ImGui::Button(Localization::T("GIVE_SUPER_SPEED")))
			{
				Cheats::EnqueueGameThreadAction([Player]()
				{
					if (Utils::IsValidActor(Player))
						Player->Server_SetWalkSpeed(240.0f * 10, 1000);
				});
			}
			ImGui::PopID();
		}
	}
	ImGui::End();
}

void Cheats::SurrenderAll(ETeam Team)
{
	const std::vector<AActor*> Actors = Utils::GetActorsSnapshot();
	if (Actors.empty())
	{
		DX12::Log("[SurrenderAll] team=%d count=0", (int)Team);
		return;
	}

	int Count = 0;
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
			++Count;
		}
	}

	DX12::Log("[SurrenderAll] team=%d count=%d", (int)Team, Count);
}

namespace
{
	void SafeRestoreOfficialScorePod(const SavedOfficialScoreState* S, int* OutRestored)
	{
		if (OutRestored) *OutRestored = 0;
		if (!S) return;
		__try
		{
			int Restored = 0;
			if (S->bSavedMgr && S->Mgr && !IsBadReadPtr(S->Mgr, sizeof(void*)) && S->Mgr->VTable && Utils::IsValidActor(S->Mgr))
			{
				S->Mgr->bIsOfficialScoring = S->OrigOfficial;
				++Restored;
			}
			if (S->bSavedPC && S->PC && !IsBadReadPtr(S->PC, sizeof(void*)) && S->PC->VTable && Utils::IsValidActor(S->PC))
			{
				S->PC->bClientModded = S->OrigClientModded;
				++Restored;
			}
			if (S->bSavedProfile && S->Profile && !IsBadReadPtr(S->Profile, sizeof(void*)) && S->Profile->VTable)
			{
				S->Profile->bIsModded = S->OrigProfileModded;
				++Restored;
			}
			if (OutRestored) *OutRestored = Restored;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	void RestoreOfficialScoreOnGameThread()
	{
		if (!g_OfficialScoreApplied &&
			!g_SavedOfficialScore.bSavedMgr &&
			!g_SavedOfficialScore.bSavedPC &&
			!g_SavedOfficialScore.bSavedProfile)
			return;

		UWorld* LiveWorld = UWorld::GetWorld();
		if (LiveWorld && LiveWorld == g_OfficialScoreBackupWorld)
		{
			int Restored = 0;
			SafeRestoreOfficialScorePod(&g_SavedOfficialScore, &Restored);
			if (Restored > 0)
				DX12::Log("[UnloadRestore][OfficialScore] restored=%d", Restored);
		}
		g_SavedOfficialScore = SavedOfficialScoreState{};
		g_OfficialScoreBackupWorld = nullptr;
		g_OfficialScoreApplied = false;
	}
}

void Cheats::UpdateOfficialScore()
{
	if (!CVars.ForceOfficialScore)
	{
		if (g_OfficialScoreApplied)
			RestoreOfficialScoreOnGameThread();
		return;
	}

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

	if (g_OfficialScoreBackupWorld != World)
	{
		g_SavedOfficialScore = SavedOfficialScoreState{};
		g_OfficialScoreBackupWorld = World;
	}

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
			if (!g_SavedOfficialScore.bSavedMgr)
			{
				g_SavedOfficialScore.Mgr = CachedManager;
				g_SavedOfficialScore.bSavedMgr = true;
				g_SavedOfficialScore.OrigOfficial = bCurrent;
			}
			CachedManager->bIsOfficialScoring = true;
			LastKnownOfficialState = true;
			g_OfficialScoreApplied = true;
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
				if (!g_SavedOfficialScore.bSavedPC)
				{
					g_SavedOfficialScore.PC = RonPC;
					g_SavedOfficialScore.bSavedPC = true;
					g_SavedOfficialScore.OrigClientModded = RonPC->bClientModded;
				}
				RonPC->bClientModded = false;
				g_OfficialScoreApplied = true;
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
			if (!g_SavedOfficialScore.bSavedProfile)
			{
				g_SavedOfficialScore.Profile = Profile;
				g_SavedOfficialScore.bSavedProfile = true;
				g_SavedOfficialScore.OrigProfileModded = Profile->bIsModded;
			}
			Profile->bIsModded = false;
			g_OfficialScoreApplied = true;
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
			g_OfficialScoreApplied = true;
			printf("[OfficialScore] Cleared ModdedLevelDataAssets\n");
		}
	}
}

namespace
{
	bool SafeDisableForceLowReadyVolume(AActor* Actor, bool* OutChanged = nullptr, bool* OutOrigInside = nullptr, bool* OutOrigAiming = nullptr)
	{
		if (OutChanged) *OutChanged = false;
		if (OutOrigInside) *OutOrigInside = false;
		if (OutOrigAiming) *OutOrigAiming = false;
		if (!Actor || !IsValidInfoActor(Actor)) return false;
		__try
		{
			if (Actor->IsA(AForceLowReadyVolume::StaticClass()))
			{
				AForceLowReadyVolume* Vol = static_cast<AForceLowReadyVolume*>(Actor);
				if (OutOrigInside) *OutOrigInside = Vol->bForceLowReadyWhileInside;
				if (OutOrigAiming) *OutOrigAiming = Vol->bForceLowReadyWhileAimingAt;
				if (Vol->bForceLowReadyWhileInside || Vol->bForceLowReadyWhileAimingAt)
				{
					Vol->bForceLowReadyWhileInside = false;
					Vol->bForceLowReadyWhileAimingAt = false;
					if (OutChanged) *OutChanged = true;
				}
				return true;
			}
			return false;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] DisableForceLowReadyVolume exception 0x%08X (actor=%p)", GetExceptionCode(), (void*)Actor);
			return false;
		}
	}

	void SafeUnlockAndResetLobbyChar(
		AReadyOrNotCharacter* LocalChar,
		bool bWorldChanged,
		bool bDisableEquipChanged,
		int DisableEquipBefore,
		int VolumeChangedCount,
		int VolumeCount,
		ABaseMagazineWeapon** OutGun = nullptr,
		bool* OutSavedSafe = nullptr,
		bool* OutOrigHasSafe = nullptr,
		EFireMode* OutOrigFireMode = nullptr)
	{
		if (OutGun) *OutGun = nullptr;
		if (OutSavedSafe) *OutSavedSafe = false;
		if (OutOrigHasSafe) *OutOrigHasSafe = false;
		if (OutOrigFireMode) *OutOrigFireMode = EFireMode::FM_Single;
		if (!LocalChar || !Utils::IsValidActor(LocalChar)) return;
		__try
		{
			const int ActionsLockBefore = (int)LocalChar->bActionsLocked;
			const int AimLockBefore = (int)LocalChar->bAimLocked;
			const int ItemSelLockBefore = (int)LocalChar->bItemSelectionLocked;
			const int AttachLockBefore = (int)LocalChar->bWeaponAttachmentsLocked;
			const int CantedLockBefore = (int)LocalChar->bCantedSightLocked;
			const int LowDownBefore = (int)LocalChar->bLowReadyPointDown;
			const int LowUpBefore = (int)LocalChar->bLowReadyPointUp;

			bool bLockChanged = false;
			if (LocalChar->bActionsLocked) { LocalChar->bActionsLocked = false; bLockChanged = true; }
			if (LocalChar->bAimLocked) { LocalChar->bAimLocked = false; bLockChanged = true; }
			if (LocalChar->bItemSelectionLocked) { LocalChar->bItemSelectionLocked = false; bLockChanged = true; }
			if (LocalChar->bWeaponAttachmentsLocked) { LocalChar->bWeaponAttachmentsLocked = false; bLockChanged = true; }
			if (LocalChar->bCantedSightLocked) { LocalChar->bCantedSightLocked = false; bLockChanged = true; }

			int ForceLRBefore = 0;
			int Pad2118Before = 0;
			bool bForceLRChanged = false;
			bool bSentServerLowReady = false;
			if (LocalChar->IsA(APlayerCharacter::StaticClass()))
			{
				APlayerCharacter* PlayerChar = static_cast<APlayerCharacter*>(LocalChar);
				ForceLRBefore = (int)PlayerChar->bForceLowReady;
				Pad2118Before = (int)PlayerChar->Pad_2117[1];

				if (PlayerChar->Pad_2117[1] != 0)
				{
					PlayerChar->Pad_2117[1] = 0; // Offset 0x2118: lobby/volume forced low-ready flag
					bForceLRChanged = true;
				}
				if (PlayerChar->bForceLowReady)
				{
					PlayerChar->bForceLowReady = false;
					bForceLRChanged = true;
				}
				if (!PlayerChar->bUserLowReady)
				{
					if (PlayerChar->bLowReadyPointDown) { PlayerChar->bLowReadyPointDown = false; bForceLRChanged = true; }
					if (PlayerChar->bLowReadyPointUp) { PlayerChar->bLowReadyPointUp = false; bForceLRChanged = true; }

					if (bWorldChanged)
					{
						PlayerChar->Server_SetLowReady(false, false, false);
						bSentServerLowReady = true;
					}
				}
			}

			ABaseMagazineWeapon* Gun = LocalChar->GetEquippedWeapon();
			int FireModeBefore = -1;
			bool bFireModeChanged = false;
			if (Gun && !IsBadReadPtr(Gun, sizeof(void*)) && Gun->VTable)
			{
				if (OutGun) *OutGun = Gun;
				const bool OrigHasSafe = Gun->bHasSafeMode;
				const EFireMode OrigMode = Gun->CurrentFireMode;
				FireModeBefore = (int)OrigMode;
				if (OrigMode == EFireMode::FM_Safe)
				{
					if (Gun->FiremodeBeforeSafe != EFireMode::FM_Safe)
						Gun->CurrentFireMode = Gun->FiremodeBeforeSafe;
					else if (Gun->DefaultFireMode != EFireMode::FM_Safe)
						Gun->CurrentFireMode = Gun->DefaultFireMode;
					else
						Gun->CurrentFireMode = EFireMode::FM_Single;
					bFireModeChanged = true;
				}
				if (Gun->bHasSafeMode)
				{
					Gun->bHasSafeMode = false;
					bFireModeChanged = true;
				}
				if (bFireModeChanged)
				{
					if (OutSavedSafe) *OutSavedSafe = true;
					if (OutOrigHasSafe) *OutOrigHasSafe = OrigHasSafe;
					if (OutOrigFireMode) *OutOrigFireMode = OrigMode;
				}
			}

			if (bWorldChanged || bDisableEquipChanged || bLockChanged || bForceLRChanged || bFireModeChanged || VolumeChangedCount > 0)
			{
				DX12::Log("[LobbyWeapons] gun=%p fireMode=%d->%d locks(act=%d aim=%d item=%d att=%d cant=%d) lr(force=%d pad2118=%d down=%d up=%d rpc=%d) disableEquip=%d vols=%d/%d",
					(void*)Gun, FireModeBefore,
					(Gun && !IsBadReadPtr(Gun, sizeof(void*))) ? (int)Gun->CurrentFireMode : -1,
					ActionsLockBefore, AimLockBefore, ItemSelLockBefore, AttachLockBefore, CantedLockBefore,
					ForceLRBefore, Pad2118Before, LowDownBefore, LowUpBefore, (int)bSentServerLowReady,
					DisableEquipBefore, VolumeChangedCount, VolumeCount);
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] UnlockAndResetLobbyChar exception 0x%08X", GetExceptionCode());
		}
	}

	void SafeTickLobbyWeaponsOnGameThread(bool bWorldChanged)
	{
		UWorld* LiveWorld = UWorld::GetWorld();
		if (!LiveWorld || LiveWorld != GVars.World || Utils::bIsLoading.load())
			return;

		{
			std::lock_guard<std::mutex> Lock(g_LobbyBackupMutex);
			if (g_LobbyBackupWorld != LiveWorld)
			{
				g_SavedLowReadyVolumes.clear();
				g_SavedDisableEquip = SavedDisableEquipState{};
				g_LobbyBackupWorld = LiveWorld;
			}
		}

		int VolumeCount = 0;
		int VolumeChangedCount = 0;
		const std::vector<AActor*> Actors = Utils::GetActorsSnapshot();
		for (AActor* Actor : Actors)
		{
			bool bVolChanged = false;
			bool bOrigInside = false;
			bool bOrigAiming = false;
			if (SafeDisableForceLowReadyVolume(Actor, &bVolChanged, &bOrigInside, &bOrigAiming))
			{
				++VolumeCount;
				if (bVolChanged)
				{
					++VolumeChangedCount;
					std::lock_guard<std::mutex> Lock(g_LobbyBackupMutex);
					auto* Vol = static_cast<AForceLowReadyVolume*>(Actor);
					if (g_SavedLowReadyVolumes.find(Vol) == g_SavedLowReadyVolumes.end())
						g_SavedLowReadyVolumes.emplace(Vol, SavedLowReadyVolumeState{ bOrigInside, bOrigAiming });
				}
			}
		}

		bool bDisableEquipChanged = false;
		int DisableEquipBefore = -1;
		if (GVars.GameState && !IsBadReadPtr(GVars.GameState, sizeof(void*)) && GVars.GameState->VTable)
		{
			DisableEquipBefore = (int)GVars.GameState->bDisableEquipment;
			if (GVars.GameState->bDisableEquipment)
			{
				std::lock_guard<std::mutex> Lock(g_LobbyBackupMutex);
				if (!g_SavedDisableEquip.bSaved)
				{
					g_SavedDisableEquip.GameState = GVars.GameState;
					g_SavedDisableEquip.bSaved = true;
					g_SavedDisableEquip.bOrig = true;
				}
				GVars.GameState->bDisableEquipment = false;
				bDisableEquipChanged = true;
			}
		}

		ABaseMagazineWeapon* Gun = nullptr;
		bool bSavedSafe = false;
		bool bOrigHasSafe = false;
		EFireMode OrigFireMode = EFireMode::FM_Single;
		SafeUnlockAndResetLobbyChar(
			GVars.ReadyOrNotChar, bWorldChanged, bDisableEquipChanged, DisableEquipBefore,
			VolumeChangedCount, VolumeCount, &Gun, &bSavedSafe, &bOrigHasSafe, &OrigFireMode);
		if (bSavedSafe && Gun)
		{
			std::lock_guard<std::mutex> Lock(g_WeaponModBackupMutex);
			if (g_WeaponModBackupWorld != LiveWorld)
			{
				g_SavedWeaponMods.clear();
				g_SavedCharRecoil.clear();
				g_WeaponModBackupWorld = LiveWorld;
			}
			auto& S = g_SavedWeaponMods[Gun];
			if (!S.bSavedSafeMode)
			{
				S.bSavedSafeMode = true;
				S.OrigHasSafeMode = bOrigHasSafe;
				S.OrigFireMode = OrigFireMode;
			}
		}
		g_LobbyWeaponsApplied = true;
	}

	bool SafeReadAndPatchNonLethalWeapon(
		AReadyOrNotCharacter* LocalChar,
		ABaseMagazineWeapon** OutGun,
		SavedNonLethalWeaponState* OutOrig)
	{
		if (OutGun) *OutGun = nullptr;
		if (!LocalChar || !Utils::IsValidActor(LocalChar)) return false;
		__try
		{
			ABaseMagazineWeapon* Gun = LocalChar->GetEquippedWeapon();
			if (!Gun || IsBadReadPtr(Gun, sizeof(void*)) || !Gun->VTable) return false;

			if (OutOrig)
			{
				OutOrig->DismembermentDamage = Gun->CurrentAmmoType.DismembermentDamage;
				OutOrig->ArteryHitChance = Gun->CurrentAmmoType.ArteryHitChance;
			}
			if (OutGun) *OutGun = Gun;

			Gun->CurrentAmmoType.DismembermentDamage = 0.0f;
			Gun->CurrentAmmoType.ArteryHitChance = 0.0f;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] ReadAndPatchNonLethalWeapon exception 0x%08X", GetExceptionCode());
			return false;
		}
	}

	void SafeRestoreNonLethalWeapon(ABaseMagazineWeapon* Gun, const SavedNonLethalWeaponState* Orig)
	{
		if (!Gun || !Orig || !Utils::IsValidActor(Gun)) return;
		__try
		{
			Gun->CurrentAmmoType.DismembermentDamage = Orig->DismembermentDamage;
			Gun->CurrentAmmoType.ArteryHitChance = Orig->ArteryHitChance;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] RestoreNonLethalWeapon exception 0x%08X (gun=%p)", GetExceptionCode(), (void*)Gun);
		}
	}

	void SafeStripKindGunHealthBuffer(
		AReadyOrNotCharacter* Char,
		float OrigMaxResource,
		float OrigMaxResourceLimit)
	{
		if (!Char || !Utils::IsValidActor(Char)) return;
		__try
		{
			UCharacterHealthComponent* Health = Char->CharacterHealth;
			if (!Health || IsBadReadPtr(Health, sizeof(void*)) || !Health->VTable)
				return;
			if (Health->MaxResource >= kKindGunHealthBuffer * 0.5f)
			{
				const float TargetMax = (OrigMaxResource > 0.0f) ? OrigMaxResource : (Health->MaxResource - kKindGunHealthBuffer);
				const float TargetLimit = (OrigMaxResourceLimit > 0.0f) ? OrigMaxResourceLimit : TargetMax;
				Health->MaxResource = TargetMax;
				Health->MaxResourceLimit = TargetLimit;
				float NewRes = Health->Resource - kKindGunHealthBuffer;
				if (NewRes < 1.0f) NewRes = 1.0f;
				if (TargetMax > 0.0f && NewRes > TargetMax) NewRes = TargetMax;
				Health->Resource = NewRes;
			}
			Health->bEnableIncapacitation = 1;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] StripKindGunHealthBuffer exception 0x%08X (char=%p)", GetExceptionCode(), (void*)Char);
		}
	}

	bool SafeReadAndPatchNonLethalNPC(
		AActor* Actor,
		AReadyOrNotCharacter* LocalChar,
		bool bKindGun,
		bool bHasSavedOrigGodMode,
		bool SavedOrigGodMode,
		AReadyOrNotCharacter** OutChar,
		uint8* OutEnableIncap,
		bool* OutHasHealth,
		bool* OutGodMode,
		bool* OutAppliedBuffer,
		float* OutOrigMaxResource,
		float* OutOrigMaxResourceLimit,
		FName* OutBonesBuf,
		int32 MaxBones,
		int32* OutBoneCount)
	{
		if (OutChar) *OutChar = nullptr;
		if (OutEnableIncap) *OutEnableIncap = 0;
		if (OutHasHealth) *OutHasHealth = false;
		if (OutGodMode) *OutGodMode = false;
		if (OutAppliedBuffer) *OutAppliedBuffer = false;
		if (OutOrigMaxResource) *OutOrigMaxResource = 0.0f;
		if (OutOrigMaxResourceLimit) *OutOrigMaxResourceLimit = 0.0f;
		if (OutBoneCount) *OutBoneCount = 0;
		if (!Actor || Actor == LocalChar || !Utils::IsValidActor(Actor)) return false;
		__try
		{
			if (!Actor->IsA(ASuspectCharacter::StaticClass()) && !Actor->IsA(ACivilianCharacter::StaticClass()))
				return false;

			AReadyOrNotCharacter* Char = static_cast<AReadyOrNotCharacter*>(Actor);
			UCharacterHealthComponent* Health = Char->CharacterHealth;
			const bool bValidHealth = (Health && !IsBadReadPtr(Health, sizeof(void*)) && Health->VTable);
			if (bValidHealth && Health->HealthStatus == EPlayerHealthStatus::HS_Dead)
				return false;

			if (OutChar) *OutChar = Char;
			if (OutGodMode) *OutGodMode = Char->bGodMode;
			if (OutHasHealth) *OutHasHealth = bValidHealth;
			if (bValidHealth && OutEnableIncap) *OutEnableIncap = Health->bEnableIncapacitation;

			const int32 NumBones = Char->HeadBones.Num();
			if (OutBonesBuf && OutBoneCount && NumBones > 0)
			{
				const int32 CopyCount = (NumBones < MaxBones) ? NumBones : MaxBones;
				for (int32 i = 0; i < CopyCount; ++i)
					OutBonesBuf[i] = Char->HeadBones[i];
				*OutBoneCount = CopyCount;
			}

			if (bKindGun)
			{
				if (bValidHealth && Health->HealthStatus != EPlayerHealthStatus::HS_Incapacitated)
				{
					Health->bEnableIncapacitation = 0;
					if (Health->MaxResource < kKindGunHealthBuffer * 0.5f)
					{
						if (OutOrigMaxResource) *OutOrigMaxResource = Health->MaxResource;
						if (OutOrigMaxResourceLimit) *OutOrigMaxResourceLimit = Health->MaxResourceLimit;
						const float NewMax = Health->MaxResource + kKindGunHealthBuffer;
						if (Health->MaxResourceLimit < NewMax)
							Health->MaxResourceLimit = NewMax;
						Health->MaxResource = NewMax;
						Health->Resource += kKindGunHealthBuffer;
						if (OutAppliedBuffer) *OutAppliedBuffer = true;
					}
				}
				const bool bShouldProtect =
					Char->IsArrestedOrSurrendered() ||
					Char->IsSurrendered() ||
					(bValidHealth && Health->HealthStatus == EPlayerHealthStatus::HS_Incapacitated);
				if (bShouldProtect)
				{
					Char->bGodMode = true;
				}
				else if (bHasSavedOrigGodMode)
				{
					Char->bGodMode = SavedOrigGodMode;
				}
			}
			else
			{
				if (bValidHealth)
				{
					if (Health->MaxResource >= kKindGunHealthBuffer * 0.5f)
					{
						const float TargetMax = Health->MaxResource - kKindGunHealthBuffer;
						Health->MaxResource = TargetMax;
						if (Health->MaxResourceLimit >= kKindGunHealthBuffer * 0.5f)
							Health->MaxResourceLimit -= kKindGunHealthBuffer;
						float NewRes = Health->Resource - kKindGunHealthBuffer;
						if (NewRes < 1.0f) NewRes = 1.0f;
						if (TargetMax > 0.0f && NewRes > TargetMax) NewRes = TargetMax;
						Health->Resource = NewRes;
					}
					Health->bEnableIncapacitation = 1;
					if (Health->HealthStatus == EPlayerHealthStatus::HS_Incapacitated)
						Char->bGodMode = true;
				}
			}

			if (Char->HeadBones.Num() > 0)
				Char->HeadBones.Clear();

			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] ReadAndPatchNonLethalNPC exception 0x%08X (actor=%p)", GetExceptionCode(), (void*)Actor);
			return false;
		}
	}

	void SafeRestoreNonLethalNPC(
		AReadyOrNotCharacter* Char,
		uint8 OrigEnableIncap,
		bool bHasHealth,
		bool OrigGodMode,
		bool bAppliedHealthBuffer,
		float OrigMaxResource,
		float OrigMaxResourceLimit,
		const FName* Bones,
		int32 BoneCount)
	{
		if (!Char || !Utils::IsValidActor(Char)) return;
		__try
		{
			Char->bGodMode = OrigGodMode;

			if (bHasHealth)
			{
				UCharacterHealthComponent* Health = Char->CharacterHealth;
				if (Health && !IsBadReadPtr(Health, sizeof(void*)) && Health->VTable)
				{
					if (bAppliedHealthBuffer && Health->MaxResource >= kKindGunHealthBuffer * 0.5f)
					{
						Health->MaxResource = OrigMaxResource;
						Health->MaxResourceLimit = OrigMaxResourceLimit;
						float NewRes = Health->Resource - kKindGunHealthBuffer;
						if (NewRes < 1.0f) NewRes = 1.0f;
						if (OrigMaxResource > 0.0f && NewRes > OrigMaxResource) NewRes = OrigMaxResource;
						Health->Resource = NewRes;
					}
					Health->bEnableIncapacitation = OrigEnableIncap;
				}
			}

			if (Bones && BoneCount > 0 && Char->HeadBones.Num() == 0)
			{
				for (int32 i = 0; i < BoneCount; ++i)
					Char->HeadBones.Add(Bones[i]);
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] RestoreNonLethalNPC exception 0x%08X (char=%p)", GetExceptionCode(), (void*)Char);
		}
	}

	std::mutex g_KindGunDmgMutex;
	UClass* g_CachedKindGunDmgClass = nullptr;
	bool g_KindGunDmgScanned = false;

	bool InspectStunDamageClassPod(
		UObject* Obj,
		UClass* ClassMeta,
		UClass* StunBaseClass,
		UClass** OutClass,
		uint8* OutStunType,
		bool* OutAutoApply,
		bool* OutNonLethal,
		bool* OutCauseHpDmg,
		float* OutLtlAmount)
	{
		if (OutClass) *OutClass = nullptr;
		if (!Obj || !ClassMeta || !StunBaseClass)
			return false;
		__try
		{
			if (IsBadReadPtr(Obj, sizeof(UClass)))
				return false;
			if (!Obj->VTable || !Obj->Class)
				return false;
			if (!Obj->IsA(ClassMeta))
				return false;

			UClass* Cls = static_cast<UClass*>(Obj);
			if (Cls == StunBaseClass)
				return false;

			bool bDerivesFromStun = false;
			UStruct* Cur = Cls->SuperStruct;
			int Depth = 0;
			while (Cur && Depth < 32)
			{
				if (IsBadReadPtr(Cur, sizeof(UStruct)))
					return false;
				if (Cur == StunBaseClass)
				{
					bDerivesFromStun = true;
					break;
				}
				Cur = Cur->SuperStruct;
				++Depth;
			}
			if (!bDerivesFromStun)
				return false;

			UObject* Cdo = Cls->ClassDefaultObject;
			if (!Cdo || IsBadReadPtr(Cdo, sizeof(UStunDamage)))
				return false;
			if (!Cdo->VTable || !Cdo->Class)
				return false;

			auto* StunCdo = static_cast<UStunDamage*>(Cdo);
			if (OutClass) *OutClass = Cls;
			if (OutStunType) *OutStunType = static_cast<uint8>(StunCdo->StunType);
			if (OutAutoApply) *OutAutoApply = StunCdo->bAutoApplyStunDamage;
			if (OutNonLethal) *OutNonLethal = StunCdo->bNonLethal;
			if (OutCauseHpDmg) *OutCauseHpDmg = StunCdo->bCauseHealthDamage;
			if (OutLtlAmount) *OutLtlAmount = StunCdo->LessThanLethalAmount;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	float ComputeKindGunHealthDamagePod(AReadyOrNotCharacter* Target)
	{
		// Even with causeHp=0 stun classes (e.g. TaserDamage_C), Server_ApplyPointDamage still subtracts BaseDamage from server HP.
		// Keep BaseDamage minimal (1.0f, or 0.01f near incapacitation threshold) so the Blueprint stun triggers without killing.
		if (!Target)
			return 1.0f;
		__try
		{
			if (IsBadReadPtr(Target, sizeof(void*)) || !Target->VTable)
				return 1.0f;

			const float CurHp = Target->GetCurrentHealth();
			float MaxHp = 0.0f;
			float IncapMult = 0.0f;
			if (Target->CharacterHealth && !IsBadReadPtr(Target->CharacterHealth, sizeof(void*)))
			{
				MaxHp = Target->CharacterHealth->MaxResource;
				IncapMult = Target->CharacterHealth->IncapacitationHealthMultiplier;
			}
			const float Threshold = (IncapMult > 1.0f && MaxHp > 0.0f) ? (MaxHp / IncapMult) : 15.0f;
			const float SafeFloor = (Threshold > 6.0f) ? (Threshold + 10.0f) : 20.0f;
			if (CurHp <= SafeFloor + 2.0f)
				return 0.01f;
			return 1.0f;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return 1.0f;
		}
	}
}

void ResetKindGunClientDamageCache()
{
	std::lock_guard<std::mutex> Lock(g_KindGunDmgMutex);
	g_CachedKindGunDmgClass = nullptr;
	g_KindGunDmgScanned = false;
}

TSubclassOf<UDamageType> Cheats::ResolveKindGunClientDamage(AReadyOrNotCharacter* Target, float* OutDamage)
{
	UClass* SelectedClass = nullptr;

	{
		std::lock_guard<std::mutex> Lock(g_KindGunDmgMutex);
		if (!g_KindGunDmgScanned)
		{
			g_KindGunDmgScanned = true;

			UClass* ClassMeta = UClass::StaticClass();
			UClass* StunBase = UStunDamage::StaticClass();
			TUObjectArray* Objects = UObject::GObjects.GetTypedPtr();

			struct StunCandidate
			{
				UClass* Cls = nullptr;
				std::string Name;
				int Score = -10000;
				uint8 StunType = 0;
				bool bAutoApply = false;
				bool bNonLethal = false;
				bool bCauseHpDmg = true;
				float LtlAmount = 0.0f;
			};

			std::vector<StunCandidate> Candidates;
			if (ClassMeta && StunBase && Objects)
			{
				const int32 Total = Objects->Num();
				for (int32 i = 0; i < Total; ++i)
				{
					UObject* Obj = Objects->GetByIndex(i);
					if (!Obj)
						continue;

					UClass* Cls = nullptr;
					uint8 StunType = 0;
					bool bAutoApply = false;
					bool bNonLethal = false;
					bool bCauseHp = true;
					float LtlAmount = 0.0f;

					if (!InspectStunDamageClassPod(Obj, ClassMeta, StunBase, &Cls, &StunType, &bAutoApply, &bNonLethal, &bCauseHp, &LtlAmount))
						continue;

					if (!Cls)
						continue;

					std::string Name = Cls->GetName();
					const bool bIsBp = (Name.size() >= 2 && Name.compare(Name.size() - 2, 2, "_C") == 0);

					// Skip completely unconfigured classes unless nothing better exists
					int Score = 0;
					if (StunType == 0 && !bAutoApply && LtlAmount <= 0.0f)
						Score -= 300;
					if (bIsBp)
						Score += 200;
					if (!bCauseHp && bNonLethal)
						Score += 500;
					else if (!bCauseHp)
						Score += 250;
					else if (bNonLethal)
						Score += 120;

					switch (StunType)
					{
					case 5: Score += 300; break; // ST_Beanbag
					case 1: Score += 280; break; // ST_Tased
					case 3: Score += 260; break; // ST_Flash
					case 4: Score += 250; break; // ST_Stung
					case 6: Score += 200; break; // ST_Pepperball
					case 7: Score += 180; break; // ST_Rubberball
					default: break;
					}

					if (bAutoApply) Score += 100;
					if (LtlAmount > 0.0f) Score += 80;

					Candidates.push_back({ Cls, std::move(Name), Score, StunType, bAutoApply, bNonLethal, bCauseHp, LtlAmount });
				}
			}

			std::sort(Candidates.begin(), Candidates.end(), [](const StunCandidate& A, const StunCandidate& B)
			{
				return A.Score > B.Score;
			});

			const size_t LogCount = (Candidates.size() < 8) ? Candidates.size() : 8;
			for (size_t i = 0; i < LogCount; ++i)
			{
				const auto& C = Candidates[i];
				DX12::Log("[KindGun][Client] cand[%zu]=%s score=%d stun=%u auto=%d nl=%d hp=%d ltl=%.1f",
					i, C.Name.c_str(), C.Score, (unsigned)C.StunType, (int)C.bAutoApply, (int)C.bNonLethal, (int)C.bCauseHpDmg, C.LtlAmount);
			}

			if (!Candidates.empty())
			{
				g_CachedKindGunDmgClass = Candidates[0].Cls;
				DX12::Log("[KindGun][Client] selected dmgClass=%s stunType=%u auto=%d nonLethal=%d causeHp=%d ltl=%.1f",
					Candidates[0].Name.c_str(), (unsigned)Candidates[0].StunType,
					(int)Candidates[0].bAutoApply, (int)Candidates[0].bNonLethal,
					(int)Candidates[0].bCauseHpDmg, Candidates[0].LtlAmount);
			}
			else
			{
				g_CachedKindGunDmgClass = UFlashbangDamageType::StaticClass();
				if (!g_CachedKindGunDmgClass)
					g_CachedKindGunDmgClass = UBeanbagDamageType::StaticClass();
				DX12::Log("[KindGun][Client] fallback dmgClass=%s",
					g_CachedKindGunDmgClass ? g_CachedKindGunDmgClass->GetName().c_str() : "null");
			}
		}

		SelectedClass = g_CachedKindGunDmgClass;
	}

	if (OutDamage)
		*OutDamage = ComputeKindGunHealthDamagePod(Target);

	if (!SelectedClass)
		SelectedClass = UBeanbagDamageType::StaticClass();
	return TSubclassOf<UDamageType>(SelectedClass);
}

namespace
{
	void SafeRestoreLowReadyVolumePod(AForceLowReadyVolume* Vol, bool bInside, bool bAimingAt, bool* OutOk)
	{
		if (OutOk) *OutOk = false;
		if (!Vol) return;
		__try
		{
			if (!Utils::IsValidActor(Vol)) return;
			Vol->bForceLowReadyWhileInside = bInside;
			Vol->bForceLowReadyWhileAimingAt = bAimingAt;
			if (OutOk) *OutOk = true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	void SafeRestoreDisableEquipPod(AReadyOrNotGameState* GS, bool bOrig, bool* OutOk)
	{
		if (OutOk) *OutOk = false;
		if (!GS) return;
		__try
		{
			if (!Utils::IsValidActor(GS)) return;
			GS->bDisableEquipment = bOrig;
			if (OutOk) *OutOk = true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	void SafeRestoreWeaponSafeModePod(ABaseMagazineWeapon* Gun, bool bHasSafe, EFireMode OrigMode)
	{
		if (!Gun) return;
		__try
		{
			if (!Utils::IsValidActor(Gun)) return;
			Gun->bHasSafeMode = bHasSafe;
			Gun->CurrentFireMode = OrigMode;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	void RestoreLobbyWeaponsOnGameThread()
	{
		std::unordered_map<AForceLowReadyVolume*, SavedLowReadyVolumeState> VolsToRestore;
		SavedDisableEquipState DisableEquipCopy{};
		UWorld* BackupWorld = nullptr;
		{
			std::lock_guard<std::mutex> Lock(g_LobbyBackupMutex);
			BackupWorld = g_LobbyBackupWorld;
			VolsToRestore.swap(g_SavedLowReadyVolumes);
			DisableEquipCopy = g_SavedDisableEquip;
			g_SavedDisableEquip = SavedDisableEquipState{};
			g_LobbyBackupWorld = nullptr;
		}

		UWorld* LiveWorld = UWorld::GetWorld();
		int RestoredVols = 0;
		bool bRestoredGS = false;
		if (LiveWorld && LiveWorld == BackupWorld)
		{
			for (const auto& Pair : VolsToRestore)
			{
				bool bOk = false;
				SafeRestoreLowReadyVolumePod(Pair.first, Pair.second.bInside, Pair.second.bAimingAt, &bOk);
				if (bOk) ++RestoredVols;
			}
			if (DisableEquipCopy.bSaved && DisableEquipCopy.GameState)
				SafeRestoreDisableEquipPod(DisableEquipCopy.GameState, DisableEquipCopy.bOrig, &bRestoredGS);
		}

		int RestoredWeapons = 0;
		if (LiveWorld)
		{
			std::lock_guard<std::mutex> Lock(g_WeaponModBackupMutex);
			if (g_WeaponModBackupWorld == LiveWorld)
			{
				for (auto& Pair : g_SavedWeaponMods)
				{
					if (Pair.second.bSavedSafeMode)
					{
						SafeRestoreWeaponSafeModePod(Pair.first, Pair.second.OrigHasSafeMode, Pair.second.OrigFireMode);
						Pair.second.bSavedSafeMode = false;
						++RestoredWeapons;
					}
				}
			}
		}

		g_LobbyWeaponsApplied = false;
		if (RestoredVols > 0 || bRestoredGS || RestoredWeapons > 0)
			DX12::Log("[UnloadRestore][LobbyWeapons] vols=%d gameState=%d weapons=%d", RestoredVols, (int)bRestoredGS, RestoredWeapons);
	}

	void RestoreNonLethalBulletsOnGameThread()
	{
		UWorld* LiveWorld = UWorld::GetWorld();
		std::unordered_map<ABaseMagazineWeapon*, SavedNonLethalWeaponState> WeaponsToRestore;
		std::unordered_map<AReadyOrNotCharacter*, SavedNonLethalNpcState> NpcsToRestore;
		{
			std::lock_guard<std::mutex> Lock(g_NonLethalBackupMutex);
			if (!LiveWorld || g_NonLethalBackupWorld != LiveWorld)
			{
				g_SavedNonLethalWeapons.clear();
				g_SavedNonLethalNpcs.clear();
				g_NonLethalBackupWorld = nullptr;
				return;
			}
			WeaponsToRestore.swap(g_SavedNonLethalWeapons);
			NpcsToRestore.swap(g_SavedNonLethalNpcs);
			g_NonLethalBackupWorld = nullptr;
		}

		for (const auto& Pair : WeaponsToRestore)
			SafeRestoreNonLethalWeapon(Pair.first, &Pair.second);

		for (const auto& Pair : NpcsToRestore)
		{
			const SavedNonLethalNpcState& S = Pair.second;
			SafeRestoreNonLethalNPC(
				Pair.first,
				S.bEnableIncapacitation,
				S.bHasHealth,
				S.bGodMode,
				S.bAppliedHealthBuffer,
				S.OrigMaxResource,
				S.OrigMaxResourceLimit,
				S.HeadBones.empty() ? nullptr : S.HeadBones.data(),
				static_cast<int32>(S.HeadBones.size()));
		}

		if (!WeaponsToRestore.empty() || !NpcsToRestore.empty())
			DX12::Log("[UnloadRestore][NonLethal] weapons=%zu npcs=%zu", WeaponsToRestore.size(), NpcsToRestore.size());
	}
}

void Cheats::UpdateLobbyWeapons()
{
	if (Utils::bIsLoading.load()) return;

	if (!CVars.LobbyWeapons)
	{
		if (g_LobbyWeaponsApplied)
		{
			bool bExpected = false;
			if (g_LobbyWeaponsPending.compare_exchange_strong(bExpected, true, std::memory_order_acq_rel))
			{
				Cheats::EnqueueGameThreadAction([]()
				{
					g_LobbyWeaponsPending.store(false, std::memory_order_release);
					if (!CVars.LobbyWeapons)
						RestoreLobbyWeaponsOnGameThread();
				});
			}
		}
		return;
	}

	static UWorld* LastWorld = nullptr;
	static uint64_t LastEnqueueMs = 0;

	const uint64_t NowMs = GetTickCount64();
	const bool bWorldChanged = (GVars.World != LastWorld);
	if (!bWorldChanged && (NowMs - LastEnqueueMs) < 500)
		return;

	bool bExpected = false;
	if (!g_LobbyWeaponsPending.compare_exchange_strong(bExpected, true, std::memory_order_acq_rel))
		return;

	LastWorld = GVars.World;
	LastEnqueueMs = NowMs;
	Cheats::EnqueueGameThreadAction([bWorldChanged]()
	{
		g_LobbyWeaponsPending.store(false, std::memory_order_release);
		if (CVars.LobbyWeapons && !Utils::bIsLoading.load())
			SafeTickLobbyWeaponsOnGameThread(bWorldChanged);
	});
}

void Cheats::UpdateNonLethalBullets()
{
	if (Utils::bIsLoading.load()) return;

	static bool s_WasEnabled = false;
	static bool s_WasKindGun = false;
	static uint64_t LastEnqueueMs = 0;

	const bool bEnabled = CVars.NonLethalBullets || CVars.KindGun;
	const bool bKindGun = CVars.KindGun;
	const bool bToggled = (bEnabled != s_WasEnabled) || (bKindGun != s_WasKindGun);
	if (!bEnabled && !bToggled)
		return;

	const uint64_t NowMs = GetTickCount64();
	if (bEnabled && !bToggled && LastEnqueueMs != 0 && (NowMs - LastEnqueueMs) < 250)
		return;

	bool bExpected = false;
	if (!g_NonLethalPending.compare_exchange_strong(bExpected, true, std::memory_order_acq_rel))
		return;

	s_WasEnabled = bEnabled;
	s_WasKindGun = bKindGun;
	LastEnqueueMs = NowMs;
	Cheats::EnqueueGameThreadAction([bEnabled]()
	{
		g_NonLethalPending.store(false, std::memory_order_release);
		if (Utils::bIsLoading.load())
			return;
		UWorld* LiveWorld = UWorld::GetWorld();
		if (!LiveWorld || LiveWorld != GVars.World)
			return;

		if (bEnabled)
		{
			if (!(CVars.NonLethalBullets || CVars.KindGun))
				return;

			const bool bKindGunNow = CVars.KindGun;

			{
				std::lock_guard<std::mutex> Lock(g_NonLethalBackupMutex);
				if (g_NonLethalBackupWorld != LiveWorld)
				{
					g_SavedNonLethalWeapons.clear();
					g_SavedNonLethalNpcs.clear();
					g_NonLethalBackupWorld = LiveWorld;
				}
			}

			ABaseMagazineWeapon* Gun = nullptr;
			SavedNonLethalWeaponState OrigWeapon{};
			if (SafeReadAndPatchNonLethalWeapon(GVars.ReadyOrNotChar, &Gun, &OrigWeapon) && Gun)
			{
				std::lock_guard<std::mutex> Lock(g_NonLethalBackupMutex);
				g_SavedNonLethalWeapons.emplace(Gun, OrigWeapon);
			}

			// Local NPC health/buffer/headbone patching is only valid on the Host/authority.
			// On Clients, NPC health is server-authoritative; patching locally corrupts replicated HP readings.
			const bool bHasAuthority = (GVars.PlayerController && GVars.PlayerController->HasAuthority());
			if (!bHasAuthority)
				return;

			if (!bKindGunNow)
			{
				struct StripEntry
				{
					AReadyOrNotCharacter* Char = nullptr;
					float OrigMax = 0.0f;
					float OrigLimit = 0.0f;
				};
				std::vector<StripEntry> ToStrip;
				{
					std::lock_guard<std::mutex> Lock(g_NonLethalBackupMutex);
					for (auto& Pair : g_SavedNonLethalNpcs)
					{
						if (Pair.second.bAppliedHealthBuffer)
						{
							ToStrip.push_back({ Pair.first, Pair.second.OrigMaxResource, Pair.second.OrigMaxResourceLimit });
							Pair.second.bAppliedHealthBuffer = false;
						}
					}
				}
				for (const auto& Entry : ToStrip)
					SafeStripKindGunHealthBuffer(Entry.Char, Entry.OrigMax, Entry.OrigLimit);
			}

			const std::vector<AActor*> Actors = Utils::GetActorsSnapshot();
			for (AActor* Actor : Actors)
			{
				bool bHasSavedOrigGodMode = false;
				bool SavedOrigGodMode = false;
				{
					std::lock_guard<std::mutex> Lock(g_NonLethalBackupMutex);
					auto SavedIt = g_SavedNonLethalNpcs.find(static_cast<AReadyOrNotCharacter*>(Actor));
					if (SavedIt != g_SavedNonLethalNpcs.end())
					{
						bHasSavedOrigGodMode = true;
						SavedOrigGodMode = SavedIt->second.bGodMode;
					}
				}

				AReadyOrNotCharacter* Char = nullptr;
				uint8 OrigEnableIncap = 0;
				bool bHasHealth = false;
				bool bOrigGodMode = false;
				bool bAppliedBuffer = false;
				float OrigMaxResource = 0.0f;
				float OrigMaxResourceLimit = 0.0f;
				FName BonesBuf[16] = {};
				int32 BoneCount = 0;
				if (SafeReadAndPatchNonLethalNPC(
						Actor, GVars.ReadyOrNotChar, bKindGunNow,
						bHasSavedOrigGodMode, SavedOrigGodMode, &Char,
						&OrigEnableIncap, &bHasHealth, &bOrigGodMode,
						&bAppliedBuffer, &OrigMaxResource, &OrigMaxResourceLimit,
						BonesBuf, 16, &BoneCount) && Char)
				{
					std::lock_guard<std::mutex> Lock(g_NonLethalBackupMutex);
					auto It = g_SavedNonLethalNpcs.find(Char);
					if (It == g_SavedNonLethalNpcs.end())
					{
						SavedNonLethalNpcState State;
						State.bEnableIncapacitation = OrigEnableIncap;
						State.bHasHealth = bHasHealth;
						State.bGodMode = bOrigGodMode;
						State.bAppliedHealthBuffer = bAppliedBuffer;
						State.OrigMaxResource = OrigMaxResource;
						State.OrigMaxResourceLimit = OrigMaxResourceLimit;
						if (BoneCount > 0)
							State.HeadBones.assign(BonesBuf, BonesBuf + BoneCount);
						g_SavedNonLethalNpcs.emplace(Char, std::move(State));
					}
					else if (bAppliedBuffer && !It->second.bAppliedHealthBuffer)
					{
						It->second.bAppliedHealthBuffer = true;
						It->second.OrigMaxResource = OrigMaxResource;
						It->second.OrigMaxResourceLimit = OrigMaxResourceLimit;
					}
				}
			}
		}
		else
		{
			if (CVars.NonLethalBullets || CVars.KindGun)
				return;

			RestoreNonLethalBulletsOnGameThread();
		}
	});
}

namespace
{
	std::string TrimAndSanitizeCustomName(const std::string& Raw)
	{
		std::string Out;
		Out.reserve(Raw.size());
		for (char C : Raw)
		{
			if (C != '\r' && C != '\n')
				Out.push_back(C);
		}

		const size_t First = Out.find_first_not_of(" \t");
		if (First == std::string::npos)
			return std::string();
		const size_t Last = Out.find_last_not_of(" \t");
		Out = Out.substr(First, Last - First + 1);

		constexpr size_t MaxUtf16Chars = 30;
		std::wstring Wide = UtfN::StringToWString(Out);
		if (Wide.size() > MaxUtf16Chars)
		{
			size_t End = MaxUtf16Chars;
			if (End > 0 && Wide[End - 1] >= 0xD800 && Wide[End - 1] <= 0xDBFF)
				--End;
			Wide.resize(End);
		}
		Out = UtfN::WStringToString(Wide);

		constexpr size_t MaxBytes = 120;
		if (Out.size() > MaxBytes)
		{
			size_t End = MaxBytes;
			while (End > 0 && (static_cast<unsigned char>(Out[End]) & 0xC0) == 0x80)
				--End;
			Out.resize(End);
		}

		return Out;
	}

	bool SafeReadPlayerNameRaw(APlayerState* PS, wchar_t* OutBuf, size_t BufCount)
	{
		if (!PS || IsBadReadPtr(PS, sizeof(void*)) || !PS->VTable || !OutBuf || BufCount == 0)
			return false;

		OutBuf[0] = L'\0';
		__try
		{
			FString Name = PS->GetPlayerName();
			const wchar_t* Raw = Name.CStr();
			const int32 Num = Name.Num();
			if (Raw && Num > 0 && !IsBadReadPtr(Raw, sizeof(wchar_t)))
			{
				size_t CopyLen = static_cast<size_t>(Num);
				if (CopyLen > 0 && Raw[CopyLen - 1] == L'\0')
					--CopyLen;
				if (CopyLen >= BufCount)
					CopyLen = BufCount - 1;
				if (CopyLen > 0)
					wcsncpy_s(OutBuf, BufCount, Raw, CopyLen);
				OutBuf[CopyLen] = L'\0';
			}
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			OutBuf[0] = L'\0';
			DX12::Log("[SEH] SafeReadPlayerNameRaw exception 0x%08X (ps=%p)", GetExceptionCode(), (void*)PS);
			return false;
		}
	}

	bool SafeApplyPlayerNameRaw(UWorld* World, APlayerController* PC, APlayerState* PS, const wchar_t* WideName, int* OutHasAuth, int* OutHasGM, int* OutSkippedUnowned)
	{
		if (OutHasAuth)
			*OutHasAuth = 0;
		if (OutHasGM)
			*OutHasGM = 0;
		if (OutSkippedUnowned)
			*OutSkippedUnowned = 0;

		if (!World || IsBadReadPtr(World, sizeof(void*)) || !World->VTable ||
			!PC || IsBadReadPtr(PC, sizeof(void*)) || !PC->VTable ||
			!PS || IsBadReadPtr(PS, sizeof(void*)) || !PS->VTable ||
			!WideName || WideName[0] == L'\0')
			return false;

		__try
		{
			const bool bHasAuth = PC->HasAuthority();
			const bool bHasGM = (World->AuthorityGameMode &&
				!IsBadReadPtr(World->AuthorityGameMode, sizeof(void*)) &&
				World->AuthorityGameMode->VTable);
			if (OutHasAuth)
				*OutHasAuth = bHasAuth ? 1 : 0;
			if (OutHasGM)
				*OutHasGM = bHasGM ? 1 : 0;

			if (!bHasAuth && PS->Owner != PC)
			{
				if (OutSkippedUnowned)
					*OutSkippedUnowned = 1;
				return false;
			}

			if (bHasAuth && bHasGM)
			{
				World->AuthorityGameMode->ChangeName(PC, FString(WideName), true);
			}

			FString Current = PS->GetPlayerName();
			const bool bMatches = (Current.CStr() && wcscmp(Current.CStr(), WideName) == 0);
			if (!bMatches)
			{
				if (PS->IsA(AReadyOrNotPlayerState::StaticClass()))
				{
					static_cast<AReadyOrNotPlayerState*>(PS)->Server_SetPlayerName(
						UKismetStringLibrary::Conv_StringToName(WideName));
				}
				PC->ServerChangeName(FString(WideName));

				if (bHasAuth)
				{
					FString Recheck = PS->GetPlayerName();
					if (!Recheck.CStr() || wcscmp(Recheck.CStr(), WideName) != 0)
					{
						PC->SetName(FString(WideName));
					}
				}
			}

			PS->OnRep_PlayerName();

			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeApplyPlayerNameRaw exception 0x%08X (pc=%p ps=%p)", GetExceptionCode(), (void*)PC, (void*)PS);
			return false;
		}
	}

	int SafeRefreshVoipWidgetsRaw(APlayerState* PS, const wchar_t* WideName)
	{
		if (!PS || !WideName || WideName[0] == L'\0')
			return 0;

		int Updated = 0;
		__try
		{
			TUObjectArray* Objects = UObject::GObjects.GetTypedPtr();
			UClass* VoipClass = UVOIPTalkerEntryWidget::StaticClass();
			UClass* TextBlockClass = UTextBlock::StaticClass();
			UFunction* SetTextFunc = TextBlockClass ? TextBlockClass->GetFunction("TextBlock", "SetText") : nullptr;
			if (!Objects || !VoipClass || !SetTextFunc)
				return 0;

			struct TextBlockSetTextParams
			{
				FText InText;
			};

			const int32 Count = Objects->Num();
			TextBlockSetTextParams Parms{};
			Parms.InText = UKismetTextLibrary::Conv_StringToText(FString(WideName));
			for (int32 i = 0; i < Count; ++i)
			{
				UObject* Obj = Objects->GetByIndex(i);
				if (!Obj || IsBadReadPtr(Obj, sizeof(void*)) || !Obj->VTable || !Obj->Class)
					continue;
				if (!Obj->IsA(VoipClass))
					continue;

				UVOIPTalkerEntryWidget* Widget = static_cast<UVOIPTalkerEntryWidget*>(Obj);
				if (Widget->PlayerState != PS)
					continue;

				UTextBlock* NameBlock = Widget->PlayerName;
				if (!NameBlock || IsBadReadPtr(NameBlock, sizeof(void*)) || !NameBlock->VTable)
					continue;

				auto Flags = SetTextFunc->FunctionFlags;
				SetTextFunc->FunctionFlags |= 0x400;
				NameBlock->ProcessEvent(SetTextFunc, &Parms);
				SetTextFunc->FunctionFlags = Flags;
				++Updated;
			}
			return Updated;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeRefreshVoipWidgetsRaw exception 0x%08X (ps=%p)", GetExceptionCode(), (void*)PS);
			return Updated;
		}
	}
}

void Cheats::SyncCustomPlayerNameBuffer()
{
	const std::string Sanitized = TrimAndSanitizeCustomName(TextVars.CustomPlayerName);
	std::lock_guard<std::mutex> Lock(g_CustomNameStateMutex);
	g_ActiveCustomNameUtf8 = Sanitized;
}

bool Cheats::CopyCustomPlayerNameUtf8(char* OutBuf, size_t BufSize)
{
	if (!OutBuf || BufSize == 0)
		return false;

	OutBuf[0] = '\0';
	std::lock_guard<std::mutex> Lock(g_CustomNameStateMutex);
	if (g_ActiveCustomNameUtf8.empty())
		return false;

	const size_t CopyLen = (g_ActiveCustomNameUtf8.size() < BufSize - 1)
		? g_ActiveCustomNameUtf8.size()
		: (BufSize - 1);
	std::memcpy(OutBuf, g_ActiveCustomNameUtf8.data(), CopyLen);
	OutBuf[CopyLen] = '\0';
	return CopyLen > 0;
}

void Cheats::UpdateCustomPlayerName()
{
	if (Utils::bIsLoading.load())
		return;

	static bool s_WasEnabled = false;
	static uint64_t s_LastRevision = 0;
	static UWorld* s_LastWorld = nullptr;
	static uint64_t s_LastEnqueueMs = 0;

	const bool bEnabled = CVars.CustomPlayerName;
	const uint64_t Rev = g_CustomNameRevision.load(std::memory_order_acquire);
	const bool bToggled = (bEnabled != s_WasEnabled);
	const bool bRevChanged = (Rev != s_LastRevision);
	const bool bWorldChanged = (GVars.World != s_LastWorld);

	if (bToggled || bRevChanged)
		SyncCustomPlayerNameBuffer();

	if (!bEnabled && !bToggled && !bRevChanged && !bWorldChanged)
		return;

	const uint64_t NowMs = GetTickCount64();
	if (bEnabled && !bToggled && !bRevChanged && !bWorldChanged &&
		s_LastEnqueueMs != 0 && (NowMs - s_LastEnqueueMs) < 500)
		return;

	bool bExpected = false;
	if (!g_CustomPlayerNamePending.compare_exchange_strong(bExpected, true, std::memory_order_acq_rel))
		return;

	s_WasEnabled = bEnabled;
	s_LastRevision = Rev;
	s_LastWorld = GVars.World;
	s_LastEnqueueMs = NowMs;

	const bool bForceApply = (bToggled || bRevChanged || bWorldChanged);
	Cheats::EnqueueGameThreadAction([bForceApply]()
	{
		g_CustomPlayerNamePending.store(false, std::memory_order_release);

		if (Utils::bIsLoading.load())
			return;

		UWorld* LiveWorld = UWorld::GetWorld();
		if (!LiveWorld || LiveWorld != GVars.World)
			return;

		APlayerController* PC = GVars.PlayerController;
		if (!PC || !IsValidInfoActor(PC))
			return;

		APlayerState* PS = PC->PlayerState;
		if (!PS || !IsValidInfoActor(PS))
			return;

		wchar_t CurrentBuf[256] = {};
		if (!SafeReadPlayerNameRaw(PS, CurrentBuf, IM_ARRAYSIZE(CurrentBuf)))
			return;

		const std::string CurrentNameUtf8 = UtfN::WStringToString(std::wstring(CurrentBuf));
		const std::string SteamOrigName = Hooks::GetOriginalSteamPersonaName();
		const uint64_t TickMs = GetTickCount64();
		static APlayerState* s_LastVoipPS = nullptr;
		static std::string s_LastVoipName;

		std::string DesiredName;
		std::wstring WideDesired;
		bool bNameMatches = false;
		bool bNeedVoipRefresh = false;
		{
			std::lock_guard<std::mutex> Lock(g_CustomNameStateMutex);
			g_CurrentDisplayPlayerName = CurrentNameUtf8;

			if (g_OriginalPlayerName.empty())
			{
				if (!SteamOrigName.empty())
					g_OriginalPlayerName = SteamOrigName;
				else if (!CurrentNameUtf8.empty() && CurrentNameUtf8 != g_ActiveCustomNameUtf8)
					g_OriginalPlayerName = CurrentNameUtf8;
			}

			DesiredName = CVars.CustomPlayerName
				? g_ActiveCustomNameUtf8
				: g_OriginalPlayerName;

			if (DesiredName.empty())
				return;

			WideDesired = UtfN::StringToWString(DesiredName);
			if (WideDesired.empty())
				return;

			const bool bExactMatch = (CurrentNameUtf8 == DesiredName);
			const bool bCaseInsensitiveSameAttempt =
				(!bForceApply &&
				 PS == g_LastCustomNamePlayerState &&
				 DesiredName == g_LastAttemptedPlayerName &&
				 _wcsicmp(CurrentBuf, WideDesired.c_str()) == 0);
			bNameMatches = bExactMatch || bCaseInsensitiveSameAttempt;
			bNeedVoipRefresh = (bForceApply || PS != s_LastVoipPS || DesiredName != s_LastVoipName);

			if (bNameMatches)
			{
				g_CustomNameRetryCount = 0;
				g_LastCustomNamePlayerState = PS;
				g_LastAttemptedPlayerName = DesiredName;
				if (!bNeedVoipRefresh)
					return;
			}
			else
			{
				if (!bForceApply)
				{
					if (PS == g_LastCustomNamePlayerState && DesiredName == g_LastAttemptedPlayerName)
					{
						if (g_CustomNameRetryCount >= 6 || (TickMs - g_LastCustomNameAttemptMs) < 2000)
							return;
					}
					else
					{
						g_CustomNameRetryCount = 0;
					}
				}
				else
				{
					g_CustomNameRetryCount = 0;
				}

				g_LastCustomNamePlayerState = PS;
				g_LastAttemptedPlayerName = DesiredName;
				g_LastCustomNameAttemptMs = TickMs;
				++g_CustomNameRetryCount;
			}
		}

		if (bNameMatches)
		{
			const int VoipRefreshed = SafeRefreshVoipWidgetsRaw(PS, WideDesired.c_str());
			s_LastVoipPS = PS;
			s_LastVoipName = DesiredName;
			if (VoipRefreshed > 0)
			{
				DX12::Log("[CustomID] refreshed existing voipRefreshed=%d name='%s'",
					VoipRefreshed, DesiredName.c_str());
			}
			return;
		}

		int bHasAuth = 0;
		int bHasGM = 0;
		int bSkippedUnowned = 0;
		if (!SafeApplyPlayerNameRaw(LiveWorld, PC, PS, WideDesired.c_str(), &bHasAuth, &bHasGM, &bSkippedUnowned))
		{
			if (bSkippedUnowned)
			{
				std::lock_guard<std::mutex> Lock(g_CustomNameStateMutex);
				if (g_CustomNameRetryCount > 0)
					--g_CustomNameRetryCount;
			}
			return;
		}

		const int VoipRefreshed = SafeRefreshVoipWidgetsRaw(PS, WideDesired.c_str());
		s_LastVoipPS = PS;
		s_LastVoipName = DesiredName;
		g_CustomNameApplied = CVars.CustomPlayerName;

		wchar_t AfterBuf[256] = {};
		std::string AfterUtf8 = CurrentNameUtf8;
		if (SafeReadPlayerNameRaw(PS, AfterBuf, IM_ARRAYSIZE(AfterBuf)))
		{
			AfterUtf8 = UtfN::WStringToString(std::wstring(AfterBuf));
			std::lock_guard<std::mutex> Lock(g_CustomNameStateMutex);
			g_CurrentDisplayPlayerName = AfterUtf8;
		}

		DX12::Log("[CustomID] before='%s' target='%s' after='%s' auth=%d gm=%d voipRefreshed=%d",
			CurrentNameUtf8.c_str(), DesiredName.c_str(), AfterUtf8.c_str(), bHasAuth, bHasGM, VoipRefreshed);
	});
}

void Cheats::ApplyCustomPlayerNameNow()
{
	const std::string Sanitized = TrimAndSanitizeCustomName(TextVars.CustomPlayerName);
	if (Sanitized.empty())
		return;

	TextVars.CustomPlayerName = Sanitized;
	{
		std::lock_guard<std::mutex> Lock(g_CustomNameStateMutex);
		g_ActiveCustomNameUtf8 = Sanitized;
	}
	CVars.CustomPlayerName = true;
	g_CustomNameRevision.fetch_add(1, std::memory_order_acq_rel);
}

void Cheats::RestoreOriginalPlayerName()
{
	CVars.CustomPlayerName = false;
	g_CustomNameRevision.fetch_add(1, std::memory_order_acq_rel);
}

std::string Cheats::GetCachedPlayerName()
{
	std::lock_guard<std::mutex> Lock(g_CustomNameStateMutex);
	return g_CurrentDisplayPlayerName;
}

namespace
{
	int SafePatchAllArmourSlotsRaw(
		int32 TargetSlots,
		ASWATArmour** OutPtrs,
		int32* OutOrigSlots,
		int32 MaxOut,
		int32* OutCount)
	{
		if (OutCount) *OutCount = 0;
		int Modified = 0;
		int Found = 0;
		__try
		{
			TUObjectArray* Objects = UObject::GObjects.GetTypedPtr();
			UClass* ArmourClass = ASWATArmour::StaticClass();
			if (!Objects || !ArmourClass)
				return 0;

			const int32 Total = Objects->Num();
			for (int32 i = 0; i < Total; ++i)
			{
				UObject* Obj = Objects->GetByIndex(i);
				if (!Obj || IsBadReadPtr(Obj, sizeof(void*)) || !Obj->VTable || !Obj->Class)
					continue;
				if (!Obj->IsA(ArmourClass))
					continue;

				ASWATArmour* Armour = static_cast<ASWATArmour*>(Obj);
				const int32 CurSlots = Armour->TotalSlots;
				if (OutPtrs && OutOrigSlots && Found < MaxOut)
				{
					OutPtrs[Found] = Armour;
					OutOrigSlots[Found] = CurSlots;
					++Found;
				}

				if (CurSlots != TargetSlots)
				{
					Armour->TotalSlots = TargetSlots;
					++Modified;
				}
			}

			if (OutCount) *OutCount = Found;
			return Modified;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafePatchAllArmourSlotsRaw exception 0x%08X", GetExceptionCode());
			if (OutCount) *OutCount = Found;
			return Modified;
		}
	}

	int SafeRestoreArmourSlotsRaw(
		ASWATArmour* const* Ptrs,
		const int32* OrigSlots,
		int32 Count)
	{
		if (!Ptrs || !OrigSlots || Count <= 0)
			return 0;

		int Restored = 0;
		__try
		{
			TUObjectArray* Objects = UObject::GObjects.GetTypedPtr();
			UClass* ArmourClass = ASWATArmour::StaticClass();
			if (!Objects || !ArmourClass)
				return 0;

			const int32 Total = Objects->Num();
			for (int32 i = 0; i < Total; ++i)
			{
				UObject* Obj = Objects->GetByIndex(i);
				if (!Obj || IsBadReadPtr(Obj, sizeof(void*)) || !Obj->VTable || !Obj->Class)
					continue;
				if (!Obj->IsA(ArmourClass))
					continue;

				ASWATArmour* Armour = static_cast<ASWATArmour*>(Obj);
				for (int32 j = 0; j < Count; ++j)
				{
					if (Ptrs[j] == Armour)
					{
						Armour->TotalSlots = OrigSlots[j];
						++Restored;
						break;
					}
				}
			}

			return Restored;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeRestoreArmourSlotsRaw exception 0x%08X", GetExceptionCode());
			return Restored;
		}
	}
}

namespace
{
	void RestoreCustomArmourSlotsOnGameThread()
	{
		std::unordered_map<ASWATArmour*, int32> ToRestore;
		{
			std::lock_guard<std::mutex> Lock(g_ArmourSlotsBackupMutex);
			ToRestore.swap(g_SavedArmourSlots);
		}

		if (ToRestore.empty())
			return;

		std::vector<ASWATArmour*> Ptrs;
		std::vector<int32> OrigSlots;
		Ptrs.reserve(ToRestore.size());
		OrigSlots.reserve(ToRestore.size());
		for (const auto& Pair : ToRestore)
		{
			Ptrs.push_back(Pair.first);
			OrigSlots.push_back(Pair.second);
		}

		const int Restored = SafeRestoreArmourSlotsRaw(
			Ptrs.data(), OrigSlots.data(), static_cast<int32>(Ptrs.size()));
		DX12::Log("[UnloadRestore][ArmourSlots] restored=%d", Restored);
	}
}

void Cheats::UpdateCustomArmourSlots()
{
	if (Utils::bIsLoading.load())
		return;

	static bool s_WasEnabled = false;
	static int s_LastSlots = 25;
	static UWorld* s_LastWorld = nullptr;
	static uint64_t s_LastEnqueueMs = 0;

	const bool bEnabled = CVars.CustomArmourSlots;
	const int Slots = (CVars.ArmourSlots < 1) ? 1 : ((CVars.ArmourSlots > 50) ? 50 : CVars.ArmourSlots);
	const bool bToggled = (bEnabled != s_WasEnabled);
	const bool bSlotsChanged = (Slots != s_LastSlots);
	const bool bWorldChanged = (GVars.World != s_LastWorld);

	if (!bEnabled && !bToggled)
		return;

	const uint64_t NowMs = GetTickCount64();
	if (bEnabled && !bToggled && !bSlotsChanged && !bWorldChanged &&
		s_LastEnqueueMs != 0 && (NowMs - s_LastEnqueueMs) < 1000)
		return;

	bool bExpected = false;
	if (!g_ArmourSlotsPending.compare_exchange_strong(bExpected, true, std::memory_order_acq_rel))
		return;

	s_WasEnabled = bEnabled;
	s_LastSlots = Slots;
	s_LastWorld = GVars.World;
	s_LastEnqueueMs = NowMs;

	Cheats::EnqueueGameThreadAction([Slots]()
	{
		g_ArmourSlotsPending.store(false, std::memory_order_release);
		if (Utils::bIsLoading.load())
			return;

		UWorld* LiveWorld = UWorld::GetWorld();
		if (!LiveWorld || LiveWorld != GVars.World)
			return;

		if (CVars.CustomArmourSlots)
		{
			ASWATArmour* PtrsBuf[128] = {};
			int32 OrigBuf[128] = {};
			int32 FoundCount = 0;
			const int Modified = SafePatchAllArmourSlotsRaw(
				Slots, PtrsBuf, OrigBuf, 128, &FoundCount);

			if (FoundCount > 0)
			{
				std::lock_guard<std::mutex> Lock(g_ArmourSlotsBackupMutex);
				for (int32 i = 0; i < FoundCount; ++i)
					g_SavedArmourSlots.emplace(PtrsBuf[i], OrigBuf[i]);
			}

			if (Modified > 0)
			{
				DX12::Log("[ArmourSlots] applied slots=%d modified=%d total=%d",
					Slots, Modified, FoundCount);
			}
		}
		else
		{
			RestoreCustomArmourSlotsOnGameThread();
		}
	});
}

namespace
{
	bool SafeReadSuspectScoreStateRaw(ASuspectCharacter* Suspect, UScoringComponent** OutComp, bool* OutNeutralized)
	{
		if (OutComp) *OutComp = nullptr;
		if (OutNeutralized) *OutNeutralized = false;
		if (!Suspect || IsBadReadPtr(Suspect, sizeof(void*)) || !Suspect->VTable)
			return false;

		__try
		{
			if (!UKismetSystemLibrary::IsValid(Suspect))
				return false;

			UScoringComponent* Comp = Suspect->ScoringComponent;
			if (!Comp || IsBadReadPtr(Comp, sizeof(void*)) || !UKismetSystemLibrary::IsValid(Comp))
				return false;

			const bool bNeutralized = Suspect->IsDeadOrUnconscious() || Suspect->IsIncapacitated();
			if (OutComp) *OutComp = Comp;
			if (OutNeutralized) *OutNeutralized = bNeutralized;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeReadSuspectScoreStateRaw exception 0x%08X (target=%p)", GetExceptionCode(), (void*)Suspect);
			return false;
		}
	}

	bool SafeReadManagerEnabledMaskRaw(
		AScoringManager* Mgr,
		UScoringComponent* Comp,
		uint64_t* OutMask)
	{
		if (OutMask) *OutMask = 0;
		if (!Mgr || !Comp)
			return false;

		__try
		{
			const TArray<FScoreGroup>& Groups = Mgr->ObjectiveScoreGroups;
			const int32 GroupCount = Groups.Num();
			if (GroupCount <= 0 || GroupCount > 1024)
				return false;

			bool bFound = false;
			uint64_t Mask = 0;
			int32 TotalBonuses = 0;

			for (int32 g = 0; g < GroupCount; ++g)
			{
				const TArray<FScoreData>& Scores = Groups[g].Scores;
				const int32 ScoreCount = Scores.Num();
				if (ScoreCount <= 0 || ScoreCount > 4096) continue;

				for (int32 i = 0; i < ScoreCount; ++i)
				{
					const FScoreData& Data = Scores[i];
					if (Data.FromScoringComponent != Comp) continue;

					bFound = true;
					const TArray<FScoreBonus>& Bonuses = Data.Bonuses;
					const int32 BonusCount = Bonuses.Num();
					if (BonusCount > 0 && BonusCount <= 256)
					{
						for (int32 b = 0; b < BonusCount; ++b)
						{
							const FScoreBonus& Bonus = Bonuses[b];
							if (TotalBonuses < 64 && Bonus.bEnabled)
								Mask |= (1ULL << TotalBonuses);
							++TotalBonuses;
						}
					}
				}
			}

			if (OutMask) *OutMask = Mask;
			return bFound;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeReadManagerEnabledMaskRaw exception 0x%08X (comp=%p)", GetExceptionCode(), (void*)Comp);
			return false;
		}
	}

	bool SafeApplyFullKillScoreRaw(
		AScoringManager* Mgr,
		UScoringComponent* Comp,
		uint64_t SavedMask,
		bool bHasSavedMask,
		const FText* EmptyText,
		int32* OutBonuses,
		int32* OutEnabled,
		int32* OutGiven,
		int32* OutGivenScore,
		int32* OutEnabledScore,
		bool* OutRevokedPenalty)
	{
		if (OutBonuses) *OutBonuses = 0;
		if (OutEnabled) *OutEnabled = 0;
		if (OutGiven) *OutGiven = 0;
		if (OutGivenScore) *OutGivenScore = 0;
		if (OutEnabledScore) *OutEnabledScore = 0;
		if (OutRevokedPenalty) *OutRevokedPenalty = false;
		if (!Mgr || !Comp)
			return false;

		__try
		{
			TArray<FScoreGroup>& Groups = Mgr->ObjectiveScoreGroups;
			const int32 GroupCount = Groups.Num();
			if (GroupCount <= 0 || GroupCount > 1024)
				return false;

			// Compute current manager enabled score and collect candidate fallback masks.
			int32 MgrEnabledScore = 0;
			int32 MaxSingleScore = -1;
			int32 MaxSingleIdx = -1;
			int32 TotalBonuses = 0;
			int32 SumAllPositive = 0;
			bool bHasPenalty = false;
			bool bFound = false;

			for (int32 g = 0; g < GroupCount; ++g)
			{
				const TArray<FScoreData>& Scores = Groups[g].Scores;
				const int32 ScoreCount = Scores.Num();
				if (ScoreCount <= 0 || ScoreCount > 4096) continue;

				for (int32 i = 0; i < ScoreCount; ++i)
				{
					const FScoreData& Data = Scores[i];
					if (Data.FromScoringComponent != Comp) continue;
					bFound = true;

					const TArray<FScoreBonus>& Bonuses = Data.Bonuses;
					const int32 BonusCount = Bonuses.Num();
					if (BonusCount > 0 && BonusCount <= 256)
					{
						for (int32 b = 0; b < BonusCount; ++b)
						{
							const FScoreBonus& Bonus = Bonuses[b];
							if (Bonus.bEnabled)
								MgrEnabledScore += Bonus.Score;
							if (Bonus.Score > MaxSingleScore)
							{
								MaxSingleScore = Bonus.Score;
								MaxSingleIdx = TotalBonuses;
							}
							if (Bonus.Score > 0)
								SumAllPositive += Bonus.Score;
							++TotalBonuses;
						}
					}

					const TArray<FScorePenalty>& Penalties = Data.Penalties;
					const int32 PenaltyCount = Penalties.Num();
					if (PenaltyCount > 0 && PenaltyCount <= 256)
					{
						for (int32 p = 0; p < PenaltyCount; ++p)
						{
							if (Penalties[p].bGiven)
								bHasPenalty = true;
						}
					}
				}
			}

			if (!bFound)
				return false;

			// Determine target bEnabled mask.
			uint64_t TargetMask = 0;
			bool bUseTargetMask = false;

			if (bHasSavedMask && SavedMask != 0)
			{
				TargetMask = SavedMask;
				bUseTargetMask = true;
			}
			else
			{
				// Check component template mask first.
				uint64_t CompMask = 0;
				int32 CompEnabledScore = 0;
				const TArray<FScoreBonus>& CompBonuses = Comp->ScoringData.Bonuses;
				const int32 CompCount = CompBonuses.Num();
				if (CompCount > 0 && CompCount <= 64 && CompCount == TotalBonuses)
				{
					for (int32 b = 0; b < CompCount; ++b)
					{
						if (CompBonuses[b].bEnabled)
						{
							CompMask |= (1ULL << b);
							CompEnabledScore += CompBonuses[b].Score;
						}
					}
				}

				if (CompMask != 0 && CompEnabledScore > MgrEnabledScore)
				{
					TargetMask = CompMask;
					bUseTargetMask = true;
				}
				else if (MaxSingleIdx >= 0 && MaxSingleIdx < 64 && MaxSingleScore > MgrEnabledScore)
				{
					if (MaxSingleScore >= 35)
					{
						// Mutually exclusive 35pt vs 5pt case: enable only the highest-scoring bonus.
						TargetMask = (1ULL << MaxSingleIdx);
						bUseTargetMask = true;
					}
					else if (SumAllPositive <= 35)
					{
						// Additive sub-bonuses totaling <= 35: enable all positive bonuses.
						int32 Idx = 0;
						for (int32 g = 0; g < GroupCount; ++g)
						{
							const TArray<FScoreData>& Scores = Groups[g].Scores;
							const int32 ScoreCount = Scores.Num();
							if (ScoreCount <= 0 || ScoreCount > 4096) continue;
							for (int32 i = 0; i < ScoreCount; ++i)
							{
								const FScoreData& Data = Scores[i];
								if (Data.FromScoringComponent != Comp) continue;
								const TArray<FScoreBonus>& Bonuses = Data.Bonuses;
								const int32 BonusCount = Bonuses.Num();
								if (BonusCount > 0 && BonusCount <= 256)
								{
									for (int32 b = 0; b < BonusCount; ++b)
									{
										if (Idx < 64 && Bonuses[b].Score > 0)
											TargetMask |= (1ULL << Idx);
										++Idx;
									}
								}
							}
						}
						bUseTargetMask = (TargetMask != 0);
					}
				}
			}

			// Apply mask changes & check if we need to re-award.
			bool bChangedMask = false;
			bool bHasUngivenEnabled = false;
			int32 Idx = 0;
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
					if (BonusCount > 0 && BonusCount <= 256)
					{
						for (int32 b = 0; b < BonusCount; ++b)
						{
							FScoreBonus& Bonus = Bonuses[b];
							if (bUseTargetMask && Idx < 64)
							{
								const uint8 WantEnabled = (TargetMask & (1ULL << Idx)) ? 1 : 0;
								if (Bonus.bEnabled != WantEnabled)
								{
									Bonus.bEnabled = WantEnabled;
									bChangedMask = true;
								}
								if (!WantEnabled && Bonus.bGiven)
								{
									Bonus.bGiven = 0;
									bChangedMask = true;
								}
							}
							if (Bonus.bEnabled && !Bonus.bGiven)
								bHasUngivenEnabled = true;
							++Idx;
						}
					}
				}
			}

			if (!bChangedMask && !bHasUngivenEnabled && !bHasPenalty)
				return false;

			if ((bChangedMask || bHasUngivenEnabled) && EmptyText && EmptyText->TextData)
			{
				Mgr->GiveAllScores(Comp, true, false, *EmptyText, 0.0f, -1);
			}

			if (bHasPenalty)
			{
				Mgr->RevokeAllPenalties(Comp);
				if (OutRevokedPenalty) *OutRevokedPenalty = true;
			}

			// Finalize bonus/penalty flags and gather stats.
			int32 BonusTotal = 0;
			int32 EnabledTotal = 0;
			int32 GivenTotal = 0;
			int32 GivenScoreTotal = 0;
			int32 EnabledScoreTotal = 0;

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
					if (BonusCount > 0 && BonusCount <= 256)
					{
						for (int32 b = 0; b < BonusCount; ++b)
						{
							FScoreBonus& Bonus = Bonuses[b];
							++BonusTotal;
							if (Bonus.bEnabled)
							{
								++EnabledTotal;
								EnabledScoreTotal += Bonus.Score;
								if (!Bonus.bGiven)
									Bonus.bGiven = 1;
								++GivenTotal;
								GivenScoreTotal += Bonus.Score;
							}
							else if (Bonus.bGiven)
							{
								Bonus.bGiven = 0;
							}
						}
					}

					if (bHasPenalty)
					{
						TArray<FScorePenalty>& Penalties = Data.Penalties;
						const int32 PenaltyCount = Penalties.Num();
						if (PenaltyCount > 0 && PenaltyCount <= 256)
						{
							for (int32 p = 0; p < PenaltyCount; ++p)
							{
								if (Penalties[p].bGiven)
									Penalties[p].bGiven = 0;
							}
						}
					}
				}
			}

			if (OutBonuses) *OutBonuses = BonusTotal;
			if (OutEnabled) *OutEnabled = EnabledTotal;
			if (OutGiven) *OutGiven = GivenTotal;
			if (OutGivenScore) *OutGivenScore = GivenScoreTotal;
			if (OutEnabledScore) *OutEnabledScore = EnabledScoreTotal;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			DX12::Log("[SEH] SafeApplyFullKillScoreRaw exception 0x%08X (comp=%p)", GetExceptionCode(), (void*)Comp);
			return false;
		}
	}
}

void Cheats::UpdateFullScoreOnKill()
{
	if (!CVars.FullScoreOnKill || Utils::bIsLoading.load())
		return;

	static uint64_t s_LastEnqueueMs = 0;
	const uint64_t NowMs = GetTickCount64();
	if (s_LastEnqueueMs != 0 && (NowMs - s_LastEnqueueMs) < 500)
		return;

	bool bExpected = false;
	if (!g_FullScoreOnKillPending.compare_exchange_strong(bExpected, true, std::memory_order_acq_rel))
		return;

	s_LastEnqueueMs = NowMs;

	Cheats::EnqueueGameThreadAction([]()
	{
		g_FullScoreOnKillPending.store(false, std::memory_order_release);
		if (!CVars.FullScoreOnKill || Utils::bIsLoading.load())
			return;

		UWorld* LiveWorld = UWorld::GetWorld();
		if (!LiveWorld || LiveWorld != GVars.World || !GVars.Level || !GVars.Level->VTable)
			return;

		if (!GVars.PlayerController || !GVars.PlayerController->HasAuthority())
			return;

		AScoringManager* ScoringMgr = SafeFindScoringManager();
		if (!ScoringMgr)
			return;

		UClass* SuspectClass = ASuspectCharacter::StaticClass();
		if (!SuspectClass)
			return;

		const TArray<AActor*>& Actors = GVars.Level->Actors;
		const int32 ActorCount = Actors.Num();
		if (ActorCount <= 0 || ActorCount > 100000)
			return;

		FText EmptyText{};
		bool bEmptyTextReady = false;

		for (int32 i = 0; i < ActorCount; ++i)
		{
			AActor* Actor = Actors[i];
			if (!Actor || IsBadReadPtr(Actor, sizeof(void*)) || !Actor->VTable || !Actor->Class || IsBadReadPtr(Actor->Class, sizeof(void*)))
				continue;
			if (!Actor->IsA(SuspectClass))
				continue;

			ASuspectCharacter* Suspect = static_cast<ASuspectCharacter*>(Actor);
			UScoringComponent* Comp = nullptr;
			bool bNeutralized = false;
			if (!SafeReadSuspectScoreStateRaw(Suspect, &Comp, &bNeutralized) || !Comp)
				continue;

			if (!bNeutralized)
			{
				uint64_t LiveMask = 0;
				if (SafeReadManagerEnabledMaskRaw(ScoringMgr, Comp, &LiveMask) && LiveMask != 0)
				{
					std::lock_guard<std::mutex> Lock(g_FullScoreOnKillMutex);
					g_SavedSuspectScoreMasks[Comp] = LiveMask;
				}
				continue;
			}

			uint64_t SavedMask = 0;
			bool bHasSavedMask = false;
			{
				std::lock_guard<std::mutex> Lock(g_FullScoreOnKillMutex);
				auto It = g_SavedSuspectScoreMasks.find(Comp);
				if (It != g_SavedSuspectScoreMasks.end())
				{
					SavedMask = It->second;
					bHasSavedMask = true;
				}
			}

			if (!bEmptyTextReady)
			{
				EmptyText = SafeGetEmptyText();
				bEmptyTextReady = true;
			}

			int32 Bonuses = 0;
			int32 Enabled = 0;
			int32 Given = 0;
			int32 GivenScore = 0;
			int32 EnabledScore = 0;
			bool bRevokedPenalty = false;

			if (SafeApplyFullKillScoreRaw(
				ScoringMgr, Comp, SavedMask, bHasSavedMask, &EmptyText,
				&Bonuses, &Enabled, &Given, &GivenScore, &EnabledScore, &bRevokedPenalty))
			{
				DX12::Log("[FullScoreOnKill] target=%p bonuses=%d enabled=%d given=%d score=%d/%d revokedPenalties=%d",
					(void*)Suspect, Bonuses, Enabled, Given, GivenScore, EnabledScore, (int)bRevokedPenalty);
			}
		}
	});
}

namespace
{
	void SafeRestoreWeaponModPod(
		ABaseMagazineWeapon* Gun,
		const SavedWeaponModState* S,
		const EFireMode* FireModes,
		int32 FireModeCount,
		const FRotator* RecoilPat,
		int32 RecoilPatCount,
		bool* OutOk)
	{
		if (OutOk) *OutOk = false;
		if (!Gun || !S) return;
		__try
		{
			if (!Utils::IsValidActor(Gun)) return;

			if (S->bSavedInfAmmo)
				Gun->bInfiniteAmmo = S->OrigInfiniteAmmo;

			if (S->bSavedSafeMode)
			{
				Gun->bHasSafeMode = S->OrigHasSafeMode;
				Gun->CurrentFireMode = S->OrigFireMode;
			}

			if (S->bSavedPenetrate)
			{
				Gun->CurrentAmmoType.PenetrationDistance = S->OrigAmmoPenDist;
				Gun->CurrentAmmoType.PenetrationLevel = S->OrigAmmoPenLevel;
				Gun->PenetrationDistance = S->OrigWeaponPenDist;
			}

			if (S->bSavedAutoFire)
			{
				Gun->AvailableFireModes.Clear();
				if (FireModes && FireModeCount > 0)
				{
					for (int32 i = 0; i < FireModeCount; ++i)
						Gun->AvailableFireModes.Add(FireModes[i]);
				}
			}

			if (S->bSavedInstaKill)
			{
				Gun->CurrentAmmoType.DismembermentDamage = S->OrigAmmoDismemberment;
				Gun->CurrentAmmoType.Damage = S->OrigAmmoDamage;
				Gun->CurrentAmmoType.DurabilityDamage = S->OrigAmmoDurability;
			}

			if (S->bSavedFireRate)
				Gun->FireRate = S->OrigFireRate;

			if (S->bSavedSpread)
			{
				Gun->SpreadPattern = S->OrigSpreadPattern;
				Gun->PendingSpread = S->OrigPendingSpread;
				Gun->SpreadReturnRate = S->OrigSpreadReturnRate;
				Gun->FirstShotSpread = S->OrigFirstShotSpread;
				Gun->VelocitySpreadMultiplier = S->OrigVelocitySpreadMultiplier;
				Gun->VelocityRecoilMultiplier = S->OrigVelocityRecoilMultiplier_Spread;
				Gun->ADSSpreadMultiplier = S->OrigADSSpreadMultiplier;
				Gun->bIgnoreAmmoTypeSpread = S->OrigIgnoreAmmoTypeSpread;
			}

			if (S->bSavedRecoil)
			{
				Gun->RecoilMultiplierPitch = S->OrigRecoilMultiplierPitch;
				Gun->RecoilMultiplierYaw = S->OrigRecoilMultiplierYaw;
				Gun->FirstShotRecoil = S->OrigFirstShotRecoil;
				Gun->RecoilFireStrength = S->OrigRecoilFireStrength;
				Gun->RecoilFireStrengthFirst = S->OrigRecoilFireStrengthFirst;
				Gun->RecoilAngleStrength = S->OrigRecoilAngleStrength;
				Gun->RecoilRandomness = S->OrigRecoilRandomness;
				Gun->RecoilFireADSModifier = S->OrigRecoilFireADSModifier;
				Gun->RecoilAngleADSModifier = S->OrigRecoilAngleADSModifier;
				Gun->RecoilBuildupADSModifier = S->OrigRecoilBuildupADSModifier;
				Gun->RecoilHasBuildup = S->OrigRecoilHasBuildup;
				Gun->RecoilBuildupDampStrength = S->OrigRecoilBuildupDampStrength;
				Gun->Wobble = S->OrigWobble;
				Gun->FirstShotResetTime = S->OrigFirstShotResetTime;
				Gun->RecoilPattern.Clear();
				if (RecoilPat && RecoilPatCount > 0)
				{
					for (int32 i = 0; i < RecoilPatCount; ++i)
						Gun->RecoilPattern.Add(RecoilPat[i]);
				}
				Gun->RecoilPositionBuildup = S->OrigRecoilPositionBuildup;
				Gun->RecoilRotationBuildup = S->OrigRecoilRotationBuildup;
				Gun->VelocityRecoilMultiplier = S->OrigVelocityRecoilMultiplier;
				Gun->ADSRecoilMultiplier = S->OrigADSRecoilMultiplier;
				Gun->FireCameraShake = S->OrigFireCameraShake;
				Gun->FireCameraShakeInst = S->OrigFireCameraShakeInst;
				Gun->Reload_CameraShake = S->OrigReloadCameraShake;
				Gun->ReloadEmpty_CameraShake = S->OrigReloadEmptyCameraShake;
				Gun->ProcRecoil_Trans = S->OrigProcRecoilTrans;
				Gun->ProcRecoil_Rot = S->OrigProcRecoilRot;
				Gun->ProcRecoil_Trans_Buildup = S->OrigProcRecoilTransBuildup;
				Gun->ProcRecoil_Rot_Buildup = S->OrigProcRecoilRotBuildup;
				Gun->bCalculateProcRecoil = S->OrigCalculateProcRecoil;
				Gun->CurrentHighTimer = S->OrigCurrentHighTimer;
				Gun->FireHighTimer = S->OrigFireHighTimer;
				Gun->RecoilFireTime = S->OrigRecoilFireTime;
				Gun->RecoilReturnRate = S->OrigRecoilReturnRate;
				Gun->RecoilReturnInterpSpeed = S->OrigRecoilReturnInterpSpeed;
				Gun->RecoilReturnPercentage = S->OrigRecoilReturnPercentage;
				Gun->RecoilDampStrength = S->OrigRecoilDampStrength;
				Gun->bUseFireLoopAnims = S->OrigUseFireLoopAnims;
			}

			if (OutOk) *OutOk = true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	void SafeRestoreCharRecoilPod(APlayerCharacter* Char, const SavedCharRecoilState* S, bool* OutOk)
	{
		if (OutOk) *OutOk = false;
		if (!Char || !S) return;
		__try
		{
			if (!Utils::IsValidActor(Char)) return;
			Char->WeaponBobRot = S->WeaponBobRot;
			Char->WeaponBobTrans = S->WeaponBobTrans;
			Char->CameraBobRot = S->CameraBobRot;
			Char->CameraBobTrans = S->CameraBobTrans;
			Char->MeshspaceRecoilMovementMultiplier = S->MeshspaceRecoilMovementMultiplier;
			Char->RecoilSpeed = S->RecoilSpeed;
			if (OutOk) *OutOk = true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	void RestoreWeaponModsOnGameThread()
	{
		std::unordered_map<ABaseMagazineWeapon*, SavedWeaponModState> WeaponsToRestore;
		std::unordered_map<APlayerCharacter*, SavedCharRecoilState> CharsToRestore;
		UWorld* BackupWorld = nullptr;
		{
			std::lock_guard<std::mutex> Lock(g_WeaponModBackupMutex);
			BackupWorld = g_WeaponModBackupWorld;
			WeaponsToRestore.swap(g_SavedWeaponMods);
			CharsToRestore.swap(g_SavedCharRecoil);
			g_WeaponModBackupWorld = nullptr;
		}

		UWorld* LiveWorld = UWorld::GetWorld();
		if (!LiveWorld || LiveWorld != BackupWorld)
			return;

		int RestoredWeapons = 0;
		for (const auto& Pair : WeaponsToRestore)
		{
			bool bOk = false;
			const SavedWeaponModState& S = Pair.second;
			SafeRestoreWeaponModPod(
				Pair.first,
				&S,
				S.OrigAvailableFireModes.empty() ? nullptr : S.OrigAvailableFireModes.data(),
				static_cast<int32>(S.OrigAvailableFireModes.size()),
				S.OrigRecoilPattern.empty() ? nullptr : S.OrigRecoilPattern.data(),
				static_cast<int32>(S.OrigRecoilPattern.size()),
				&bOk);
			if (bOk) ++RestoredWeapons;
		}

		int RestoredChars = 0;
		for (const auto& Pair : CharsToRestore)
		{
			bool bOk = false;
			SafeRestoreCharRecoilPod(Pair.first, &Pair.second, &bOk);
			if (bOk) ++RestoredChars;
		}

		if (RestoredWeapons > 0 || RestoredChars > 0)
			DX12::Log("[UnloadRestore][WeaponMods] weapons=%d chars=%d", RestoredWeapons, RestoredChars);
	}

	void RestoreInFlightEvidenceLocksOnGameThread()
	{
		std::vector<ClientInFlightEvidence> ToEnd;
		{
			std::lock_guard<std::mutex> Lock(g_PendingEvidenceMutex);
			ToEnd = g_ClientInFlightEvidence;
			if (g_ActiveClientEvidence && g_ActiveClientInteractComp)
				ToEnd.push_back({ g_ActiveClientEvidence, g_ActiveClientInteractComp, g_ActiveClientEvidenceStartMs });
			g_ClientInFlightEvidence.clear();
			g_ActiveClientEvidence = nullptr;
			g_ActiveClientInteractComp = nullptr;
			g_ActiveClientEvidenceStartMs = 0;
		}

		UWorld* LiveWorld = UWorld::GetWorld();
		if (!LiveWorld || LiveWorld != GVars.World || !GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
			return;

		if (!ToEnd.empty())
		{
			for (const auto& Entry : ToEnd)
			{
				if (Entry.Weapon && Entry.Comp)
					SafeClientEndInteractEvidence(GVars.ReadyOrNotChar, Entry.Weapon, Entry.Comp);
			}
			SafeUnlockClientEvidenceControls(GVars.ReadyOrNotChar);
			DX12::Log("[UnloadRestore][Evidence] unlocked controls, ended=%zu", ToEnd.size());
		}
	}

	void RestoreThirdPersonOnGameThread()
	{
		if (!g_ThirdPersonActive)
			return;
		UWorld* LiveWorld = UWorld::GetWorld();
		if (LiveWorld && LiveWorld == GVars.World && GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar) && GVars.PlayerController)
		{
			static const FName FreeCamName = UKismetStringLibrary::Conv_StringToName(L"FreeCam");
			static const FName DefaultCamName = UKismetStringLibrary::Conv_StringToName(L"Default");
			SafeUpdateThirdPersonRaw(GVars.ReadyOrNotChar, GVars.PlayerController, false, CVars.ThirdPersonDistance, FreeCamName, DefaultCamName);
			DX12::Log("[UnloadRestore][ThirdPerson] restored");
		}
		g_ThirdPersonActive = false;
		g_SavedFreeCamParams = false;
		g_ThirdPersonSavedChar = nullptr;
	}

	void RestoreSpinBotOnGameThread()
	{
		if (!g_SpinBotFlagsSaved && !g_SpinBotMeshRotSaved)
			return;
		UWorld* LiveWorld = UWorld::GetWorld();
		if (LiveWorld && LiveWorld == GVars.World && GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar))
		{
			SafeUpdateSpinBotRaw(GVars.ReadyOrNotChar, GVars.PlayerController, false, CVars.SpinBotSpeed, GetTickCount64());
			DX12::Log("[UnloadRestore][SpinBot] restored");
		}
		g_SpinBotFlagsSaved = false;
		g_SpinBotMeshRotSaved = false;
		g_SpinBotSavedChar = nullptr;
	}

	void RestoreAutoHealOnGameThread()
	{
		if (!g_AutoHealUnlimitedApplied)
			return;
		UWorld* LiveWorld = UWorld::GetWorld();
		if (LiveWorld && LiveWorld == GVars.World && GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar))
		{
			const bool bAuth = (GVars.PlayerController && GVars.PlayerController->HasAuthority());
			int32 RpcCount = 0;
			uint8 Status = 0;
			float Hp = 0.0f;
			float MaxHp = 0.0f;
			int32 Unlim = 0;
			SafeAutoHealTickRaw(GVars.ReadyOrNotChar, false, bAuth, GetTickCount64(), 0, &RpcCount, &Status, &Hp, &MaxHp, &Unlim);
			DX12::Log("[UnloadRestore][AutoHeal] rpcs=%d", RpcCount);
		}
		g_AutoHealUnlimitedApplied = false;
		g_AutoHealSavedComp = nullptr;
	}

	void RestoreInfAmmoOnGameThread()
	{
		UWorld* LiveWorld = UWorld::GetWorld();
		if (!LiveWorld || LiveWorld != GVars.World || !GVars.ReadyOrNotChar || !Utils::IsValidActor(GVars.ReadyOrNotChar))
		{
			g_InfAmmoInventoryModified = false;
			return;
		}

		if (g_InfAmmoInventoryModified)
		{
			int32 Updated = 0;
			SafeSyncInventoryResourcesRaw(GVars.ReadyOrNotChar, false, &Updated);
			g_InfAmmoInventoryModified = false;
			if (Updated > 0)
				DX12::Log("[UnloadRestore][InfAmmo] restoredInventoryItems=%d", Updated);
		}

		if (GVars.PlayerController && GVars.PlayerController->HasAuthority())
		{
			ABaseMagazineWeapon* Gun = GVars.ReadyOrNotChar->GetEquippedWeapon();
			if (Gun && Utils::IsValidActor(Gun) && Gun->bInfiniteAmmo)
			{
				bool bHadSaved = false;
				{
					std::lock_guard<std::mutex> Lock(g_WeaponModBackupMutex);
					auto It = g_SavedWeaponMods.find(Gun);
					if (It != g_SavedWeaponMods.end() && It->second.bSavedInfAmmo)
						bHadSaved = true;
				}
				if (!bHadSaved)
					Gun->bInfiniteAmmo = false;
			}
		}
	}

	void RestoreSpeedOnGameThread()
	{
		if (!g_SpeedModified)
			return;
		UWorld* LiveWorld = UWorld::GetWorld();
		if (LiveWorld && LiveWorld == GVars.World && GVars.PlayerController &&
			GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar))
		{
			auto* PlayerChar = static_cast<APlayerCharacter*>(GVars.ReadyOrNotChar);
			if (GVars.PlayerController->HasAuthority())
				PlayerChar->Server_SetWalkSpeed(240.0f, 240.0f);
			else
				PlayerChar->Client_SetWalkSpeed(240.0f, 240.0f);
			DX12::Log("[UnloadRestore][Speed] restored 240.0");
		}
		g_SpeedModified = false;
	}

	void RestoreFovOnGameThread()
	{
		if (!g_FovModified)
			return;
		UWorld* LiveWorld = UWorld::GetWorld();
		if (LiveWorld && LiveWorld == GVars.World && GVars.PlayerController && Utils::IsValidActor(GVars.PlayerController))
		{
			GVars.PlayerController->FOV(0.0f);
			DX12::Log("[UnloadRestore][FOV] restored default (0.0)");
		}
		g_FovModified = false;
	}

	void RestoreCustomPlayerNameOnGameThread()
	{
		std::string OrigName;
		bool bShouldRestore = false;
		{
			std::lock_guard<std::mutex> Lock(g_CustomNameStateMutex);
			bShouldRestore = g_CustomNameApplied || CVars.CustomPlayerName;
			OrigName = g_OriginalPlayerName;
		}
		if (!bShouldRestore || OrigName.empty())
		{
			g_CustomNameApplied = false;
			return;
		}

		UWorld* LiveWorld = UWorld::GetWorld();
		if (!LiveWorld || LiveWorld != GVars.World || !GVars.PlayerController || !IsValidInfoActor(GVars.PlayerController))
		{
			g_CustomNameApplied = false;
			return;
		}

		APlayerState* PS = GVars.PlayerController->PlayerState;
		if (!PS || !IsValidInfoActor(PS))
		{
			g_CustomNameApplied = false;
			return;
		}

		const std::wstring WideOrig = UtfN::StringToWString(OrigName);
		if (!WideOrig.empty())
		{
			int bHasAuth = 0, bHasGM = 0, bSkipped = 0;
			if (SafeApplyPlayerNameRaw(LiveWorld, GVars.PlayerController, PS, WideOrig.c_str(), &bHasAuth, &bHasGM, &bSkipped))
			{
				const int Voip = SafeRefreshVoipWidgetsRaw(PS, WideOrig.c_str());
				DX12::Log("[UnloadRestore][CustomID] restored='%s' auth=%d voip=%d", OrigName.c_str(), bHasAuth, Voip);
			}
		}
		g_CustomNameApplied = false;
	}
}

void Cheats::RestoreAllGameChangesOnGameThread()
{
	DX12::Log("[UnloadRestore] start");

	// Temporarily mark feature toggles false so restore helpers never re-apply edits.
	CVars.BulletTime = false;
	CVars.ThirdPerson = false;
	CVars.SpinBot = false;
	CVars.AutoHeal = false;
	CVars.InfAmmo = false;
	CVars.AutoReload = false;
	CVars.SpeedEnabled = false;
	CVars.NonLethalBullets = false;
	CVars.KindGun = false;
	CVars.LobbyWeapons = false;
	CVars.ForceOfficialScore = false;
	CVars.CustomArmourSlots = false;
	CVars.FullScoreOnKill = false;
	CVars.ESP = false;
	CVars.Aimbot = false;
	CVars.SilentAim = false;
	CVars.TriggerBot = false;
	CVars.Reticle = false;
	CVars.InstantTool = false;
	CVars.InstantArrest = false;
	CVars.NetworkStabilizer = false;

	RestoreInFlightEvidenceLocksOnGameThread();
	Cheats::RestoreBulletTimeOnGameThread();
	RestoreThirdPersonOnGameThread();
	RestoreSpinBotOnGameThread();
	Cheats::RestoreGodModeOnGameThread();
	RestoreAutoHealOnGameThread();
	RestoreInfAmmoOnGameThread();
	RestoreSpeedOnGameThread();
	RestoreFovOnGameThread();
	RestoreNonLethalBulletsOnGameThread();
	RestoreWeaponModsOnGameThread();
	RestoreLobbyWeaponsOnGameThread();
	RestoreOfficialScoreOnGameThread();
	RestoreCustomPlayerNameOnGameThread();
	RestoreCustomArmourSlotsOnGameThread();
	Cheats::RestoreEspModifications();
	Cheats::RestoreNetworkStabilizerNow();
	Cheats::ShutdownEosP2P();
	Cheats::ClearPendingWorldQueues();

	DX12::Log("[UnloadRestore] complete");
}
