#include "pch.h"
#include "Hooks/DX12Backend.hpp"

struct BonePair { int Parent; int Child; };
BonePair SuspectSkeletonBones_1[] = {
    {50, 51}, // neck_1 -> Head
    {9, 50}, // spine_3 -> neck_1
    {8, 9}, // spine_2 -> spine_3
    {7, 8}, // spine_1 -> spine_2
    {10, 11}, // clavicle_LE -> upperarm_LE
    {11, 12}, // upperarm_LE -> lowerarm_LE
    {12, 15}, // lowerarm_LE -> hand_LE
    {62, 63}, // clavicle_RI -> upperarm_RI
    {63, 64}, // upperarm_RI -> lowerarm_RI
    {64, 67}, // lowerarm_RI -> hand_RI
    {103, 104}, // thigh_LE -> calf_LE
    {104, 107}, // calf_LE -> foot_LE
    {115, 116}, // thigh_RI -> calf_RI
    {116, 119}, // calf_RI -> foot_RI
};

BonePair SuspectSkeletonBones_2[] = {
    {44, 45}, // Neck -> Head
    {5, 44},  // Spine3 -> Neck
    {3, 5},   // Spine2 -> Spine3
    {2, 3},   // Spine1 -> Spine2
    {6, 7},   // Left clavicle -> UpperArm_LE
    {7, 8},   // UpperArm_LE -> LowerArm_LE
    {8, 11},  // LowerArm_LE -> Hand_LE
    {49, 50}, // Right clavicle -> UpperArm_RI
    {50, 51}, // UpperArm_RI -> LowerArm_RI
    {51, 54}, // LowerArm_RI -> Hand_RI
    {111, 112}, // Thigh_LE -> Calf_LE
    {112, 115}, // Calf_LE -> Foot_LE
    {99, 100},  // Thigh_RI -> Calf_RI
    {100, 103}  // Calf_RI -> Foot_RI
};

BonePair CivilianSkeletonBones_1[] = {
    {50, 51}, // Neck -> Head
    {9, 50},  // Spine3 -> Neck
    {7, 9},   // Spine2 -> Spine3
    {1, 7},   // Spine1 -> Spine2
    {10, 11}, // Left clavicle -> UpperArm_LE
    {11, 12}, // UpperArm_LE -> LowerArm_LE
    {12, 15}, // LowerArm_LE -> Hand_LE
    {62, 63}, // Right clavicle -> UpperArm_RI
    {63, 64}, // UpperArm_RI -> LowerArm_RI
    {64, 67}, // LowerArm_RI -> Hand_RI
    {103, 104}, // Thigh_LE -> Calf_LE
    {104, 107}, // Calf_LE -> Foot_LE
    {115, 116}, // Thigh_RI -> Calf_RI
    {116, 119}  // Calf_RI -> Foot_RI
};

BonePair CivilianSkeletonBones_2[] = {
    {44, 45}, // neck_1 -> Head
    {5, 44}, // spine_3 -> neck_1
    {4, 5}, // spine_2 -> spine_3
    {3, 4}, // spine_1 -> spine_2
    {6, 7}, // clavicle_LE -> upperarm_LE
    {7, 8}, // upperarm_LE -> lowerarm_LE
    {8, 11}, // lowerarm_LE -> hand_LE
    {49, 50}, // clavicle_RI -> upperarm_RI
    {50, 51}, // upperarm_RI -> lowerarm_RI
    {51, 54}, // lowerarm_RI -> hand_RI
    {111, 112}, // thigh_LE -> calf_LE
    {112, 115}, // calf_LE -> foot_LE
    {99, 100}, // thigh_RI -> calf_RI
    {100, 103}, // calf_RI -> foot_RI
};

namespace
{
	struct EspLine
	{
		ImVec2 A;
		ImVec2 B;
		ImU32 Color;
		float Thickness;
	};

	struct EspRect
	{
		ImVec2 Min;
		ImVec2 Max;
		ImU32 Color;
		float Thickness;
	};

	struct EspCircle
	{
		ImVec2 Center;
		float Radius;
		ImU32 Color;
		bool bFilled = true;
		float Thickness = 1.5f;
	};

	struct EspText
	{
		ImVec2 Pos;
		ImU32 Color;
		std::string Text;
		float FontScale = 1.0f;
		bool CenterY = false;
	};

	struct EspFrameSnapshot
	{
		std::vector<EspLine> Lines;
		std::vector<EspRect> Rects;
		std::vector<EspCircle> Circles;
		std::vector<EspText> Texts;
		uint64_t TimestampMs = 0;

		void Clear()
		{
			Lines.clear();
			Rects.clear();
			Circles.clear();
			Texts.clear();
			TimestampMs = 0;
		}
	};

	std::mutex g_EspSnapshotMutex;
	EspFrameSnapshot g_EspSnapshot;

	std::mutex g_AimbotSnapLineMutex;
	bool g_HasAimbotSnapLine = false;
	FVector g_AimbotSnapLineTarget{};

	struct SavedEspNpcState
	{
		bool bSavedMesh = false;
		EVisibilityBasedAnimTickOption OrigAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPose;
		uint8 OrigEnableUro = 0;
		bool bSavedActorTick = false;
		float OrigActorTickInterval = 0.0f;
		bool bSavedMoveTick = false;
		float OrigMoveTickInterval = 0.0f;
		bool bSavedMeshTick = false;
		float OrigMeshTickInterval = 0.0f;
	};

