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
	const FVector ActorLoc = TargetChar->K2_GetActorLocation();
	const double BoneLenSq = TargetLocation.X * TargetLocation.X + TargetLocation.Y * TargetLocation.Y + TargetLocation.Z * TargetLocation.Z;
	const double BoneOffset = ActorLoc.GetDistanceTo(TargetLocation);
	if (BoneLenSq < 1.0 || BoneOffset > 300.0)
	{
		const bool bIsHead = (TextVars.SilentAimBone == "Head" || TextVars.SilentAimBone == "head" || TextVars.SilentAimBone == "neck_1");
		TargetLocation = FVector(ActorLoc.X, ActorLoc.Y, ActorLoc.Z + (bIsHead ? 65.0 : 40.0));
	}

	const FVector MuzzleLocation = bIsServerOnFire ?
		static_cast<Params::BaseMagazineWeapon_Server_OnFire*>(FireParams)->SpawnLoc :
		static_cast<Params::BaseMagazineWeapon_OnFire*>(FireParams)->SpawnLoc;

	const FVector DirectionVec = TargetLocation - MuzzleLocation;
	const double Dist = std::sqrt(DirectionVec.X * DirectionVec.X + DirectionVec.Y * DirectionVec.Y + DirectionVec.Z * DirectionVec.Z);
	if (Dist <= 1e-3)
		return;

	const FVector DirUnit(DirectionVec.X / Dist, DirectionVec.Y / Dist, DirectionVec.Z / Dist);
	const FRotator AimRot = UKismetMathLibrary::Conv_VectorToRotator(DirUnit);
	const double OffsetCm = (Dist > 1.0) ? ((Dist * 0.5 < 12.0) ? (Dist * 0.5) : 12.0) : 0.0;
	const FVector MagicSpawnLoc(
		TargetLocation.X - DirUnit.X * OffsetCm,
		TargetLocation.Y - DirUnit.Y * OffsetCm,
		TargetLocation.Z - DirUnit.Z * OffsetCm);

	if (bIsServerOnFire && Weapon && GVars.PlayerController && !GVars.PlayerController->HasAuthority())
	{
		auto* P = static_cast<Params::BaseMagazineWeapon_Server_OnFire*>(FireParams);
		P->Direction = AimRot;
		if (SilentAimSettings.MagicBullet)
			P->SpawnLoc = MagicSpawnLoc;

		if (GVars.World && GVars.World->VTable && Utils::IsValidActor(TargetActor))
		{
			const bool bForceBodyBone = (CVars.NonLethalBullets || CVars.KindGun);
			const FName FinalBone = bForceBodyBone ? UKismetStringLibrary::Conv_StringToName(L"spine_2") : BoneName;

			const FVector TraceStart(
				TargetLocation.X - DirUnit.X * 40.0,
				TargetLocation.Y - DirUnit.Y * 40.0,
				TargetLocation.Z - DirUnit.Z * 40.0);
			const FVector TraceEnd(
				TargetLocation.X + DirUnit.X * 40.0,
				TargetLocation.Y + DirUnit.Y * 40.0,
				TargetLocation.Z + DirUnit.Z * 40.0);

			TArray<AActor*> IgnoreActors;
			IgnoreActors.Add(GVars.ReadyOrNotChar);

			auto PickBestTargetHit = [TargetActor, TargetChar](const TArray<FHitResult>& Hits, FHitResult& OutBest) -> bool
			{
				bool bFoundAny = false;
				const int32 Count = Hits.Num();
				for (int32 i = 0; i < Count; ++i)
				{
					const FHitResult& Hit = Hits[i];
					AActor* HitActor = Hit.HitObjectHandle.Actor.Get();
					UPrimitiveComponent* Comp = Hit.Component.Get();
					if (HitActor != TargetActor && (!Comp || Comp->GetOwner() != TargetActor))
						continue;

					if (Comp == TargetChar->Mesh)
					{
						OutBest = Hit;
						return true;
					}
					if (!bFoundAny)
					{
						OutBest = Hit;
						bFoundAny = true;
					}
				}
				return bFoundAny;
			};

			FHitResult HitResult{};
			bool bHitTarget = false;
			bool bSynthesized = false;
			const ETraceTypeQuery Channels[2] = { ETraceTypeQuery::TraceTypeQuery1, ETraceTypeQuery::TraceTypeQuery2 };

			for (ETraceTypeQuery Chan : Channels)
			{
				TArray<FHitResult> Hits;
				if (UKismetSystemLibrary::LineTraceMulti(
					GVars.World, TraceStart, TraceEnd, Chan, true, IgnoreActors,
					EDrawDebugTrace::None, &Hits, true, FLinearColor(), FLinearColor(), 0.0f) &&
					PickBestTargetHit(Hits, HitResult))
				{
					bHitTarget = true;
					break;
				}
			}

			if (!bHitTarget)
			{
				for (ETraceTypeQuery Chan : Channels)
				{
					TArray<FHitResult> Hits;
					if (UKismetSystemLibrary::SphereTraceMulti(
						GVars.World, TraceStart, TraceEnd, 15.0f, Chan, false, IgnoreActors,
						EDrawDebugTrace::None, &Hits, true, FLinearColor(), FLinearColor(), 0.0f) &&
						PickBestTargetHit(Hits, HitResult))
					{
						bHitTarget = true;
						break;
					}
				}
			}

			if (!bHitTarget)
			{
				const FVector NegDir(-DirUnit.X, -DirUnit.Y, -DirUnit.Z);
				HitResult = UGameplayStatics::MakeHitResult(
					true, false, 0.5f, static_cast<float>(Dist),
					TargetLocation, TargetLocation, NegDir, NegDir,
					nullptr, TargetChar, TargetChar->Mesh,
					FinalBone, FinalBone, -1, 0, -1,
					MuzzleLocation, TargetLocation);
				bHitTarget = true;
				bSynthesized = true;
			}

			if (bHitTarget)
			{
				HitResult.BoneName = FinalBone;
				HitResult.MyBoneName = FinalBone;

				g_LastSilentAimClientSeed.store(P->Seed, std::memory_order_release);
				g_HasSilentAimClientSeed.store(true, std::memory_order_release);

				const float BaseDmg = (Weapon->Damage > 1.0f) ? Weapon->Damage :
					((Weapon->DefaultDamage > 1.0f) ? Weapon->DefaultDamage : 45.0f);
				TSubclassOf<UDamageType> DmgType = Weapon->DamageType ? Weapon->DamageType : Weapon->DefaultDamageType;

				const char* ModeStr = "Hitscan";
				if (CVars.KindGun)
				{
					ModeStr = "KindGun";
					HitResult.TraceStart.X = MuzzleLocation.X;
					HitResult.TraceStart.Y = MuzzleLocation.Y;
					HitResult.TraceStart.Z = MuzzleLocation.Z;
					HitResult.Distance = static_cast<float>(Dist);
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
					HitResult.TraceStart.X = MuzzleLocation.X;
					HitResult.TraceStart.Y = MuzzleLocation.Y;
					HitResult.TraceStart.Z = MuzzleLocation.Z;
					HitResult.Distance = static_cast<float>(Dist);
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
							const float MaxSafeDmg = CurHp - SafeIncapHp;
							const float SafeDmg = (MaxSafeDmg < BaseDmg) ? MaxSafeDmg : BaseDmg;
							if (SafeDmg >= 0.5f)
							{
								GVars.ReadyOrNotChar->Server_ApplyPointDamage(
									TargetChar, SafeDmg, DirUnit, HitResult,
									GVars.PlayerController, Weapon, DmgType);
							}
						}
					}
				}
				else if (SilentAimSettings.MagicBullet)
				{
					ModeStr = "MagicBullet";
					HitResult.TraceStart.X = MagicSpawnLoc.X;
					HitResult.TraceStart.Y = MagicSpawnLoc.Y;
					HitResult.TraceStart.Z = MagicSpawnLoc.Z;
					HitResult.Distance = static_cast<float>(OffsetCm);
					GVars.ReadyOrNotChar->Server_ApplyPointDamage(
						TargetChar, BaseDmg, DirUnit, HitResult,
						GVars.PlayerController, Weapon, DmgType);
				}
				else
				{
					HitResult.TraceStart.X = MuzzleLocation.X;
					HitResult.TraceStart.Y = MuzzleLocation.Y;
					HitResult.TraceStart.Z = MuzzleLocation.Z;
					HitResult.Distance = static_cast<float>(Dist);
					const float Speed = (Weapon->ProjectileMovementSpeed > 100.0f) ? Weapon->ProjectileMovementSpeed : 80000.0f;
					float FlightTime = static_cast<float>(Dist) / Speed;
					if (FlightTime < 0.001f) FlightTime = 0.001f;
					if (FlightTime > 0.5f) FlightTime = 0.5f;
					Weapon->Server_HitscanHit(
						HitResult, FlightTime, MuzzleLocation,
						static_cast<float>(Dist), 0.0f,
						Weapon->DesiredAmmoType, P->Seed);
				}

				DX12::Log("[SilentAim][Client] hit target=%p bone=%s dist=%.1f seed=%d mode=%s synth=%d",
					(void*)TargetChar,
					bForceBodyBone ? "spine_2" : TextVars.SilentAimBone.c_str(),
					Dist, P->Seed, ModeStr, (int)bSynthesized);
			}
		}

		return;
	}

	if (SilentAimSettings.MagicBullet)
	{
		if (bIsServerOnFire)
		{
			auto* P = static_cast<Params::BaseMagazineWeapon_Server_OnFire*>(FireParams);
			P->SpawnLoc = MagicSpawnLoc;
			P->Direction = AimRot;
		}
		else
		{
			auto* P = static_cast<Params::BaseMagazineWeapon_OnFire*>(FireParams);
			P->SpawnLoc = MagicSpawnLoc;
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
