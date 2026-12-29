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
			bool bIsHeadBone = (TextVars.SilentAimBone == "Head" || TextVars.SilentAimBone == "head" || TextVars.SilentAimBone == "neck_1");
			const int32 HeadBoneCount = TargetChar->HeadBones.Num();
			if (!bIsHeadBone && HeadBoneCount > 0 && HeadBoneCount < 64)
			{
				for (int32 i = 0; i < HeadBoneCount; ++i)
				{
					if (TargetChar->HeadBones[i].ComparisonIndex == BoneName.ComparisonIndex)
					{
						bIsHeadBone = true;
						break;
					}
				}
			}

			FName FinalBone = bForceBodyBone ? UKismetStringLibrary::Conv_StringToName(L"spine_2") : BoneName;
			if (!bForceBodyBone && bIsHeadBone && HeadBoneCount > 0 && HeadBoneCount < 64)
			{
				bool bInHeadBones = false;
				for (int32 i = 0; i < HeadBoneCount; ++i)
				{
					if (TargetChar->HeadBones[i].ComparisonIndex == FinalBone.ComparisonIndex)
					{
						bInHeadBones = true;
						break;
					}
				}
				if (!bInHeadBones)
					FinalBone = TargetChar->HeadBones[0];
			}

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
				if (HitResult.BoneName.ComparisonIndex != FinalBone.ComparisonIndex)
				{
					HitResult.Location.X = TargetLocation.X;
					HitResult.Location.Y = TargetLocation.Y;
					HitResult.Location.Z = TargetLocation.Z;
					HitResult.ImpactPoint.X = TargetLocation.X;
					HitResult.ImpactPoint.Y = TargetLocation.Y;
					HitResult.ImpactPoint.Z = TargetLocation.Z;
				}
				HitResult.BoneName = FinalBone;
				HitResult.MyBoneName = FinalBone;

				g_LastSilentAimClientSeed.store(P->Seed, std::memory_order_release);
				g_HasSilentAimClientSeed.store(true, std::memory_order_release);

				const FAmmoTypeData& Ammo = Weapon->CurrentAmmoType;
				const float AmmoDmg = Ammo.Damage;
				const float WpnDmg = (Weapon->Damage > 1.0f) ? Weapon->Damage : Weapon->DefaultDamage;
				const float BaseDmg = (AmmoDmg > 1.0f) ? AmmoDmg :
					((Weapon->Damage > 1.0f) ? Weapon->Damage :
					((Weapon->DefaultDamage > 1.0f) ? Weapon->DefaultDamage : 45.0f));
				TSubclassOf<UDamageType> DmgType = Ammo.DamageTypeOverride
					? Ammo.DamageTypeOverride
					: (Weapon->DamageType ? Weapon->DamageType : Weapon->DefaultDamageType);

				float BoneMult = 1.0f;
				const std::string& BoneStr = TextVars.SilentAimBone;
				if (bForceBodyBone)
				{
					BoneMult = (Ammo.UpperBodyDamageMultiplier > 0.01f) ? Ammo.UpperBodyDamageMultiplier : 1.0f;
				}
				else if (bIsHeadBone)
				{
					BoneMult = (Ammo.HeadDamageMultiplier > 0.01f) ? Ammo.HeadDamageMultiplier : 5.0f;
				}
				else if (BoneStr == "spine_2" || BoneStr == "spine_3" || BoneStr.rfind("clavicle", 0) == 0)
				{
					BoneMult = (Ammo.UpperBodyDamageMultiplier > 0.01f) ? Ammo.UpperBodyDamageMultiplier : 1.0f;
				}
				else if (BoneStr == "spine_1" || BoneStr == "pelvis")
				{
					BoneMult = (Ammo.LowerBodyDamageMultiplier > 0.01f) ? Ammo.LowerBodyDamageMultiplier : 1.0f;
				}
				else if (BoneStr.rfind("upperarm", 0) == 0 || BoneStr.rfind("lowerarm", 0) == 0)
				{
					BoneMult = (Ammo.ArmDamageMultiplier > 0.01f) ? Ammo.ArmDamageMultiplier : 1.0f;
				}
				else if (BoneStr.rfind("hand", 0) == 0)
				{
					BoneMult = (Ammo.HandDamageMultiplier > 0.01f) ? Ammo.HandDamageMultiplier : 1.0f;
				}
				else if (BoneStr.rfind("thigh", 0) == 0 || BoneStr.rfind("calf", 0) == 0)
				{
					BoneMult = (Ammo.LegDamageMultiplier > 0.01f) ? Ammo.LegDamageMultiplier : 1.0f;
				}
				else if (BoneStr.rfind("foot", 0) == 0)
				{
					BoneMult = (Ammo.FootDamageMultiplier > 0.01f) ? Ammo.FootDamageMultiplier : 1.0f;
				}

				const uint8 Pellets = (Ammo.ProjectileCount > 1 && Ammo.ProjectileCount <= 16) ? Ammo.ProjectileCount : 1;
				float FinalDmgLog = BaseDmg;
				const float TargetHp = TargetChar->GetCurrentHealth();

				const char* ModeStr = "Hitscan";
				if (CVars.KindGun)
				{
					ModeStr = "KindGun";
					FinalDmgLog = 1.0f;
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
						float KindDmg = 35.0f;
						TSubclassOf<UDamageType> KindDmgType = Cheats::ResolveKindGunClientDamage(TargetChar, &KindDmg);
						FinalDmgLog = KindDmg;
						GVars.ReadyOrNotChar->Server_ApplyPointDamage(
							TargetChar, KindDmg, DirUnit, HitResult,
							GVars.PlayerController, Weapon, KindDmgType);
					}
				}
				else if (CVars.NonLethalBullets)
				{
					ModeStr = "NonLethal";
					FinalDmgLog = 0.0f;
					HitResult.TraceStart.X = MuzzleLocation.X;
					HitResult.TraceStart.Y = MuzzleLocation.Y;
					HitResult.TraceStart.Z = MuzzleLocation.Z;
					HitResult.Distance = static_cast<float>(Dist);
					if (!TargetChar->IsDeadOrUnconscious() && !TargetChar->IsIncapacitated())
					{
						float MaxHp = 0.0f;
						float IncapMult = 0.0f;
						if (TargetChar->CharacterHealth && !IsBadReadPtr(TargetChar->CharacterHealth, sizeof(void*)))
						{
							MaxHp = TargetChar->CharacterHealth->MaxResource;
							IncapMult = TargetChar->CharacterHealth->IncapacitationHealthMultiplier;
						}
						const float Threshold = (IncapMult > 1.0f && MaxHp > 0.0f) ? (MaxHp / IncapMult) : 15.0f;
						const float SafeIncapHp = (Threshold > 6.0f) ? (Threshold * 0.5f) : 2.0f;
						if (TargetHp > SafeIncapHp + 1.0f)
						{
							const float MaxSafeDmg = TargetHp - SafeIncapHp;
							const float SafeDmg = (MaxSafeDmg < BaseDmg) ? MaxSafeDmg : BaseDmg;
							if (SafeDmg >= 0.5f)
							{
								FinalDmgLog = SafeDmg;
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
					float MagicDmg = BaseDmg * BoneMult * static_cast<float>(Pellets);
					if (!bForceBodyBone && bIsHeadBone && AmmoDmg <= 1.0f && MagicDmg < 220.0f)
						MagicDmg = 220.0f;
					FinalDmgLog = MagicDmg;
					HitResult.TraceStart.X = MagicSpawnLoc.X;
					HitResult.TraceStart.Y = MagicSpawnLoc.Y;
					HitResult.TraceStart.Z = MagicSpawnLoc.Z;
					HitResult.Distance = static_cast<float>(OffsetCm);
					GVars.ReadyOrNotChar->Server_ApplyPointDamage(
						TargetChar, MagicDmg, DirUnit, HitResult,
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

				DX12::Log("[SilentAim][Client] hit target=%p bone=%s hp=%.1f ammoDmg=%.1f wpnDmg=%.1f mult=%.2f pellets=%u finalDmg=%.1f dist=%.1f seed=%d mode=%s synth=%d",
					(void*)TargetChar,
					bForceBodyBone ? "spine_2" : TextVars.SilentAimBone.c_str(),
					TargetHp, AmmoDmg, WpnDmg, BoneMult, (unsigned)Pellets, FinalDmgLog,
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