	std::mutex g_EspBackupMutex;
	UWorld* g_EspBackupWorld = nullptr;
	std::unordered_map<AReadyOrNotCharacter*, SavedEspNpcState> g_SavedEspNpcs;

	bool SafeRestoreEspNpcPod(AReadyOrNotCharacter* Char, const SavedEspNpcState* State)
	{
		if (!Char || !State)
			return false;
		__try
		{
			if (!Utils::IsValidActor(Char))
				return false;

			USkeletalMeshComponent* Mesh = Char->Mesh;
			if (Mesh && !IsBadReadPtr(Mesh, sizeof(void*)) && Mesh->VTable && UKismetSystemLibrary::IsValid(Mesh))
			{
				if (State->bSavedMesh)
				{
					Mesh->VisibilityBasedAnimTickOption = State->OrigAnimTickOption;
					Mesh->bEnableUpdateRateOptimizations = State->OrigEnableUro;
				}
				if (State->bSavedMeshTick)
					Mesh->SetComponentTickIntervalAndCooldown(State->OrigMeshTickInterval);
			}

			if (State->bSavedActorTick)
				Char->SetActorTickInterval(State->OrigActorTickInterval);

			if (State->bSavedMoveTick && Char->CharacterMovement &&
				!IsBadReadPtr(Char->CharacterMovement, sizeof(void*)) &&
				Char->CharacterMovement->VTable &&
				UKismetSystemLibrary::IsValid(Char->CharacterMovement))
			{
				Char->CharacterMovement->SetComponentTickIntervalAndCooldown(State->OrigMoveTickInterval);
			}
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	void BuildEspSnapshot(EspFrameSnapshot& Out)
	{
		Out.Clear();

		const bool bWantEsp = CVars.ESP;
		const bool bWantSilentArrow = (CVars.SilentAim && SilentAimSettings.DrawArrow);
		const bool bWantAimbotArrow = (CVars.Aimbot && AimbotSettings.DrawArrow);
		if ((!bWantEsp && !bWantSilentArrow && !bWantAimbotArrow) || Utils::bIsLoading) return;
		UWorld* World = GVars.World;
		APlayerController* PC = GVars.PlayerController;
		if (!World || !World->VTable || !PC || !GVars.Level || !GVars.GameState) return;

		int32 ViewportX = 0;
		int32 ViewportY = 0;
		PC->GetViewportSize(&ViewportX, &ViewportY);

		const float ScaleX = (ViewportX > 0 && GVars.ScreenSize.x > 0.0f) ? (GVars.ScreenSize.x / static_cast<float>(ViewportX)) : 1.0f;
		const float ScaleY = (ViewportY > 0 && GVars.ScreenSize.y > 0.0f) ? (GVars.ScreenSize.y / static_cast<float>(ViewportY)) : 1.0f;

		auto ProjectToImGui = [&](const FVector& WorldPos, ImVec2& OutScreen, bool bRequireInBounds) -> bool
		{
			FVector2D Screen;
			if (!PC->ProjectWorldLocationToScreen(WorldPos, &Screen, true))
				return false;

			if (bRequireInBounds)
			{
				if (Screen.X == 0.0 && Screen.Y == 0.0)
					return false;
				if (ViewportX > 0 && ViewportY > 0 && (Screen.X < 0.0 || Screen.Y < 0.0 || Screen.X > ViewportX || Screen.Y > ViewportY))
					return false;
			}

			OutScreen = ImVec2(static_cast<float>(Screen.X) * ScaleX, static_cast<float>(Screen.Y) * ScaleY);
			return true;
		};

		if (bWantEsp)
		{
			const bool bHasPov = (GVars.POV != nullptr);
			const FVector PovLoc = bHasPov ? GVars.POV->Location : FVector{};

			if (ESPSettings.ShowObjectives)
			{
				TArray<AReportableActor*> AllReportableActors = GVars.GameState->AllReportableActors;
				for (AReportableActor* ReportableActor : AllReportableActors)
				{
					if (!ReportableActor || !Utils::IsValidActor(ReportableActor)) continue;

					const FVector ObjectiveLoc = ReportableActor->K2_GetActorLocation();
					ImVec2 ObjectiveScreen;
					if (ProjectToImGui(ObjectiveLoc, ObjectiveScreen, false))
					{
						const ImU32 ObjectiveColor = Utils::IsObjectiveCompletedForActor(ReportableActor)
							? Utils::ConvertImVec4toU32(ESPSettings.ObjectiveCompletedColor)
							: Utils::ConvertImVec4toU32(ESPSettings.ObjectiveActiveColor);
						std::string Label = ReportableActor->ReportableName.ToString();
						if (bHasPov)
						{
							const float DistM = static_cast<float>(PovLoc.GetDistanceToInMeters(ObjectiveLoc));
							if (DistM >= 0.0f)
							{
								char Buf[64];
								snprintf(Buf, sizeof(Buf), " (%.1fm)", DistM);
								Label += Buf;
							}
						}
						Out.Circles.push_back({ ObjectiveScreen, 5.0f, ObjectiveColor });
						Out.Texts.push_back({ ImVec2(ObjectiveScreen.x + 8.0f, ObjectiveScreen.y - 7.0f), ObjectiveColor, std::move(Label) });
					}
				}
			}

			const std::vector<AActor*> ActorsSafe = Utils::GetActorsSnapshot();
			AActor* ViewTarget = (PC->PlayerCameraManager && PC->PlayerCameraManager->VTable) ? PC->PlayerCameraManager->ViewTarget.Target : nullptr;

			for (AActor* Actor : ActorsSafe)
			{
				if (!Actor || !Utils::IsValidActor(Actor)) continue;

				if (ESPSettings.ShowTraps && Actor->IsA(ATrapActor::StaticClass()))
				{
					ImVec2 TrapScreen;
					if (ProjectToImGui(Actor->K2_GetActorLocation(), TrapScreen, false))
					{
						const ATrapActor* Trap = static_cast<const ATrapActor*>(Actor);
						const bool bTrapLive = Trap->TrapStatus == ETrapState::TS_Live;
						const ImU32 TrapColor = bTrapLive ? Colors::Red : Colors::Gray;

						const char* TrapTypeName = Localization::T("UNKNOWN_TRAP");
						if (Trap->TrapType == ETrapType::Explosive)
							TrapTypeName = Localization::T("EXPLOSIVE_TRAP");
						else if (Trap->TrapType == ETrapType::Flashbang)
							TrapTypeName = Localization::T("FLASHBANG_TRAP");
						else if (Trap->TrapType == ETrapType::Alarm)
							TrapTypeName = Localization::T("ALARM_TRAP");

						Out.Circles.push_back({ TrapScreen, 3.0f, TrapColor });
						Out.Texts.push_back({ ImVec2(TrapScreen.x + 5.0f, TrapScreen.y - 5.0f), TrapColor, TrapTypeName });
					}
					continue;
				}

				if (ESPSettings.ShowDroppedWeapons && Actor->IsA(ABaseWeapon::StaticClass()))
				{
					ABaseWeapon* Weapon = static_cast<ABaseWeapon*>(Actor);
					if (!Weapon->bInInventory && Weapon->Owner == nullptr && Weapon->GetAttachParentActor() == nullptr)
					{
						bool bAlreadyCollected = false;
						UEvidenceComponent* Ev = Weapon->EvidenceComponent;
						if (Ev && !IsBadReadPtr(Ev, sizeof(void*)) && Ev->VTable && UKismetSystemLibrary::IsValid(Ev))
						{
							const EEvidenceActorState State = Ev->GetEvidenceState();
							if (Ev->IsEvidenceCollected() ||
								(State != EEvidenceActorState::Unclaimed && State != EEvidenceActorState::Dropped))
							{
								bAlreadyCollected = true;
							}
						}

						if (!bAlreadyCollected)
						{
							FVector WeaponLoc = Weapon->K2_GetActorLocation();
							USkeletalMeshComponent* ItemMesh = Weapon->ItemMesh;
							if (ItemMesh && !IsBadReadPtr(ItemMesh, sizeof(void*)) && ItemMesh->VTable && UKismetSystemLibrary::IsValid(ItemMesh))
							{
								WeaponLoc = ItemMesh->K2_GetComponentLocation();
							}
							if (!bHasPov || PovLoc.GetDistanceTo(WeaponLoc) <= 15000.0f)
							{
								ImVec2 WeaponScreen;
								if (ProjectToImGui(WeaponLoc, WeaponScreen, false))
								{
									const ImU32 WeaponColor = Utils::ConvertImVec4toU32(ESPSettings.DroppedWeaponColor);
									std::string Label;
									if (Weapon->ItemName.TextData)
										Label = Weapon->ItemName.ToString();
									if (Label.empty())
										Label = Localization::T("DROPPED_WEAPON");

									if (bHasPov)
									{
										const float DistM = PovLoc.GetDistanceToInMeters(WeaponLoc);
										if (DistM >= 0.0f)
										{
											char Buf[64];
											snprintf(Buf, sizeof(Buf), " (%.1fm)", DistM);
											Label += Buf;
										}
									}

									Out.Circles.push_back({ WeaponScreen, 2.5f, WeaponColor, true, 1.5f });
									Out.Texts.push_back({ ImVec2(WeaponScreen.x + 5.0f, WeaponScreen.y), WeaponColor, std::move(Label), 0.72f, true });
								}
							}
						}
					}
					continue;
				}

				AReadyOrNotCharacter* TargetActor = nullptr;
				bool bIsSuspect = false;
				bool bIsSwat = false;
				bool bIsPlayer = false;

				if (Actor->IsA(ASuspectCharacter::StaticClass()) || Actor->IsA(ACivilianCharacter::StaticClass()))
				{
					TargetActor = reinterpret_cast<AReadyOrNotCharacter*>(Actor);
					bIsSwat = false;
					bIsPlayer = false;
				}
				else if (ESPSettings.ShowTeam && Actor->IsA(APlayerCharacter::StaticClass()))
				{
					TargetActor = reinterpret_cast<AReadyOrNotCharacter*>(Actor);
					bIsSuspect = false;
					bIsSwat = true;
					bIsPlayer = true;
				}
				else if (ESPSettings.ShowTeam && Actor->IsA(ASWATCharacter::StaticClass()))
				{
					TargetActor = reinterpret_cast<AReadyOrNotCharacter*>(Actor);
					bIsSuspect = false;
					bIsSwat = true;
					bIsPlayer = false;
				}
				else
				{
					continue;
				}

				if (!TargetActor) continue;
				if (TargetActor == GVars.ReadyOrNotChar || TargetActor == GVars.Pawn || (ViewTarget && TargetActor == ViewTarget)) continue;

				if (!bIsSwat && TargetActor->IsSuspect())
					bIsSuspect = true;

				ImVec4 RenderColorVec = bIsSuspect
					? ESPSettings.SuspectColor
					: ESPSettings.CivilianColor;

				if (!bIsSwat && Utils::IsMissionTarget(TargetActor))
					RenderColorVec = ESPSettings.TargetSuspectColor;

				if (bIsSwat)
					RenderColorVec = ESPSettings.TeamColor;

				const bool bIsDeadOrIncap = TargetActor->IsDeadOrUnconscious() || TargetActor->IsIncapacitated();
				const bool bIsArrested = !bIsSwat && (TargetActor->IsArrested() || TargetActor->IsArrestedAndDead() || TargetActor->IsArrestedAndIncapacitated());
				const bool bIsReported = !bIsSwat && (TargetActor->HasBeenReported() || TargetActor->bHasBeenReported);
				const bool bIsSurrendered = !bIsSwat && !bIsArrested && !bIsDeadOrIncap && (TargetActor->IsSurrendered() || TargetActor->bSurrendered || TargetActor->bIsBeingArrested);
				const bool bIsSecured = !bIsSwat && (bIsDeadOrIncap ? (bIsArrested && bIsReported) : bIsArrested);

				if (bIsDeadOrIncap)
				{
					if (bIsSecured)
					{
						RenderColorVec = ESPSettings.DeadColor;
						RenderColorVec.w *= 0.55f;
					}
					else
					{
						RenderColorVec = ESPSettings.DownedUnsecuredColor;
					}
				}
				else if (bIsArrested)
				{
					RenderColorVec = ESPSettings.ArrestColor;
					RenderColorVec.w *= 0.55f;
				}
				else if (bIsSurrendered)
				{
					RenderColorVec = ESPSettings.SurrenderedColor;
				}

				const ImU32 RenderColor = Utils::ConvertImVec4toU32(RenderColorVec);
				const float SkeletonThickness = bIsSecured ? 1.0f : 1.6f;

				USkeletalMeshComponent* Mesh = TargetActor->Mesh;
				if (!Mesh) continue;

				const FVector ActorLocation = TargetActor->K2_GetActorLocation();
				if (bHasPov && PovLoc.GetDistanceTo(ActorLocation) > 15000.0f) continue;

				if (!bIsSwat && !bIsPlayer && (ESPSettings.Bones || ESPSettings.ShowBox))
				{
					SavedEspNpcState Orig{};
					Orig.OrigAnimTickOption = Mesh->VisibilityBasedAnimTickOption;
					Orig.OrigEnableUro = Mesh->bEnableUpdateRateOptimizations;
					Orig.bSavedMesh = true;
					Orig.OrigActorTickInterval = TargetActor->PrimaryActorTick.TickInterval;
					Orig.OrigMeshTickInterval = Mesh->PrimaryComponentTick.TickInterval;
					const bool bHasMove = (TargetActor->CharacterMovement && !IsBadReadPtr(TargetActor->CharacterMovement, sizeof(void*)) && TargetActor->CharacterMovement->VTable);
					if (bHasMove)
						Orig.OrigMoveTickInterval = TargetActor->CharacterMovement->PrimaryComponentTick.TickInterval;

					bool bDidModify = false;
					if (Mesh->VisibilityBasedAnimTickOption != EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones)
					{
						Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
						bDidModify = true;
					}
					if (Mesh->bEnableUpdateRateOptimizations)
					{
						Mesh->bEnableUpdateRateOptimizations = false;
						bDidModify = true;
					}

					if (!bIsDeadOrIncap && TargetActor->PrimaryActorTick.TickInterval > 0.0f)
					{
						Orig.bSavedActorTick = true;
						TargetActor->SetActorTickInterval(0.0f);
						bDidModify = true;
					}
					if (!bIsDeadOrIncap && bHasMove && TargetActor->CharacterMovement->PrimaryComponentTick.TickInterval > 0.0f)
					{
						Orig.bSavedMoveTick = true;
						TargetActor->CharacterMovement->SetComponentTickIntervalAndCooldown(0.0f);
						bDidModify = true;
					}
					if (Mesh->PrimaryComponentTick.TickInterval > 0.0f)
					{
						Orig.bSavedMeshTick = true;
						Mesh->SetComponentTickIntervalAndCooldown(0.0f);
						bDidModify = true;
					}

					if (bDidModify)
					{
						std::lock_guard<std::mutex> Lock(g_EspBackupMutex);
						if (g_EspBackupWorld != World)
						{
							g_SavedEspNpcs.clear();
							g_EspBackupWorld = World;
						}
						auto It = g_SavedEspNpcs.find(TargetActor);
						if (It == g_SavedEspNpcs.end())
						{
							g_SavedEspNpcs.emplace(TargetActor, Orig);
						}
						else
						{
							if (Orig.bSavedActorTick && !It->second.bSavedActorTick)
							{
								It->second.bSavedActorTick = true;
								It->second.OrigActorTickInterval = Orig.OrigActorTickInterval;
							}
							if (Orig.bSavedMoveTick && !It->second.bSavedMoveTick)
							{
								It->second.bSavedMoveTick = true;
								It->second.OrigMoveTickInterval = Orig.OrigMoveTickInterval;
							}
							if (Orig.bSavedMeshTick && !It->second.bSavedMeshTick)
							{
								It->second.bSavedMeshTick = true;
								It->second.OrigMeshTickInterval = Orig.OrigMeshTickInterval;
							}
						}
					}
				}

				ImVec2 ActorScreen{};
				const bool bHasActorScreen = ProjectToImGui(ActorLocation, ActorScreen, false);

				const bool bBone45IsHead = (Mesh->GetBoneName(45).ToString() == "Head");
				const BonePair* Skeleton = bIsSuspect
					? (bBone45IsHead ? SuspectSkeletonBones_2 : SuspectSkeletonBones_1)
					: (bBone45IsHead ? CivilianSkeletonBones_2 : CivilianSkeletonBones_1);
				constexpr size_t SkeletonCount = sizeof(SuspectSkeletonBones_1) / sizeof(SuspectSkeletonBones_1[0]);

				struct BoneCacheEntry
				{
					int32 Index;
					FVector WorldPos;
					ImVec2 ScreenPos;
					bool bValid;
				};

				BoneCacheEntry BoneCache[24] = {};
				int BoneCacheCount = 0;

				auto GetBoneEntry = [&](int32 BoneIndex) -> const BoneCacheEntry&
				{
					for (int i = 0; i < BoneCacheCount; i++)
					{
						if (BoneCache[i].Index == BoneIndex)
							return BoneCache[i];
					}

					const FName BoneName = Mesh->GetBoneName(BoneIndex);
					const FVector Location = Mesh->GetBoneTransform(BoneName, ERelativeTransformSpace::RTS_World).Translation;
					ImVec2 ScreenPos{};
					const bool bValid = ProjectToImGui(Location, ScreenPos, true);

					if (BoneCacheCount < 24)
					{
						BoneCache[BoneCacheCount] = { BoneIndex, Location, ScreenPos, bValid };
						return BoneCache[BoneCacheCount++];
					}

					static thread_local BoneCacheEntry OverflowEntry;
					OverflowEntry = { BoneIndex, Location, ScreenPos, bValid };
					return OverflowEntry;
				};

				bool bHasBox = false;
				ImVec2 BoxMin{};
				ImVec2 BoxMax{};
				bool bHasHeadCircle = false;
				ImVec2 HeadCircleCenter{};
				float HeadCircleRadius = 0.0f;

				if (ESPSettings.Bones || ESPSettings.ShowBox)
				{
					for (size_t s = 0; s < SkeletonCount; s++)
					{
						const BonePair& pair = Skeleton[s];
						const BoneCacheEntry& ParentBone = GetBoneEntry(pair.Parent);
						const BoneCacheEntry& ChildBone = GetBoneEntry(pair.Child);

						if (ESPSettings.LOS && bHasPov)
						{
							TArray<AActor*> IgnoreActors;
							if (GVars.ReadyOrNotChar) IgnoreActors.Add(GVars.ReadyOrNotChar);

							FHitResult HitResult;
							UKismetSystemLibrary::LineTraceSingle(
								World,
								PovLoc,
								ParentBone.WorldPos,
								ETraceTypeQuery::TraceTypeQuery1,
								true,
								IgnoreActors,
								EDrawDebugTrace::None,
								&HitResult,
								true,
								FLinearColor(),
								FLinearColor(),
								1.0f
							);

							AActor* HitActor = HitResult.Component.Get() ? HitResult.Component->GetOwner() : nullptr;
							const bool bHasLOS = !HitResult.bBlockingHit || HitActor == TargetActor;
							if (!bHasLOS)
								continue;
						}

						if (ParentBone.bValid && ChildBone.bValid)
						{
							if (ESPSettings.ShowBox)
							{
								if (!bHasBox)
								{
									BoxMin = ParentBone.ScreenPos;
									BoxMax = ParentBone.ScreenPos;
									bHasBox = true;
								}
								if (ParentBone.ScreenPos.x < BoxMin.x) BoxMin.x = ParentBone.ScreenPos.x;
								if (ParentBone.ScreenPos.y < BoxMin.y) BoxMin.y = ParentBone.ScreenPos.y;
								if (ParentBone.ScreenPos.x > BoxMax.x) BoxMax.x = ParentBone.ScreenPos.x;
								if (ParentBone.ScreenPos.y > BoxMax.y) BoxMax.y = ParentBone.ScreenPos.y;
								if (ChildBone.ScreenPos.x < BoxMin.x) BoxMin.x = ChildBone.ScreenPos.x;
								if (ChildBone.ScreenPos.y < BoxMin.y) BoxMin.y = ChildBone.ScreenPos.y;
								if (ChildBone.ScreenPos.x > BoxMax.x) BoxMax.x = ChildBone.ScreenPos.x;
								if (ChildBone.ScreenPos.y > BoxMax.y) BoxMax.y = ChildBone.ScreenPos.y;
							}

							if (s == 0)
							{
								const float dx = ChildBone.ScreenPos.x - ParentBone.ScreenPos.x;
								const float dy = ChildBone.ScreenPos.y - ParentBone.ScreenPos.y;
								const float NeckToHeadDist = std::sqrt(dx * dx + dy * dy);
								HeadCircleRadius = NeckToHeadDist * 0.85f;
								if (HeadCircleRadius < 3.5f) HeadCircleRadius = 3.5f;
								if (HeadCircleRadius > 30.0f) HeadCircleRadius = 30.0f;
								HeadCircleCenter = ImVec2(ChildBone.ScreenPos.x + dx * 0.30f, ChildBone.ScreenPos.y + dy * 0.30f);
								bHasHeadCircle = true;

								if (ESPSettings.Bones)
									Out.Circles.push_back({ HeadCircleCenter, HeadCircleRadius, RenderColor, false, SkeletonThickness });

								if (ESPSettings.ShowBox)
								{
									if (HeadCircleCenter.x - HeadCircleRadius < BoxMin.x) BoxMin.x = HeadCircleCenter.x - HeadCircleRadius;
									if (HeadCircleCenter.y - HeadCircleRadius < BoxMin.y) BoxMin.y = HeadCircleCenter.y - HeadCircleRadius;
									if (HeadCircleCenter.x + HeadCircleRadius > BoxMax.x) BoxMax.x = HeadCircleCenter.x + HeadCircleRadius;
									if (HeadCircleCenter.y + HeadCircleRadius > BoxMax.y) BoxMax.y = HeadCircleCenter.y + HeadCircleRadius;
								}
							}

							if (ESPSettings.Bones)
							{
								Out.Lines.push_back({ ParentBone.ScreenPos, ChildBone.ScreenPos, RenderColor, SkeletonThickness });
							}
						}
					}
				}

				if (ESPSettings.ShowBox && bHasBox)
				{
					Out.Rects.push_back({ BoxMin, BoxMax, RenderColor, SkeletonThickness });
				}

				const bool bHasTextAnchor = bHasActorScreen || bHasHeadCircle || bHasBox;
				const ImVec2 TextAnchor = bHasActorScreen
					? ActorScreen
					: (bHasHeadCircle ? HeadCircleCenter : BoxMin);

				if (bHasTextAnchor && ESPSettings.ShowEnemyDistance && bHasPov)
				{
					const float Distance = PovLoc.GetDistanceToInMeters(ActorLocation);
					if (Distance >= 0.0f)
					{
						char DistanceText[32];
						snprintf(DistanceText, sizeof(DistanceText), "%.1f m", Distance);
						Out.Texts.push_back({ ImVec2(TextAnchor.x, TextAnchor.y + 35.0f), RenderColor, DistanceText });
					}
				}

				if (bHasTextAnchor && ESPSettings.ShowEnemyName && !bIsSwat)
				{
					const std::string CharName = TargetActor->SpeechCharacterName.ToString();
					if (!CharName.empty())
					{
						Out.Texts.push_back({ ImVec2(TextAnchor.x, TextAnchor.y - 20.0f), RenderColor, CharName });
					}
				}

				if (bHasTextAnchor && ESPSettings.ShowTeam && bIsPlayer && TargetActor->PlayerState && TargetActor->PlayerState->GetPlayerName())
				{
					const std::string PlayerName = TargetActor->PlayerState->GetPlayerName().ToString();
					if (!PlayerName.empty())
					{
						Out.Texts.push_back({ ImVec2(TextAnchor.x, TextAnchor.y + 50.0f), RenderColor, PlayerName });
					}
				}
			}

			if (ESPSettings.BulletTracers && PC->PlayerCameraManager && PC->PlayerCameraManager->VTable)
			{
				const FVector CamLoc = PC->PlayerCameraManager->GetCameraLocation();
				const FVector CamFwd = PC->PlayerCameraManager->GetActorForwardVector();
				const float CurrentTime = GetMonotonicTimeSeconds();

				std::lock_guard<std::mutex> lock(TracerMutex);
				for (auto it = BulletTracersList.begin(); it != BulletTracersList.end(); )
				{
					const float Age = CurrentTime - it->CreationTime;
					if (Age > ESPSettings.TracerDuration)
					{
						it = BulletTracersList.erase(it);
						continue;
					}

					float FadeRatio = 1.0f - (Age / ESPSettings.TracerDuration);
					if (FadeRatio < 0.0f) FadeRatio = 0.0f;

					ImVec4 BaseColor;
					if (ESPSettings.TracerRainbow)
					{
						const float Hue = fmodf(it->CreationTime * 0.5f, 1.0f);
						float R, G, B;
						ImGui::ColorConvertHSVtoRGB(Hue, 1.0f, 1.0f, R, G, B);
						BaseColor = ImVec4(R, G, B, FadeRatio);
					}
					else
					{
						BaseColor = ImVec4(ESPSettings.TracerColor.x, ESPSettings.TracerColor.y, ESPSettings.TracerColor.z, FadeRatio);
					}

					const size_t PointsCount = it->Points.size();
					for (size_t i = 0; i < PointsCount; i++)
					{
						const FVector P1 = it->Points[i];
						FVector2D p1Screen;
						const bool bP1Visible = PC->ProjectWorldLocationToScreen(P1, &p1Screen, true);

						if (i + 1 < PointsCount)
						{
							const FVector P2 = it->Points[i + 1];
							FVector2D p2Screen;
							const bool bP2Visible = PC->ProjectWorldLocationToScreen(P2, &p2Screen, true);

							bool bCanDraw = false;
							if (bP1Visible && bP2Visible)
							{
								bCanDraw = true;
							}
							else if (bP1Visible || bP2Visible)
							{
								auto GetDist = [&](const FVector& P) { return ((P.X - CamLoc.X) * CamFwd.X + (P.Y - CamLoc.Y) * CamFwd.Y + (P.Z - CamLoc.Z) * CamFwd.Z); };
								const double d1 = GetDist(P1);
								const double d2 = GetDist(P2);
								constexpr double epsilon = 1.0;

								if ((d1 < epsilon && d2 >= epsilon) || (d2 < epsilon && d1 >= epsilon))
								{
									const double t = (epsilon - d1) / (d2 - d1);
									const FVector ClippedPoint = P1 + (P2 - P1) * t;
									const FVector P1Final = (d1 < epsilon) ? ClippedPoint : P1;
									const FVector P2Final = (d1 < epsilon) ? P2 : ClippedPoint;
									PC->ProjectWorldLocationToScreen(P1Final, &p1Screen, true);
									PC->ProjectWorldLocationToScreen(P2Final, &p2Screen, true);
									bCanDraw = true;
								}
							}

							if (bCanDraw)
							{
								const ImVec2 Start(static_cast<float>(p1Screen.X) * ScaleX, static_cast<float>(p1Screen.Y) * ScaleY);
								const ImVec2 End(static_cast<float>(p2Screen.X) * ScaleX, static_cast<float>(p2Screen.Y) * ScaleY);
								Out.Lines.push_back({ Start, End, Utils::ConvertImVec4toU32(ImVec4(BaseColor.x, BaseColor.y, BaseColor.z, BaseColor.w * 0.2f)), 6.0f });
								Out.Lines.push_back({ Start, End, Utils::ConvertImVec4toU32(ImVec4(BaseColor.x, BaseColor.y, BaseColor.z, BaseColor.w * 0.5f)), 3.0f });
								Out.Lines.push_back({ Start, End, Utils::ConvertImVec4toU32(ImVec4(1.0f, 1.0f, 1.0f, BaseColor.w)), 1.0f });
							}
						}

						if (i > 0 && bP1Visible && (it->bClosed || i < PointsCount - 1))
						{
							const ImVec2 DotPos(static_cast<float>(p1Screen.X) * ScaleX, static_cast<float>(p1Screen.Y) * ScaleY);
							Out.Circles.push_back({ DotPos, 6.5f, Utils::ConvertImVec4toU32(ImVec4(BaseColor.x, BaseColor.y, BaseColor.z, BaseColor.w * 0.3f)), true, 1.5f });
							Out.Circles.push_back({ DotPos, 4.0f, Utils::ConvertImVec4toU32(ImVec4(1.0f, 1.0f, 1.0f, BaseColor.w)), true, 1.5f });
						}
					}
					++it;
				}
			}
		}

		const ImVec2 ScreenCenter(GVars.ScreenSize.x * 0.5f, GVars.ScreenSize.y * 0.5f);

		if (bWantSilentArrow && GVars.ReadyOrNotChar && Utils::IsValidActor(GVars.ReadyOrNotChar))
		{
			AActor* TargetActor = Utils::GetBestTarget(
				PC,
				SilentAimSettings.TargetCivilians,
				SilentAimSettings.TargetArrested,
				SilentAimSettings.TargetSurrendered,
				SilentAimSettings.TargetDead,
				SilentAimSettings.MaxFOV,
				SilentAimSettings.RequiresLOS,
				TextVars.SilentAimBone,
				SilentAimSettings.TargetAll,
				SilentAimSettings.ExcludeTargetSuspects);

			if (TargetActor && Utils::IsValidActor(TargetActor))
			{
				auto* TargetChar = reinterpret_cast<AReadyOrNotCharacter*>(TargetActor);
				if (TargetChar->Mesh)
				{
					const std::wstring WideString = UtfN::StringToWString(TextVars.SilentAimBone);
					const FName BoneName = UKismetStringLibrary::Conv_StringToName(WideString.c_str());
					const FVector TargetLocation = TargetChar->Mesh->GetBoneTransform(BoneName, ERelativeTransformSpace::RTS_World).Translation;
					ImVec2 TargetScreen{};
					if (ProjectToImGui(TargetLocation, TargetScreen, false))
					{
						Out.Lines.push_back({ ScreenCenter, TargetScreen, Colors::White, SilentAimSettings.ArrowThickness });
						Out.Circles.push_back({ TargetScreen, 2.0f, Colors::Green, true, 1.5f });
					}
				}
			}
		}

		if (bWantAimbotArrow)
		{
			bool bHasAimbotTarget = false;
			FVector AimbotTargetPos{};
			{
				std::lock_guard<std::mutex> Lock(g_AimbotSnapLineMutex);
				bHasAimbotTarget = g_HasAimbotSnapLine;
				AimbotTargetPos = g_AimbotSnapLineTarget;
			}
			if (bHasAimbotTarget)
			{
				ImVec2 TargetScreen{};
				if (ProjectToImGui(AimbotTargetPos, TargetScreen, false))
				{
					Out.Lines.push_back({ ScreenCenter, TargetScreen, Colors::White, AimbotSettings.ArrowThickness });
					Out.Circles.push_back({ TargetScreen, 2.0f, Colors::Green, true, 1.5f });
				}
			}
		}

		Out.TimestampMs = GetTickCount64();
	}

	void CaptureESPImpl()
	{
		EspFrameSnapshot Local;
		BuildEspSnapshot(Local);
		if (Local.TimestampMs != 0)
		{
			std::lock_guard<std::mutex> Lock(g_EspSnapshotMutex);
			g_EspSnapshot = std::move(Local);
		}
	}

	void SafeCaptureESPImpl()
	{
		__try
		{
			CaptureESPImpl();
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			// Skip this frame if UE5 is tearing down actors
		}
	}
}

void Cheats::CaptureESPOnGameThread()
{
	SafeCaptureESPImpl();
}

void Cheats::RestoreEspModifications()
{
	std::unordered_map<AReadyOrNotCharacter*, SavedEspNpcState> ToRestore;
	UWorld* BackupWorld = nullptr;
	{
		std::lock_guard<std::mutex> Lock(g_EspBackupMutex);
		if (g_SavedEspNpcs.empty())
		{
			g_EspBackupWorld = nullptr;
			return;
		}
		BackupWorld = g_EspBackupWorld;
		ToRestore.swap(g_SavedEspNpcs);
		g_EspBackupWorld = nullptr;
	}

	UWorld* LiveWorld = UWorld::GetWorld();
	if (!LiveWorld || LiveWorld != BackupWorld)
		return;

	int Restored = 0;
	for (const auto& Pair : ToRestore)
	{
		if (SafeRestoreEspNpcPod(Pair.first, &Pair.second))
			++Restored;
	}
	if (Restored > 0)
		DX12::Log("[UnloadRestore][ESP] restoredNpcs=%d", Restored);
}

void Cheats::ClearEspSnapshot()
{
	{
		std::lock_guard<std::mutex> Lock(g_EspSnapshotMutex);
		g_EspSnapshot.Clear();
	}
	{
		std::lock_guard<std::mutex> Lock(g_AimbotSnapLineMutex);
		g_HasAimbotSnapLine = false;
		g_AimbotSnapLineTarget = FVector{};
	}
	{
		std::lock_guard<std::mutex> Lock(TracerMutex);
		BulletTracersList.clear();
	}
	{
		std::lock_guard<std::mutex> Lock(g_EspBackupMutex);
		g_SavedEspNpcs.clear();
		g_EspBackupWorld = nullptr;
	}
}

void Cheats::SetAimbotSnapLineTarget(bool bHasTarget, const FVector& WorldPos)
{
	std::lock_guard<std::mutex> Lock(g_AimbotSnapLineMutex);
	g_HasAimbotSnapLine = bHasTarget;
	if (bHasTarget)
		g_AimbotSnapLineTarget = WorldPos;
}

void Cheats::RenderESP()
{
	if (Utils::bIsLoading || g_OverlayPausedForWorldGrace.load(std::memory_order_acquire)) return;
	if (!CVars.ESP && !(CVars.SilentAim && SilentAimSettings.DrawArrow) && !(CVars.Aimbot && AimbotSettings.DrawArrow)) return;

	EspFrameSnapshot Local;
	{
		std::lock_guard<std::mutex> Lock(g_EspSnapshotMutex);
		Local = g_EspSnapshot;
	}

	if (Local.TimestampMs == 0 || (GetTickCount64() - Local.TimestampMs) > 500)
		return;

	ImDrawList* DrawList = ImGui::GetBackgroundDrawList();
	if (!DrawList)
		return;

	for (const auto& Line : Local.Lines)
		DrawList->AddLine(Line.A, Line.B, Line.Color, Line.Thickness);

	for (const auto& Rect : Local.Rects)
		DrawList->AddRect(Rect.Min, Rect.Max, Rect.Color, 0.0f, 0, Rect.Thickness);

	for (const auto& Circle : Local.Circles)
	{
		if (Circle.bFilled)
			DrawList->AddCircleFilled(Circle.Center, Circle.Radius, Circle.Color);
		else
			DrawList->AddCircle(Circle.Center, Circle.Radius, Circle.Color, 0, Circle.Thickness);
	}

	ImFont* Font = ImGui::GetFont();
	const float BaseFontSize = ImGui::GetFontSize();
	for (const auto& Text : Local.Texts)
	{
		if (Text.FontScale > 0.0f && Text.FontScale != 1.0f && Font)
		{
			const float ScaledSize = BaseFontSize * Text.FontScale;
			ImVec2 Pos = Text.Pos;
			if (Text.CenterY)
				Pos.y -= ScaledSize * 0.5f;
			DrawList->AddText(Font, ScaledSize, Pos, Text.Color, Text.Text.c_str());
		}
		else
		{
			DrawList->AddText(Text.Pos, Text.Color, Text.Text.c_str());
		}
	}
}
