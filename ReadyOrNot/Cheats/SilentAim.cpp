#include "pch.h"
#include "Engine.h"
#include "Hooks/DX12Backend.hpp"

void Cheats::SilentAim(void* FireParams, bool bIsServerOnFire, ABaseMagazineWeapon* Weapon)
{
	if (!CVars.SilentAim) return;
	if (!GVars.ReadyOrNotChar) return;

	AActor* TargetActor =
		Utils::GetBestTarget(
			GVars.PlayerController,
			SilentAimSettings.TargetCivilians,
			SilentAimSettings.TargetArrested,
			SilentAimSettings.TargetSurrendered,
			SilentAimSettings.TargetDead,
			SilentAimSettings.MaxFOV,
			SilentAimSettings.RequiresLOS,
			TextVars.SilentAimBone,
			SilentAimSettings.TargetAll,
			SilentAimSettings.ExcludeTargetSuspects);

	if (!TargetActor) return;

	float RandomValue = UKismetMathLibrary::RandomFloatInRange(0.0f, 100.0f);
	bool bShouldShoot = (RandomValue <= SilentAimSettings.HitChance);
	if (!bShouldShoot) return;

	std::wstring WideString = UtfN::StringToWString(TextVars.SilentAimBone);
	FName BoneName = UKismetStringLibrary::Conv_StringToName(WideString.c_str());

	auto* TargetChar = static_cast<AReadyOrNotCharacter*>(TargetActor);
	if (!TargetChar->Mesh) return;
	FVector TargetLocation = TargetChar->Mesh->GetBoneTransform(BoneName, ERelativeTransformSpace::RTS_World).Translation;

	const FVector MuzzleLocation = bIsServerOnFire ?
		static_cast<Params::BaseMagazineWeapon_Server_OnFire*>(FireParams)->SpawnLoc :
		static_cast<Params::BaseMagazineWeapon_OnFire*>(FireParams)->SpawnLoc;

	const FVector DirectionVec = TargetLocation - MuzzleLocation;
	const double Dist = std::sqrt(DirectionVec.X * DirectionVec.X + DirectionVec.Y * DirectionVec.Y + DirectionVec.Z * DirectionVec.Z);
	if (Dist <= 1e-3)
		return;

	const FVector DirUnit(DirectionVec.X / Dist, DirectionVec.Y / Dist, DirectionVec.Z / Dist);
	const FRotator AimRot = UKismetMathLibrary::Conv_VectorToRotator(DirUnit);

	if (bIsServerOnFire && Weapon && GVars.PlayerController && !GVars.PlayerController->HasAuthority())
	{
		auto* P = static_cast<Params::BaseMagazineWeapon_Server_OnFire*>(FireParams);
		P->Direction = AimRot;

		if (GVars.World && GVars.World->VTable && Utils::IsValidActor(TargetActor))
		{
			const FVector TraceStart(
				TargetLocation.X - DirUnit.X * 25.0,
				TargetLocation.Y - DirUnit.Y * 25.0,
				TargetLocation.Z - DirUnit.Z * 25.0);
			const FVector TraceEnd(
				TargetLocation.X + DirUnit.X * 25.0,
				TargetLocation.Y + DirUnit.Y * 25.0,
				TargetLocation.Z + DirUnit.Z * 25.0);

			TArray<AActor*> IgnoreActors;
			IgnoreActors.Add(GVars.ReadyOrNotChar);

			auto IsHitOnTarget = [TargetActor](const FHitResult& Hit) -> bool
			{
				AActor* HitActor = Hit.HitObjectHandle.Actor.Get();
				if (HitActor == TargetActor)
					return true;
				if (UPrimitiveComponent* Comp = Hit.Component.Get())
					return Comp->GetOwner() == TargetActor;
				return false;
			};

			FHitResult HitResult{};
			bool bHitTarget = false;
			const ETraceTypeQuery Channels[2] = { ETraceTypeQuery::TraceTypeQuery1, ETraceTypeQuery::TraceTypeQuery2 };
			for (ETraceTypeQuery Chan : Channels)
			{
				FHitResult Candidate{};
				if (UKismetSystemLibrary::LineTraceSingle(
					GVars.World, TraceStart, TraceEnd, Chan, true, IgnoreActors,
					EDrawDebugTrace::None, &Candidate, true, FLinearColor(), FLinearColor(), 0.0f) &&
					IsHitOnTarget(Candidate))
				{
					HitResult = Candidate;
					bHitTarget = true;
					break;
				}
			}

			if (!bHitTarget)
			{
				for (ETraceTypeQuery Chan : Channels)
				{
					FHitResult Candidate{};
					if (UKismetSystemLibrary::SphereTraceSingle(
						GVars.World, TraceStart, TraceEnd, 8.0f, Chan, false, IgnoreActors,
						EDrawDebugTrace::None, &Candidate, true, FLinearColor(), FLinearColor(), 0.0f) &&
						IsHitOnTarget(Candidate))
					{
						HitResult = Candidate;
						bHitTarget = true;
						break;
					}
				}
			}

			if (bHitTarget)
			{
				const bool bForceBodyBone = (CVars.NonLethalBullets || CVars.KindGun);
				const FName FinalBone = bForceBodyBone ? UKismetStringLibrary::Conv_StringToName(L"spine_2") : BoneName;
				HitResult.TraceStart.X = MuzzleLocation.X;
				HitResult.TraceStart.Y = MuzzleLocation.Y;
				HitResult.TraceStart.Z = MuzzleLocation.Z;
				HitResult.Distance = static_cast<float>(Dist);
				HitResult.BoneName = FinalBone;

				g_LastSilentAimClientSeed.store(P->Seed, std::memory_order_release);
				g_HasSilentAimClientSeed.store(true, std::memory_order_release);

				const char* ModeStr = "Hitscan";
				if (CVars.KindGun)
				{
					ModeStr = "KindGun";
					const bool bAlreadyHandled =
						TargetChar->IsDeadOrUnconscious() ||
						TargetChar->IsIncapacitated() ||
						TargetChar->IsArrestedOrSurrendered() ||
						TargetChar->IsSurrendered();
					if (!bAlreadyHandled)
					{
						GVars.ReadyOrNotChar->Server_ApplyPointDamage(
							TargetChar, 1.0f, DirUnit, HitResult,
							GVars.PlayerController, Weapon, UBeanbagDamageType::StaticClass());
					}
				}
				else if (CVars.NonLethalBullets)
				{
					ModeStr = "NonLethal";
					if (!TargetChar->IsDeadOrUnconscious() && !TargetChar->IsIncapacitated())
					{
						const float CurHp = TargetChar->GetCurrentHealth();
						float MaxHp = 0.0f;
						float IncapMult = 0.0f;
						if (TargetChar->CharacterHealth && !IsBadReadPtr(TargetChar->CharacterHealth, sizeof(void*)))
						{
							MaxHp = TargetChar->CharacterHealth->MaxResource;
							IncapMult = TargetChar->CharacterHealth->IncapacitationHealthMultiplier;
						}
						const float Threshold = (IncapMult > 1.0f && MaxHp > 0.0f) ? (MaxHp / IncapMult) : 15.0f;
						const float SafeIncapHp = (Threshold > 6.0f) ? (Threshold * 0.5f) : 2.0f;
						if (CurHp > SafeIncapHp + 1.0f)
						{
							const float EstDmg = (Weapon->Damage > 1.0f) ? Weapon->Damage : 30.0f;
							const float MaxSafeDmg = CurHp - SafeIncapHp;
							const float SafeDmg = (MaxSafeDmg < EstDmg) ? MaxSafeDmg : EstDmg;
							if (SafeDmg >= 0.5f)
							{
								TSubclassOf<UDamageType> DmgType = Weapon->DamageType ? Weapon->DamageType : Weapon->DefaultDamageType;
								GVars.ReadyOrNotChar->Server_ApplyPointDamage(
									TargetChar, SafeDmg, DirUnit, HitResult,
									GVars.PlayerController, Weapon, DmgType);
							}
						}
					}
				}
				else
				{
					Weapon->Server_HitscanHit(
						HitResult, 0.01f, MuzzleLocation,
						static_cast<float>(Dist), 0.0f,
						Weapon->DesiredAmmoType, P->Seed);
				}

				DX12::Log("[SilentAim][Client] hit target=%p bone=%s dist=%.1f seed=%d mode=%s",
					(void*)TargetChar,
					bForceBodyBone ? "spine_2" : TextVars.SilentAimBone.c_str(),
					Dist, P->Seed, ModeStr);
			}
		}

		return;
	}

	if (SilentAimSettings.MagicBullet)
	{
		const double OffsetCm = (Dist > 1.0) ? ((Dist * 0.5 < 12.0) ? (Dist * 0.5) : 12.0) : 0.0;
		const FVector NewSpawnLoc(
			TargetLocation.X - DirUnit.X * OffsetCm,
			TargetLocation.Y - DirUnit.Y * OffsetCm,
			TargetLocation.Z - DirUnit.Z * OffsetCm);

		if (bIsServerOnFire)
		{
			auto* P = static_cast<Params::BaseMagazineWeapon_Server_OnFire*>(FireParams);
			P->SpawnLoc = NewSpawnLoc;
			P->Direction = AimRot;
		}
		else
		{
			auto* P = static_cast<Params::BaseMagazineWeapon_OnFire*>(FireParams);
			P->SpawnLoc = NewSpawnLoc;
			P->Direction = AimRot;
		}
	}
	else
	{
		if (bIsServerOnFire)
			static_cast<Params::BaseMagazineWeapon_Server_OnFire*>(FireParams)->Direction = AimRot;
		else
			static_cast<Params::BaseMagazineWeapon_OnFire*>(FireParams)->Direction = AimRot;
	}
}
