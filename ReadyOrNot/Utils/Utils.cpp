#include "pch.h"
#include "Hooks/DX12Backend.hpp"

namespace
{
	struct CachedObjectiveHint
	{
		bool bIsSuspectObjective = false;
		bool bIsCivilianObjective = false;
		FName Tag{};
		std::string TagLower;
		std::string ObjectiveNameLower;
		std::vector<std::string> MatchTokens;
	};

	struct MeshFingerprint
	{
		FGuid Guid{};
		bool bHasUniqueGuid = false;
		FName BodyAsset{};
		FName HeadAsset{};
		bool bHasUniquePair = false;
		ETeamType Team = ETeamType::TT_NONE;
		std::string UniqueSpeechHandle;
	};

	struct RawRowHandle
	{
		UDataTable* Table = nullptr;
		FName RowName{};
		FName SourceTag{};
		bool bMatchedTag = false;
	};

	struct RawMeshEntry
	{
		FGuid Guid{};
		FName BodyAsset{};
		FName HeadAsset{};
		char SpeechHandle[128]{};
	};

	struct RawAIRowInfo
	{
		FName RowName{};
		ETeamType Team = ETeamType::TT_NONE;
		bool bIsUnique = false;
		bool bTagMatched = false;
		int32 MeshCount = 0;
		RawMeshEntry Meshes[32]{};
	};

	std::mutex g_ObjectivesMutex;
	UWorld* g_ObjectivesWorld = nullptr;
	uint64_t g_LastObjectivesRefreshMs = 0;
	UWorld* g_GObjectsScannedWorld = nullptr;
	std::vector<FName> g_CachedTargetTags;
	std::vector<std::string> g_CachedTargetTagLower;
	std::vector<AActor*> g_CachedTargetActors;
	std::vector<AActor*> g_CachedDataTableActors;
	std::vector<AActor*> g_CachedInferredActors;
	std::vector<CachedObjectiveHint> g_CachedObjectiveHints;
	std::string g_LastObjectivesLogSummary;

	bool IsNonZeroGuid(const FGuid& G)
	{
		return G.A != 0 || G.B != 0 || G.C != 0 || G.D != 0;
	}

	bool GuidsEqual(const FGuid& L, const FGuid& R)
	{
		return L.A == R.A && L.B == R.B && L.C == R.C && L.D == R.D;
	}

	std::string ToLowerAscii(const std::string& S)
	{
		std::string Out;
		Out.reserve(S.size());
		for (unsigned char C : S)
			Out.push_back(static_cast<char>(std::tolower(C)));
		return Out;
	}

	std::string NormalizeTagKey(const std::string& S)
	{
		std::string Out;
		Out.reserve(S.size());
		for (unsigned char C : S)
		{
			if (C == ' ' || C == '_' || C == '-' || C == '\t' || C == '\r' || C == '\n')
				continue;
			Out.push_back(static_cast<char>(std::tolower(C)));
		}
		return Out;
	}

	std::vector<std::string> SplitIdentifierTokens(const std::string& S)
	{
		std::vector<std::string> Tokens;
		std::string Cur;
		auto Flush = [&]()
		{
			if (!Cur.empty())
			{
				Tokens.push_back(std::move(Cur));
				Cur.clear();
			}
		};

		const size_t N = S.size();
		for (size_t i = 0; i < N; ++i)
		{
			const unsigned char C = static_cast<unsigned char>(S[i]);
			if (!std::isalnum(C))
			{
				Flush();
				continue;
			}

			if (!Cur.empty() && std::isupper(C))
			{
				const unsigned char Prev = static_cast<unsigned char>(S[i - 1]);
				const bool bPrevLower = std::islower(Prev) != 0;
				const bool bNextLower = (i + 1 < N) && (std::islower(static_cast<unsigned char>(S[i + 1])) != 0);
				if (bPrevLower || (std::isupper(Prev) && bNextLower))
					Flush();
			}
			Cur.push_back(static_cast<char>(std::tolower(C)));
		}
		Flush();
		return Tokens;
	}

	bool IsStopWord(const std::string& Tok)
	{
		static const char* const kStopWords[] = {
			"arrest", "rescue", "neutralize", "apprehend", "locate", "find",
			"secure", "report", "bring", "order", "chaos", "suspect", "suspects",
			"civilian", "civilians", "target", "targets", "mission", "objective",
			"alive", "dead", "kill", "save", "all", "the", "and", "for", "with",
			"from", "that", "this", "into", "body", "head", "face", "mesh",
			"char", "character", "male", "female", "npc", "default", "base",
			"core", "tower", "ron"
		};
		for (const char* W : kStopWords)
		{
			if (Tok == W)
				return true;
		}
		return false;
	}

	void AddUniqueToken(std::vector<std::string>& List, const std::string& Tok)
	{
		if (Tok.empty())
			return;
		for (const std::string& Existing : List)
		{
			if (Existing == Tok)
				return;
		}
		List.push_back(Tok);
	}

	bool ContainsStringExact(const std::vector<std::string>& List, const std::string& Value)
	{
		for (const std::string& Item : List)
		{
			if (Item == Value)
				return true;
		}
		return false;
	}

	std::vector<std::string> BuildMatchTokens(
		const std::string& TagLower,
		const std::string& ObjNameLower,
		const std::vector<std::string>& MapStopTokens)
	{
		std::vector<std::string> Out;

		auto IsFilteredToken = [&MapStopTokens](const std::string& Tok) -> bool
		{
			return IsStopWord(Tok) || ContainsStringExact(MapStopTokens, Tok);
		};

		if (!TagLower.empty())
		{
			const std::string NormTag = NormalizeTagKey(TagLower);
			if (NormTag.size() >= 3 && !IsFilteredToken(NormTag))
				AddUniqueToken(Out, NormTag);

			if (NormTag == "isvip" || NormTag.rfind("isvip", 0) == 0)
				AddUniqueToken(Out, "vip");
			else if (NormTag == "ishvt" || NormTag.rfind("ishvt", 0) == 0)
				AddUniqueToken(Out, "hvt");
			else if (NormTag == "isboss" || NormTag.rfind("isboss", 0) == 0)
				AddUniqueToken(Out, "boss");

			for (const std::string& Tok : SplitIdentifierTokens(TagLower))
			{
				if (Tok.size() >= 3 && Tok != "is" && !IsFilteredToken(Tok))
					AddUniqueToken(Out, Tok);
			}
		}

		if (!ObjNameLower.empty())
		{
			for (const std::string& Tok : SplitIdentifierTokens(ObjNameLower))
			{
				if (Tok.size() >= 4 && !IsFilteredToken(Tok))
					AddUniqueToken(Out, Tok);
			}
		}

		return Out;
	}

	bool TextMatchesToken(const std::string& Text, const std::string& Token)
	{
		if (Text.empty() || Token.empty())
			return false;

		for (const std::string& Tok : SplitIdentifierTokens(Text))
		{
			if (Tok == Token)
				return true;
		}

		if (Token.size() >= 5)
		{
			const std::string NormText = NormalizeTagKey(Text);
			if (!NormText.empty() && NormText.find(Token) != std::string::npos)
				return true;
		}

		return false;
	}

	bool SafeCopyFStringAsciiRaw(const FString* Str, char* OutBuf, int32 MaxLen)
	{
		if (!OutBuf || MaxLen <= 1)
			return false;
		OutBuf[0] = '\0';
		if (!Str || IsBadReadPtr(Str, sizeof(FString)))
			return false;

		__try
		{
			const int32 Len = Str->Num();
			if (Len <= 1 || Len > 512)
				return false;
			int32 WriteIdx = 0;
			for (int32 i = 0; i < Len - 1 && WriteIdx < MaxLen - 1; ++i)
			{
				const wchar_t Ch = (*Str)[i];
				if (Ch == 0)
					break;
				if (Ch >= 32 && Ch < 127)
					OutBuf[WriteIdx++] = static_cast<char>(Ch);
			}
			OutBuf[WriteIdx] = '\0';
			return WriteIdx > 0;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			OutBuf[0] = '\0';
			return false;
		}
	}

	bool SafeCanReadObjectiveNameRaw(AObjective* Obj)
	{
		if (!Obj || IsBadReadPtr(Obj, sizeof(void*)) || !Obj->VTable)
			return false;

		__try
		{
			auto* TextData = Obj->ObjectiveName.TextData;
			if (!TextData || IsBadReadPtr(TextData, sizeof(FTextImpl::FTextData)))
				return false;
			const int32 Num = TextData->TextSource.Num();
			return Num > 1 && Num < 512;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool SafeCopyNpcReplicatedDescriptorsRaw(
		AReadyOrNotCharacter* Char,
		char* OutSpeech,
		int32 SpeechMax,
		char* OutSpeechHandle,
		int32 HandleMax,
		UObject** OutBodyMesh,
		UObject** OutFaceMesh,
		UObject** OutClass)
	{
		if (OutSpeech && SpeechMax > 0) OutSpeech[0] = '\0';
		if (OutSpeechHandle && HandleMax > 0) OutSpeechHandle[0] = '\0';
		if (OutBodyMesh) *OutBodyMesh = nullptr;
		if (OutFaceMesh) *OutFaceMesh = nullptr;
		if (OutClass) *OutClass = nullptr;
		if (!Char || IsBadReadPtr(Char, sizeof(void*)) || !Char->VTable)
			return false;

		__try
		{
			if (OutSpeech && SpeechMax > 1)
				SafeCopyFStringAsciiRaw(&Char->SpeechCharacterName, OutSpeech, SpeechMax);

			if (OutBodyMesh && Char->Rep_BodyMesh && !IsBadReadPtr(Char->Rep_BodyMesh, sizeof(void*)))
				*OutBodyMesh = Char->Rep_BodyMesh;
			if (OutFaceMesh && Char->Rep_FaceMesh && !IsBadReadPtr(Char->Rep_FaceMesh, sizeof(void*)))
				*OutFaceMesh = Char->Rep_FaceMesh;
			if (OutClass && Char->Class && !IsBadReadPtr(Char->Class, sizeof(void*)))
				*OutClass = Char->Class;

			if (OutSpeechHandle && HandleMax > 1 && Char->IsA(ACyberneticCharacter::StaticClass()))
			{
				auto* CyberChar = static_cast<ACyberneticCharacter*>(Char);
				SafeCopyFStringAsciiRaw(&CyberChar->CharacterMeshData.CharacterSpeechHandle, OutSpeechHandle, HandleMax);
			}
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	std::string SafeGetObjectName(UObject* Obj)
	{
		if (!Obj || IsBadReadPtr(Obj, sizeof(void*)) || !Obj->VTable)
			return "";
		if (!UKismetSystemLibrary::IsValid(Obj))
			return "";
		return Obj->GetName();
	}

	bool SafeReadNeutralizeObjectiveRaw(ANeutralizeSuspectByTag* Obj, FName* OutTag, AActor** OutActor)
	{
		if (OutTag) OutTag->ComparisonIndex = 0;
		if (OutActor) *OutActor = nullptr;
		if (!Obj || IsBadReadPtr(Obj, sizeof(void*)) || !Obj->VTable)
			return false;

		__try
		{
			if (OutTag) *OutTag = Obj->SuspectTag;
			AActor* Target = Obj->suspect;
			if (OutActor && Target && Utils::IsValidActor(Target))
				*OutActor = Target;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool SafeReadRescueObjectiveRaw(ARescueCivilianByTag* Obj, FName* OutTag, AActor** OutActor)
	{
		if (OutTag) OutTag->ComparisonIndex = 0;
		if (OutActor) *OutActor = nullptr;
		if (!Obj || IsBadReadPtr(Obj, sizeof(void*)) || !Obj->VTable)
			return false;

		__try
		{
			if (OutTag) *OutTag = Obj->CivilianTag;
			AActor* Target = Obj->civilian;
			if (OutActor && Target && Utils::IsValidActor(Target))
				*OutActor = Target;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool SafeHasNeutralizeObjectivePtrRaw(AReadyOrNotCharacter* Char)
	{
		if (!Char || IsBadReadPtr(Char, sizeof(void*)) || !Char->VTable)
			return false;

		__try
		{
			ANeutralizeSuspectByTag* NeutObj = Char->NeutralizeSuspectTag;
			return NeutObj != nullptr && Utils::IsValidActor(NeutObj);
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	bool SafeActorMatchesFNamesRaw(AActor* Actor, const FName* Tags, size_t TagCount)
	{
		if (!Actor || !Tags || TagCount == 0 || IsBadReadPtr(Actor, sizeof(void*)) || !Actor->VTable)
			return false;

		__try
		{
			const int32 Num = Actor->Tags.Num();
			if (Num <= 0 || Num > 128)
				return false;
			for (int32 i = 0; i < Num; ++i)
			{
				const FName ActorTag = Actor->Tags[i];
				for (size_t j = 0; j < TagCount; ++j)
				{
					if (ActorTag == Tags[j])
						return true;
				}
			}
			return false;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	void SafeCopyActorTagsRaw(AActor* Actor, FName* OutBuf, int32 MaxCount, int32* OutCount)
	{
		if (!Actor || !OutBuf || !OutCount || *OutCount >= MaxCount)
			return;
		if (IsBadReadPtr(Actor, sizeof(void*)) || !Actor->VTable)
			return;

		__try
		{
			const int32 Num = Actor->Tags.Num();
			if (Num <= 0 || Num > 128)
				return;
			for (int32 i = 0; i < Num && *OutCount < MaxCount; ++i)
			{
				const FName Tag = Actor->Tags[i];
				if (Tag.ComparisonIndex != 0)
					OutBuf[(*OutCount)++] = Tag;
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	void SafeCopyGameplayTagsRaw(AReadyOrNotCharacter* Char, FName* OutBuf, int32 MaxCount, int32* OutCount)
	{
		if (!Char || !OutBuf || !OutCount || *OutCount >= MaxCount)
			return;
		if (IsBadReadPtr(Char, sizeof(void*)) || !Char->VTable)
			return;

		__try
		{
			const TArray<FGameplayTag>& GTags = Char->GameplayTags.GameplayTags;
			const int32 Num = GTags.Num();
			if (Num <= 0 || Num > 128)
				return;
			for (int32 i = 0; i < Num && *OutCount < MaxCount; ++i)
			{
				const FName Tag = GTags[i].TagName;
				if (Tag.ComparisonIndex != 0)
					OutBuf[(*OutCount)++] = Tag;
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	void SafeCopySpawnerTagsRaw(ACyberneticCharacter* CyberChar, FName* OutBuf, int32 MaxCount, int32* OutCount)
	{
		if (!CyberChar || !OutBuf || !OutCount || *OutCount >= MaxCount)
			return;
		if (IsBadReadPtr(CyberChar, sizeof(void*)) || !CyberChar->VTable)
			return;

		__try
		{
			AAISpawn* Spawner = CyberChar->SpawnedFromSpawner;
			if (!Spawner || !Utils::IsValidActor(Spawner))
				return;

			const int32 SpawnerTagCount = Spawner->Tags.Num();
			if (SpawnerTagCount > 0 && SpawnerTagCount <= 128)
			{
				for (int32 i = 0; i < SpawnerTagCount && *OutCount < MaxCount; ++i)
				{
					const FName Tag = Spawner->Tags[i];
					if (Tag.ComparisonIndex != 0)
						OutBuf[(*OutCount)++] = Tag;
				}
			}

			const int32 SpawnArrayCount = Spawner->SpawnArray.Num();
			if (SpawnArrayCount > 0 && SpawnArrayCount <= 64 &&
				(Spawner->SpawnedCharacter == CyberChar || SpawnArrayCount == 1))
			{
				for (int32 s = 0; s < SpawnArrayCount && *OutCount < MaxCount; ++s)
				{
					const TArray<FName>& WithTags = Spawner->SpawnArray[s].SpawnWithTags;
					const int32 NumWith = WithTags.Num();
					if (NumWith <= 0 || NumWith > 64)
						continue;
					for (int32 t = 0; t < NumWith && *OutCount < MaxCount; ++t)
					{
						const FName Tag = WithTags[t];
						if (Tag.ComparisonIndex != 0)
							OutBuf[(*OutCount)++] = Tag;
					}
				}
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	bool SafeCopySpeechNameRaw(AReadyOrNotCharacter* Char, char* OutBuf, int32 MaxLen)
	{
		if (!OutBuf || MaxLen <= 1)
			return false;
		OutBuf[0] = '\0';
		if (!Char || IsBadReadPtr(Char, sizeof(void*)) || !Char->VTable)
			return false;

		__try
		{
			const int32 Len = Char->SpeechCharacterName.Num();
			if (Len <= 1 || Len > 256)
				return false;
			int32 WriteIdx = 0;
			for (int32 i = 0; i < Len - 1 && WriteIdx < MaxLen - 1; ++i)
			{
				const wchar_t Ch = Char->SpeechCharacterName[i];
				if (Ch == 0)
					break;
				if (Ch >= 32 && Ch < 127)
					OutBuf[WriteIdx++] = static_cast<char>(Ch);
			}
			OutBuf[WriteIdx] = '\0';
			return WriteIdx > 0;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			OutBuf[0] = '\0';
			return false;
		}
	}

	void SafeReadObjectiveTagAndActorRaw(AObjective* Obj, bool* OutIsNeut, bool* OutIsRescue, FName* OutTag, AActor** OutActor)
	{
		if (OutIsNeut) *OutIsNeut = false;
		if (OutIsRescue) *OutIsRescue = false;
		if (OutTag) OutTag->ComparisonIndex = 0;
		if (OutActor) *OutActor = nullptr;
		if (!Obj || !Utils::IsValidActor(Obj))
			return;

		if (Obj->IsA(ANeutralizeSuspectByTag::StaticClass()))
		{
			if (OutIsNeut) *OutIsNeut = true;
			SafeReadNeutralizeObjectiveRaw(static_cast<ANeutralizeSuspectByTag*>(Obj), OutTag, OutActor);
		}
		else if (Obj->IsA(ARescueCivilianByTag::StaticClass()))
		{
			if (OutIsRescue) *OutIsRescue = true;
			SafeReadRescueObjectiveRaw(static_cast<ARescueCivilianByTag*>(Obj), OutTag, OutActor);
		}
	}

	bool ActorMatchesStrongTagSources(
		AActor* Actor,
		AReadyOrNotCharacter* Char,
		const std::vector<FName>& Tags,
		const std::vector<std::string>& TagLower)
	{
		if (!Actor || Tags.empty())
			return false;

		if (SafeActorMatchesFNamesRaw(Actor, Tags.data(), Tags.size()))
			return true;

		FName CollectedTags[64];
		int32 TagCount = 0;
		SafeCopyActorTagsRaw(Actor, CollectedTags, 64, &TagCount);
		if (Char)
			SafeCopyGameplayTagsRaw(Char, CollectedTags, 64, &TagCount);
		if (Actor->IsA(ACyberneticCharacter::StaticClass()))
			SafeCopySpawnerTagsRaw(static_cast<ACyberneticCharacter*>(Actor), CollectedTags, 64, &TagCount);

		for (int32 i = 0; i < TagCount; ++i)
		{
			const FName Candidate = CollectedTags[i];
			for (const FName& TargetTag : Tags)
			{
				if (Candidate == TargetTag)
					return true;
			}

			const std::string LowerCand = ToLowerAscii(Candidate.ToString());
			if (LowerCand.empty())
				continue;
			for (const std::string& TargetLower : TagLower)
			{
				if (TargetLower.empty())
					continue;
				if (LowerCand == TargetLower)
					return true;
				if (LowerCand.size() > TargetLower.size() + 1 &&
					LowerCand[LowerCand.size() - TargetLower.size() - 1] == '.' &&
					LowerCand.compare(LowerCand.size() - TargetLower.size(), TargetLower.size(), TargetLower) == 0)
				{
					return true;
				}
			}
		}
		return false;
	}

	void SafeInspectRosterSpawnerRaw(
		ARosterScenarioSpawner* Spawner,
		const FName* TargetTags,
		size_t TargetTagCount,
		RawRowHandle* OutHandles,
		int32 MaxHandles,
		int32* OutCount)
	{
		if (!Spawner || !OutHandles || !OutCount || *OutCount >= MaxHandles)
			return;
		if (IsBadReadPtr(Spawner, sizeof(void*)) || !Spawner->VTable)
			return;

		__try
		{
			const TArray<FObjectiveSpawn>& Objs = Spawner->Objectives;
			const int32 Num = Objs.Num();
			if (Num <= 0 || Num > 128)
				return;

			for (int32 i = 0; i < Num && *OutCount < MaxHandles; ++i)
			{
				const FObjectiveSpawn& Obj = Objs[i];
				UDataTable* Table = Obj.Type.DataTable;
				if (!Table || IsBadReadPtr(Table, sizeof(void*)))
					continue;

				bool bMatched = false;
				for (size_t t = 0; t < TargetTagCount; ++t)
				{
					if (Obj.Tag == TargetTags[t])
					{
						bMatched = true;
						break;
					}
				}

				RawRowHandle& H = OutHandles[(*OutCount)++];
				H.Table = Table;
				H.RowName = Obj.Type.RowName;
				H.SourceTag = Obj.Tag;
				H.bMatchedTag = bMatched;
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	void SafeInspectAISpawnRaw(
		AAISpawn* AiSpawn,
		const FName* TargetTags,
		size_t TargetTagCount,
		RawRowHandle* OutHandles,
		int32 MaxHandles,
		int32* OutCount)
	{
		if (!AiSpawn || !OutHandles || !OutCount || *OutCount >= MaxHandles)
			return;
		if (IsBadReadPtr(AiSpawn, sizeof(void*)) || !AiSpawn->VTable)
			return;

		__try
		{
			bool bSpawnerTagMatched = false;
			FName MatchedTag{};
			const int32 SpawnerTagCount = AiSpawn->Tags.Num();
			if (SpawnerTagCount > 0 && SpawnerTagCount <= 128)
			{
				for (int32 i = 0; i < SpawnerTagCount && !bSpawnerTagMatched; ++i)
				{
					const FName STag = AiSpawn->Tags[i];
					for (size_t t = 0; t < TargetTagCount; ++t)
					{
						if (STag == TargetTags[t])
						{
							bSpawnerTagMatched = true;
							MatchedTag = STag;
							break;
						}
					}
				}
			}

			const TArray<FSpawnData>& Arr = AiSpawn->SpawnArray;
			const int32 Num = Arr.Num();
			if (Num <= 0 || Num > 128)
				return;

			for (int32 i = 0; i < Num && *OutCount < MaxHandles; ++i)
			{
				const FSpawnData& Sd = Arr[i];
				UDataTable* Table = Sd.SpawnedAI.DataTable;
				if (!Table || IsBadReadPtr(Table, sizeof(void*)))
					continue;

				bool bMatched = bSpawnerTagMatched;
				FName SrcTag = MatchedTag;
				if (!bMatched)
				{
					const int32 WithTagCount = Sd.SpawnWithTags.Num();
					if (WithTagCount > 0 && WithTagCount <= 64)
					{
						for (int32 k = 0; k < WithTagCount && !bMatched; ++k)
						{
							const FName WTag = Sd.SpawnWithTags[k];
							for (size_t t = 0; t < TargetTagCount; ++t)
							{
								if (WTag == TargetTags[t])
								{
									bMatched = true;
									SrcTag = WTag;
									break;
								}
							}
						}
					}
				}

				RawRowHandle& H = OutHandles[(*OutCount)++];
				H.Table = Table;
				H.RowName = Sd.SpawnedAI.RowName;
				H.SourceTag = SrcTag;
				H.bMatchedTag = bMatched;
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	bool SafeGetDataTableRowStructNameRaw(UDataTable* Table, FName* OutStructName)
	{
		if (OutStructName) OutStructName->ComparisonIndex = 0;
		if (!Table || IsBadReadPtr(Table, sizeof(void*)) || !Table->VTable)
			return false;

		__try
		{
			UScriptStruct* RowStruct = Table->RowStruct;
			if (!RowStruct || IsBadReadPtr(RowStruct, sizeof(void*)) || !RowStruct->VTable)
				return false;
			if (OutStructName) *OutStructName = RowStruct->Name;
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}

	void SafeScanGObjectsAIDataTablesRaw(UDataTable** OutTables, int32 MaxTables, int32* OutCount)
	{
		if (!OutTables || !OutCount || *OutCount >= MaxTables)
			return;

		__try
		{
			UClass* DataTableClass = UDataTable::StaticClass();
			if (!DataTableClass)
				return;

			const int32 Total = UObject::GObjects->Num();
			if (Total <= 0 || Total > 2000000)
				return;

			for (int32 i = 0; i < Total && *OutCount < MaxTables; ++i)
			{
				UObject* Obj = UObject::GObjects->GetByIndex(i);
				if (!Obj || IsBadReadPtr(Obj, sizeof(void*)) || !Obj->VTable || !Obj->Class)
					continue;
				if (!Obj->IsA(DataTableClass))
					continue;
				OutTables[(*OutCount)++] = static_cast<UDataTable*>(Obj);
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	void SafeExtractDataTableRowsRaw(
		UDataTable* Table,
		const FName* TargetTags,
		size_t TargetTagCount,
		const FName* ExplicitTargetRows,
		size_t ExplicitRowCount,
		RawAIRowInfo* OutRows,
		int32 MaxRows,
		int32* OutRowCount)
	{
		if (!Table || !OutRows || !OutRowCount || *OutRowCount >= MaxRows)
			return;
		if (IsBadReadPtr(Table, sizeof(void*)) || !Table->VTable)
			return;

		__try
		{
			const int32 Allocated = Table->RowMap.NumAllocated();
			if (Allocated <= 0 || Allocated > 4096)
				return;

			for (int32 i = 0; i < Allocated && *OutRowCount < MaxRows; ++i)
			{
				if (!Table->RowMap.IsValidIndex(i))
					continue;

				const FName RowName = Table->RowMap[i].Key();
				const uint8* RowPtr = Table->RowMap[i].Value();
				if (!RowPtr || IsBadReadPtr(RowPtr, sizeof(FAIDataLookupTable)))
					continue;

				const auto* Row = reinterpret_cast<const FAIDataLookupTable*>(RowPtr);

				bool bMatched = false;
				for (size_t e = 0; e < ExplicitRowCount && !bMatched; ++e)
				{
					if (RowName == ExplicitTargetRows[e])
						bMatched = true;
				}
				for (size_t t = 0; t < TargetTagCount && !bMatched; ++t)
				{
					if (RowName == TargetTags[t])
						bMatched = true;
				}
				if (!bMatched)
				{
					const int32 TagNum = Row->Tags.Num();
					if (TagNum > 0 && TagNum <= 64)
					{
						for (int32 k = 0; k < TagNum && !bMatched; ++k)
						{
							const FName RTag = Row->Tags[k];
							for (size_t t = 0; t < TargetTagCount; ++t)
							{
								if (RTag == TargetTags[t])
								{
									bMatched = true;
									break;
								}
							}
						}
					}
				}

				RawAIRowInfo& Dst = OutRows[(*OutRowCount)++];
				Dst.RowName = RowName;
				Dst.Team = Row->SpawningTeamType;
				Dst.bIsUnique = Row->bIsUnique;
				Dst.bTagMatched = bMatched;
				Dst.MeshCount = 0;

				const int32 MeshNum = Row->RandomCharacterMesh.Num();
				if (MeshNum > 0 && MeshNum <= 256)
				{
					for (int32 m = 0; m < MeshNum && Dst.MeshCount < 32; ++m)
					{
						const FCharacterMesh& SrcMesh = Row->RandomCharacterMesh[m];
						RawMeshEntry& M = Dst.Meshes[Dst.MeshCount++];
						M.Guid = SrcMesh.Guid;
						M.BodyAsset = SrcMesh.Body.ObjectID.AssetPath.AssetName;
						M.HeadAsset = SrcMesh.Head.ObjectID.AssetPath.AssetName;
						M.SpeechHandle[0] = '\0';
						SafeCopyFStringAsciiRaw(&SrcMesh.CharacterSpeechHandle, M.SpeechHandle, static_cast<int32>(sizeof(M.SpeechHandle)));
					}
				}
			}
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
		}
	}

	bool SafeReadNpcMeshFingerprintRaw(
		ACyberneticCharacter* CyberChar,
		FGuid* OutGuid,
		FName* OutBody1,
		FName* OutHead1,
		FName* OutBody2,
		FName* OutHead2,
		char* OutSpeechHandle,
		int32 HandleMax)
	{
		if (OutGuid) { OutGuid->A = OutGuid->B = OutGuid->C = OutGuid->D = 0; }
		if (OutBody1) OutBody1->ComparisonIndex = 0;
		if (OutHead1) OutHead1->ComparisonIndex = 0;
		if (OutBody2) OutBody2->ComparisonIndex = 0;
		if (OutHead2) OutHead2->ComparisonIndex = 0;
		if (OutSpeechHandle && HandleMax > 0) OutSpeechHandle[0] = '\0';
		if (!CyberChar || IsBadReadPtr(CyberChar, sizeof(void*)) || !CyberChar->VTable)
			return false;

		__try
		{
			if (OutGuid) *OutGuid = CyberChar->CharacterMeshData.Guid;
			if (OutBody1) *OutBody1 = CyberChar->CharacterMeshData.Body.ObjectID.AssetPath.AssetName;
			if (OutHead1) *OutHead1 = CyberChar->CharacterMeshData.Head.ObjectID.AssetPath.AssetName;
			if (OutBody2 && CyberChar->Rep_BodyMesh && !IsBadReadPtr(CyberChar->Rep_BodyMesh, sizeof(void*)))
				*OutBody2 = CyberChar->Rep_BodyMesh->Name;
			if (OutHead2 && CyberChar->Rep_FaceMesh && !IsBadReadPtr(CyberChar->Rep_FaceMesh, sizeof(void*)))
				*OutHead2 = CyberChar->Rep_FaceMesh->Name;
			if (OutSpeechHandle && HandleMax > 1)
				SafeCopyFStringAsciiRaw(&CyberChar->CharacterMeshData.CharacterSpeechHandle, OutSpeechHandle, HandleMax);
			return true;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return false;
		}
	}
}

UWorld* Utils::GetWorldSafe() 
{
    UWorld* World = UWorld::GetWorld();
    if (World && World->VTable) return World;

    UEngine* Engine = UEngine::GetEngine();
    if (!Engine) return nullptr;

    UGameViewportClient* Viewport = Engine->GameViewport;
    if (!Viewport) return nullptr;

    World = Viewport->World;
    if (!World || !World->VTable) return nullptr;

    return World;
}


APlayerController* Utils::GetPlayerController()
{
	UWorld* World = GetWorldSafe();
	if (!World) return nullptr;

	UGameInstance* GameInstance = World->OwningGameInstance;
	if (!GameInstance) return nullptr;

	if (GameInstance->LocalPlayers.Num() <= 0) return nullptr;

	ULocalPlayer* LocalPlayer = GameInstance->LocalPlayers[0];
	if (!LocalPlayer) return nullptr;

	APlayerController* PlayerController = LocalPlayer->PlayerController;
	if (!PlayerController || !Utils::IsValidActor(PlayerController)) return nullptr;

	return PlayerController;
}

unsigned Utils::ConvertImVec4toU32(ImVec4 Color)
{
    return IM_COL32((int)(Color.x * 255.0f), (int)(Color.y * 255.0f), (int)(Color.z * 255.0f), (int)(Color.w * 255.0f));
}

std::vector<AActor*> Utils::GetActorsSnapshot()
{
    static std::mutex SnapshotMutex;
    static std::vector<AActor*> Snapshot;
    static UWorld* SnapshotWorld = nullptr;
    static std::chrono::steady_clock::time_point LastRefresh;

    std::lock_guard<std::mutex> Lock(SnapshotMutex);

    const auto Now = std::chrono::steady_clock::now();
    const bool bWorldChanged = SnapshotWorld != GVars.World;
    const bool bExpired = std::chrono::duration_cast<std::chrono::milliseconds>(Now - LastRefresh).count() >= 100;

    if (!bWorldChanged && !bExpired)
        return Snapshot;

    SnapshotWorld = GVars.World;
    LastRefresh = Now;
    Snapshot.clear();

    if (!GVars.World || !GVars.World->VTable)
        return Snapshot;

    TArray<ULevel*>& Levels = GVars.World->Levels;
    if (Levels.Num() <= 0 || Levels.Num() > 4096)
        return Snapshot;

    for (int l = 0; l < Levels.Num(); l++)
    {
        ULevel* Level = Levels[l];
        if (!Level || !Level->VTable) continue;

        const int32 ActorCount = Level->Actors.Num();
        if (ActorCount <= 0 || ActorCount > 100000) continue;

        for (int i = 0; i < ActorCount; i++)
        {
            AActor* Actor = Level->Actors[i];
            if (Actor) Snapshot.push_back(Actor);
        }
    }

    return Snapshot;
}

std::vector<AActor*> Utils::GetAllActors()
{
    return GetActorsSnapshot();
}

void Utils::PrintActors(const char* Exclude)
{
    if (!GVars.World || !GVars.World->VTable) return;
	for (AActor* Actor : GetActorsSnapshot())
	{
		if (!Utils::IsValidActor(Actor)) continue;
		if (Exclude && Actor->GetName().find(Exclude) != std::string::npos)
			continue;

		printf("Actor: %s - Class: %s\n", Actor->GetName().c_str(), Actor->Class->Name.ToString().c_str());
	}
}

FRotator Utils::VectorToRotation(const FVector& Vec)
{
    FRotator Rot;
    Rot.Yaw = std::atan2(Vec.Y, Vec.X) * (180.0 / std::numbers::pi);
    Rot.Pitch = std::atan2(Vec.Z, std::sqrt(Vec.X * Vec.X + Vec.Y * Vec.Y)) * (180.0 / std::numbers::pi);
    Rot.Roll = 0.0;
    return Rot;
}

FVector Utils::FRotatorToVector(const FRotator& Rot)
{
    double PitchRad = Rot.Pitch * (std::numbers::pi / 180.0);
    double YawRad = Rot.Yaw * (std::numbers::pi / 180.0);

    double CP = cos(PitchRad);
    double SP = sin(PitchRad);
    double CY = cos(YawRad);
    double SY = sin(YawRad);

    return FVector(
        CP * CY,   // X
        CP * SY,   // Y
        SP         // Z
    ).GetNormalized(); // normalize just in case
}

PlayerCheatData& Utils::GetPlayerCheats(APlayerCharacter* Player)
{
    return PlayerCheatMap[Player];
}

bool Utils::IsValidActor(AActor* Actor)
{
    if (!Actor || IsBadReadPtr(Actor, sizeof(void*))) return false;
    if (!Actor->VTable) return false;
    if (!Actor->Class) return false;
    if (Actor->bActorIsBeingDestroyed) return false;
    if (!Actor->RootComponent) return false;
    return true;
}


float Utils::GetFOVFromScreenCoords(const ImVec2& ScreenLocation)
{
    ImVec2 ScreenCenter(GVars.ScreenSize.x / 2.0f, GVars.ScreenSize.y / 2.0f);

    float DeltaX = ScreenLocation.x - ScreenCenter.x;
    float DeltaY = ScreenLocation.y - ScreenCenter.y;

    return std::sqrt(DeltaX * DeltaX + DeltaY * DeltaY);
}

ImVec2 Utils::FVector2DToImVec2(FVector2D Vector)
{
	return ImVec2((float)Vector.X, (float)Vector.Y);
}

FRotator Utils::GetRotationToTarget(const FVector& Start, const FVector& Target)
{
    FVector Delta = Target - Start;
    Delta.Normalize(); // Important for safe calculations

    FRotator Rotation;
    Rotation.Pitch = std::atan2(Delta.Z, std::sqrt(Delta.X * Delta.X + Delta.Y * Delta.Y)) * (180.0f / std::numbers::pi);
    Rotation.Yaw = std::atan2(Delta.Y, Delta.X) * (180.0f / std::numbers::pi);
    Rotation.Roll = 0.0f;

    return Rotation;
}

FVector2D Utils::ImVec2ToFVector2D(ImVec2 Vector)
{
	return FVector2D(Vector.x, Vector.y);
}

AActor* Utils::GetBestTarget(APlayerController* ViewPoint, bool TargetCivs, bool TargetArrested, bool TargetSurrendered, bool TargetDead, float MaxFOV, bool RequiresLOS, std::string TargetBone, bool TargetAll, bool ExcludeTargetSuspects)
{
    if (Utils::bIsLoading || !GVars.World || !GVars.World->VTable) return nullptr;
    if (!GVars.Level || !GVars.GameState || !ViewPoint || !ViewPoint->PlayerCameraManager) return nullptr;

    static std::string CachedBoneString = "";
    static FName CachedBoneName;
    if (CachedBoneString != TargetBone) {
        std::wstring WideString = UtfN::StringToWString(TargetBone);
        CachedBoneName = UKismetStringLibrary::Conv_StringToName(WideString.c_str());
        CachedBoneString = TargetBone;
    }

    AActor* BestTarget = nullptr;
    float BestFOV = MaxFOV;

    FVector CameraLocation = ViewPoint->PlayerCameraManager->CameraCachePrivate.POV.Location;
    FVector2D ViewportSize = Utils::ImVec2ToFVector2D(GVars.ScreenSize);
    FVector2D ViewportCenter = ViewportSize / 2.0;
    float MaxFOVNormalized = MaxFOV / 90.0f;

    const std::vector<AActor*> ActorsSafe = GetActorsSnapshot();

    for (AActor* Actor : ActorsSafe)
    {
        if (!Actor || !Utils::IsValidActor(Actor))
            continue;

        if (!Actor->IsA(AReadyOrNotCharacter::StaticClass()))
            continue;

        AReadyOrNotCharacter* ReadyOrNotChar = reinterpret_cast<AReadyOrNotCharacter*>(Actor);
        if (!ReadyOrNotChar || ReadyOrNotChar == GVars.ReadyOrNotChar)
            continue;

        if (!TargetAll)
        {
            bool bIsCivilian = ReadyOrNotChar->IsCivilian();
            bool bIsSuspect = ReadyOrNotChar->IsSuspect();
            if (!(bIsSuspect || (bIsCivilian && TargetCivs)))
                continue;
        }

        if (!TargetDead && (ReadyOrNotChar->IsDeadOrUnconscious() || ReadyOrNotChar->IsIncapacitated()))
            continue;
        if (!TargetArrested && ReadyOrNotChar->IsArrested())
            continue;
        if (!TargetSurrendered && ReadyOrNotChar->IsSurrendered())
            continue;

        // Skip mission target NPCs (suspects or civilians) if exclusion is enabled
        if (ExcludeTargetSuspects && Utils::IsMissionTarget(Actor))
            continue;

        // Ensure Mesh is valid before proceeding
        if (!ReadyOrNotChar->Mesh)
            continue;

        // 1. Quick Distance Check (optional but good)
        FVector ActorLoc = ReadyOrNotChar->K2_GetActorLocation();
        if (CameraLocation.GetDistanceTo(ActorLoc) > 15000.0f) // 150 meters
            continue;

        // 2. Project to screen first (cheaper than BoneTransform + LOS)
        FVector2D ScreenLocation;
        if (!ViewPoint->ProjectWorldLocationToScreen(ActorLoc, &ScreenLocation, true))
            continue;

        FVector2D Delta = ScreenLocation - ViewportCenter;
        float DeltaLength = sqrtf((float)Delta.X * (float)Delta.X + (float)Delta.Y * (float)Delta.Y);
        float NormalizedOffset = DeltaLength / ((float)ViewportSize.Y * 0.5f);

        
        // If not even close to the FOV circle, skip
        if (NormalizedOffset > MaxFOVNormalized * 2.0f) 
            continue;

        // 3. Now get the actual bone location
        FVector BoneLocation = ReadyOrNotChar->Mesh->GetBoneTransform(CachedBoneName, ERelativeTransformSpace::RTS_World).Translation;

        // 4. LOS Check is the most expensive, do it last
        if (RequiresLOS)
        {
            TArray<AActor*> IgnoreActors;
            IgnoreActors.Add(GVars.ReadyOrNotChar);

            FHitResult HitResult;
            bool bHit = UKismetSystemLibrary::LineTraceSingle(
                GVars.World,
                CameraLocation,
                BoneLocation,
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

            AActor* HitActor = (HitResult.bBlockingHit && HitResult.Component.Get()) ? HitResult.Component->GetOwner() : nullptr;
            bool bHasLOS = !HitResult.bBlockingHit || HitActor == ReadyOrNotChar;
            if (!bHasLOS)
                continue;
        }

        // Recalculate precise FOV with bone location
        if (ViewPoint->ProjectWorldLocationToScreen(BoneLocation, &ScreenLocation, true))
        {
            Delta = ScreenLocation - ViewportCenter;
            DeltaLength = sqrtf((float)Delta.X * (float)Delta.X + (float)Delta.Y * (float)Delta.Y);
            NormalizedOffset = DeltaLength / ((float)ViewportSize.Y * 0.5f);

            float FOV = NormalizedOffset * 90.0f;

            if (NormalizedOffset < MaxFOVNormalized && FOV < BestFOV)
            {
                BestFOV = FOV;
                BestTarget = Actor;
            }
        }
    }
    return BestTarget;
}

void Utils::DrawFOV(float MaxFOV, float Thickness = 1.0f)
{
    FVector2D ViewportSize = Utils::ImVec2ToFVector2D(GVars.ScreenSize);
    FVector2D Center = ViewportSize * 0.5f;

    float MaxFOVNormalized = MaxFOV / 90.0f;
    float RadiusPixels = MaxFOVNormalized * ((float)ViewportSize.Y * 0.5f);

    // Draw using ImGui (pixel radius)
    ImGui::GetBackgroundDrawList()->AddCircle(ImVec2(Center.X, Center.Y), RadiusPixels, IM_COL32(255, 0, 0, 255), 64, Thickness);
}

void Utils::DrawSnapLine(FVector TargetPos, float Thickness = 2.0f)
{
    FVector2D ScreenPos;

    if (!GVars.PlayerController->ProjectWorldLocationToScreen(TargetPos, &ScreenPos, true))
        return;

    ImGui::GetBackgroundDrawList()->AddLine(ImVec2(GVars.ScreenSize.x / 2.0f, GVars.ScreenSize.y / 2.0f), ImVec2((float)ScreenPos.X, (float)ScreenPos.Y), IM_COL32(255, 255, 255, 255), Thickness);
    ImGui::GetBackgroundDrawList()->AddCircleFilled(ImVec2((float)ScreenPos.X, (float)ScreenPos.Y), 2.0f, IM_COL32(0, 255, 0, 255));

}

void Utils::Error(std::string msg)
{
    printf("[Error] %s\n", msg.c_str());
}

void Utils::ClearObjectivesCache()
{
    std::lock_guard<std::mutex> Lock(g_ObjectivesMutex);
    g_CachedTargetTags.clear();
    g_CachedTargetTagLower.clear();
    g_CachedTargetActors.clear();
    g_CachedDataTableActors.clear();
    g_CachedInferredActors.clear();
    g_CachedObjectiveHints.clear();
    CachedSuspectTagNames.clear();
    g_LastObjectivesLogSummary.clear();
    g_ObjectivesWorld = nullptr;
    g_LastObjectivesRefreshMs = 0;
    g_GObjectsScannedWorld = nullptr;
}

bool Utils::IsMissionTarget(AActor* Actor)
{
    if (!Actor || !Utils::IsValidActor(Actor))
        return false;

    if (Actor->IsA(ASWATCharacter::StaticClass()) || Actor->IsA(APlayerCharacter::StaticClass()))
        return false;

    std::vector<AActor*> CachedActors;
    std::vector<AActor*> CachedDataTable;
    std::vector<AActor*> CachedInferred;
    std::vector<FName> CachedTags;
    std::vector<std::string> CachedTagLower;
    {
        std::lock_guard<std::mutex> Lock(g_ObjectivesMutex);
        CachedActors = g_CachedTargetActors;
        CachedDataTable = g_CachedDataTableActors;
        CachedInferred = g_CachedInferredActors;
        CachedTags = g_CachedTargetTags;
        CachedTagLower = g_CachedTargetTagLower;
    }

    // 1. Direct actor pointer match, DataTable fingerprint match, or uniqueness-validated inference
    for (AActor* TargetPtr : CachedActors)
    {
        if (TargetPtr == Actor)
            return true;
    }
    for (AActor* DtPtr : CachedDataTable)
    {
        if (DtPtr == Actor)
            return true;
    }
    for (AActor* InferredPtr : CachedInferred)
    {
        if (InferredPtr == Actor)
            return true;
    }

    // 2. Character-side back-pointer to ANeutralizeSuspectByTag
    AReadyOrNotCharacter* Char = nullptr;
    if (Actor->IsA(AReadyOrNotCharacter::StaticClass()))
    {
        Char = static_cast<AReadyOrNotCharacter*>(Actor);
        if (SafeHasNeutralizeObjectivePtrRaw(Char))
            return true;
    }

    // 3 & 4. Strong tag sources (Actor->Tags, GameplayTags, Spawner tags + SpawnWithTags)
    return ActorMatchesStrongTagSources(Actor, Char, CachedTags, CachedTagLower);
}

bool Utils::IsTargetSuspect(AActor* Actor)
{
    return Utils::IsMissionTarget(Actor);
}

void Utils::CacheObjectives(bool bForce)
{
    if (!GVars.World || !GVars.GameState || Utils::bIsLoading.load())
        return;

    const uint64_t NowMs = GetTickCount64();
    {
        std::lock_guard<std::mutex> Lock(g_ObjectivesMutex);
        if (!bForce && g_ObjectivesWorld == GVars.World &&
            g_LastObjectivesRefreshMs != 0 && (NowMs - g_LastObjectivesRefreshMs) < 1000)
        {
            return;
        }
    }

    std::vector<AObjective*> AllObjectives;
    auto AddUniqueObj = [&AllObjectives](AObjective* Obj)
    {
        if (!Obj || !Utils::IsValidActor(Obj))
            return;
        for (AObjective* Existing : AllObjectives)
        {
            if (Existing == Obj)
                return;
        }
        AllObjectives.push_back(Obj);
    };

    const TArray<AObjective*> MissionObjs = GVars.GameState->MissionObjectives;
    for (int32 i = 0; i < MissionObjs.Num(); ++i)
        AddUniqueObj(MissionObjs[i]);

    const std::vector<AActor*> ActorsSnap = Utils::GetActorsSnapshot();
    for (AActor* Actor : ActorsSnap)
    {
        if (Actor && Utils::IsValidActor(Actor) && Actor->IsA(AObjective::StaticClass()))
            AddUniqueObj(static_cast<AObjective*>(Actor));
    }

    std::vector<FName> NewTags;
    std::vector<std::string> NewTagLower;
    std::vector<AActor*> NewActors;
    std::vector<CachedObjectiveHint> NewHints;
    std::vector<std::string> AllTokensForLog;

    auto AddUniqueTag = [&NewTags, &NewTagLower](const FName& Tag) -> std::string
    {
        if (Tag.ComparisonIndex == 0)
            return "";
        const std::string Lower = ToLowerAscii(Tag.ToString());
        if (Lower.empty() || Lower == "none")
            return "";
        for (const FName& Existing : NewTags)
        {
            if (Existing == Tag)
                return Lower;
        }
        NewTags.push_back(Tag);
        NewTagLower.push_back(Lower);
        return Lower;
    };

    auto AddUniqueActor = [&NewActors](AActor* Target)
    {
        if (!Target || !Utils::IsValidActor(Target))
            return;
        for (AActor* Existing : NewActors)
        {
            if (Existing == Target)
                return;
        }
        NewActors.push_back(Target);
    };

    std::vector<std::string> MapStopTokens;
    const std::string WorldName = SafeGetObjectName(GVars.World);
    if (!WorldName.empty())
        MapStopTokens = SplitIdentifierTokens(WorldName);

    for (AObjective* Obj : AllObjectives)
    {
        bool bIsNeut = false;
        bool bIsRescue = false;
        FName Tag{};
        AActor* DirectActor = nullptr;
        SafeReadObjectiveTagAndActorRaw(Obj, &bIsNeut, &bIsRescue, &Tag, &DirectActor);
        if (bIsNeut || bIsRescue)
        {
            const std::string TagLower = AddUniqueTag(Tag);
            AddUniqueActor(DirectActor);

            std::string ObjNameLower;
            if (SafeCanReadObjectiveNameRaw(Obj))
                ObjNameLower = ToLowerAscii(Obj->ObjectiveName.ToString());

            CachedObjectiveHint Hint;
            Hint.bIsSuspectObjective = bIsNeut;
            Hint.bIsCivilianObjective = bIsRescue;
            Hint.Tag = Tag;
            Hint.TagLower = TagLower;
            Hint.ObjectiveNameLower = ObjNameLower;
            Hint.MatchTokens = BuildMatchTokens(TagLower, ObjNameLower, MapStopTokens);

            for (const std::string& Tok : Hint.MatchTokens)
                AddUniqueToken(AllTokensForLog, Tok);

            NewHints.push_back(std::move(Hint));
        }
    }

    // 2. Parse level spawn data & FAIDataLookupTable DataTables for exact target mesh fingerprints
    std::vector<AActor*> NewDataTableActors;
    bool bDataTableMatchedSuspect = false;
    bool bDataTableMatchedCivilian = false;
    size_t DtTableCount = 0;
    size_t DtMatchedRowCount = 0;
    size_t DtFingerprintCount = 0;

    if (!NewTags.empty())
    {
        std::vector<UDataTable*> CandidateTables;
        std::vector<std::pair<UDataTable*, std::vector<FName>>> ExplicitRowsByTable;

        auto AddCandidateTable = [&CandidateTables](UDataTable* Table)
        {
            if (!Table)
                return;
            for (UDataTable* Existing : CandidateTables)
            {
                if (Existing == Table)
                    return;
            }
            CandidateTables.push_back(Table);
        };

        auto AddExplicitRow = [&ExplicitRowsByTable](UDataTable* Table, const FName& RowName)
        {
            if (!Table || RowName.ComparisonIndex == 0)
                return;
            for (auto& Pair : ExplicitRowsByTable)
            {
                if (Pair.first == Table)
                {
                    for (const FName& Existing : Pair.second)
                    {
                        if (Existing == RowName)
                            return;
                    }
                    Pair.second.push_back(RowName);
                    return;
                }
            }
            ExplicitRowsByTable.push_back({ Table, { RowName } });
        };

        std::vector<RawRowHandle> RowHandles(512);
        int32 HandleCount = 0;
        for (AActor* Actor : ActorsSnap)
        {
            if (!Actor || !Utils::IsValidActor(Actor))
                continue;
            if (Actor->IsA(ARosterScenarioSpawner::StaticClass()))
            {
                SafeInspectRosterSpawnerRaw(
                    static_cast<ARosterScenarioSpawner*>(Actor),
                    NewTags.data(), NewTags.size(),
                    RowHandles.data(), static_cast<int32>(RowHandles.size()), &HandleCount);
            }
            else if (Actor->IsA(AAISpawn::StaticClass()))
            {
                SafeInspectAISpawnRaw(
                    static_cast<AAISpawn*>(Actor),
                    NewTags.data(), NewTags.size(),
                    RowHandles.data(), static_cast<int32>(RowHandles.size()), &HandleCount);
            }
        }

        for (int32 i = 0; i < HandleCount; ++i)
        {
            const RawRowHandle& H = RowHandles[i];
            AddCandidateTable(H.Table);
            if (H.bMatchedTag)
                AddExplicitRow(H.Table, H.RowName);
        }

        if (CandidateTables.empty() && g_GObjectsScannedWorld != GVars.World)
        {
            g_GObjectsScannedWorld = GVars.World;
            std::vector<UDataTable*> AllDt(512);
            int32 DtCount = 0;
            SafeScanGObjectsAIDataTablesRaw(AllDt.data(), static_cast<int32>(AllDt.size()), &DtCount);
            for (int32 i = 0; i < DtCount; ++i)
            {
                FName StructName{};
                if (SafeGetDataTableRowStructNameRaw(AllDt[i], &StructName) &&
                    StructName.ToString() == "AIDataLookupTable")
                {
                    AddCandidateTable(AllDt[i]);
                }
            }
        }

        std::vector<MeshFingerprint> TargetFingerprints;
        std::vector<RawAIRowInfo> ExtractedRows(512);

        for (UDataTable* Table : CandidateTables)
        {
            FName StructName{};
            if (!SafeGetDataTableRowStructNameRaw(Table, &StructName))
                continue;
            if (StructName.ToString() != "AIDataLookupTable")
                continue;

            ++DtTableCount;

            const std::vector<FName>* ExplicitPtr = nullptr;
            for (const auto& Pair : ExplicitRowsByTable)
            {
                if (Pair.first == Table)
                {
                    ExplicitPtr = &Pair.second;
                    break;
                }
            }

            int32 RowCount = 0;
            SafeExtractDataTableRowsRaw(
                Table,
                NewTags.data(), NewTags.size(),
                ExplicitPtr ? ExplicitPtr->data() : nullptr,
                ExplicitPtr ? ExplicitPtr->size() : 0,
                ExtractedRows.data(), static_cast<int32>(ExtractedRows.size()), &RowCount);

            if (RowCount <= 0)
                continue;

            // Collect all non-target fingerprints for subtraction
            std::vector<FGuid> NonTargetGuids;
            std::vector<std::pair<FName, FName>> NonTargetPairs;
            std::vector<std::string> NonTargetSpeechHandles;
            std::vector<int32> TargetRowIndices;

            for (int32 r = 0; r < RowCount; ++r)
            {
                const RawAIRowInfo& Row = ExtractedRows[r];
                if (Row.bTagMatched)
                {
                    TargetRowIndices.push_back(r);
                    continue;
                }

                for (int32 m = 0; m < Row.MeshCount; ++m)
                {
                    const RawMeshEntry& M = Row.Meshes[m];
                    if (IsNonZeroGuid(M.Guid))
                        NonTargetGuids.push_back(M.Guid);
                    if (M.BodyAsset.ComparisonIndex != 0 && M.HeadAsset.ComparisonIndex != 0)
                        NonTargetPairs.push_back({ M.BodyAsset, M.HeadAsset });
                    if (M.SpeechHandle[0] != '\0')
                        NonTargetSpeechHandles.push_back(ToLowerAscii(M.SpeechHandle));
                }
            }

            if (TargetRowIndices.empty())
                continue;

            DtMatchedRowCount += TargetRowIndices.size();

            for (int32 rIdx : TargetRowIndices)
            {
                const RawAIRowInfo& Row = ExtractedRows[rIdx];
                for (int32 m = 0; m < Row.MeshCount; ++m)
                {
                    const RawMeshEntry& M = Row.Meshes[m];
                    MeshFingerprint Fp;
                    Fp.Team = Row.Team;

                    if (IsNonZeroGuid(M.Guid))
                    {
                        bool bShared = false;
                        for (const FGuid& Ng : NonTargetGuids)
                        {
                            if (GuidsEqual(Ng, M.Guid))
                            {
                                bShared = true;
                                break;
                            }
                        }
                        if (!bShared)
                        {
                            Fp.Guid = M.Guid;
                            Fp.bHasUniqueGuid = true;
                        }
                    }

                    if (M.BodyAsset.ComparisonIndex != 0 && M.HeadAsset.ComparisonIndex != 0)
                    {
                        bool bShared = false;
                        for (const auto& Np : NonTargetPairs)
                        {
                            if (Np.first == M.BodyAsset && Np.second == M.HeadAsset)
                            {
                                bShared = true;
                                break;
                            }
                        }
                        if (!bShared)
                        {
                            Fp.BodyAsset = M.BodyAsset;
                            Fp.HeadAsset = M.HeadAsset;
                            Fp.bHasUniquePair = true;
                        }
                    }

                    if (M.SpeechHandle[0] != '\0')
                    {
                        const std::string LowerH = ToLowerAscii(M.SpeechHandle);
                        if (LowerH.size() >= 3 && !ContainsStringExact(NonTargetSpeechHandles, LowerH))
                            Fp.UniqueSpeechHandle = LowerH;
                    }

                    if (Fp.bHasUniqueGuid || Fp.bHasUniquePair || !Fp.UniqueSpeechHandle.empty())
                        TargetFingerprints.push_back(std::move(Fp));
                }
            }
        }

        DtFingerprintCount = TargetFingerprints.size();

        if (!TargetFingerprints.empty())
        {
            auto AddUniqueDtActor = [&NewDataTableActors](AActor* Target)
            {
                if (!Target)
                    return;
                for (AActor* Existing : NewDataTableActors)
                {
                    if (Existing == Target)
                        return;
                }
                NewDataTableActors.push_back(Target);
            };

            for (AActor* Actor : ActorsSnap)
            {
                if (!Actor || !Utils::IsValidActor(Actor))
                    continue;
                const bool bIsSuspect = Actor->IsA(ASuspectCharacter::StaticClass());
                const bool bIsCivilian = Actor->IsA(ACivilianCharacter::StaticClass());
                if (!bIsSuspect && !bIsCivilian)
                    continue;

                auto* CyberChar = static_cast<ACyberneticCharacter*>(Actor);
                FGuid NpcGuid{};
                FName NpcBody1{}, NpcHead1{}, NpcBody2{}, NpcHead2{};
                char NpcSpeechBuf[128] = {};
                if (!SafeReadNpcMeshFingerprintRaw(
                        CyberChar, &NpcGuid, &NpcBody1, &NpcHead1, &NpcBody2, &NpcHead2,
                        NpcSpeechBuf, static_cast<int32>(sizeof(NpcSpeechBuf))))
                {
                    continue;
                }

                const std::string NpcSpeechLower = (NpcSpeechBuf[0] != '\0') ? ToLowerAscii(NpcSpeechBuf) : "";
                const bool bHasNpcGuid = IsNonZeroGuid(NpcGuid);

                for (const MeshFingerprint& Fp : TargetFingerprints)
                {
                    if (Fp.Team == ETeamType::TT_SUSPECT && !bIsSuspect)
                        continue;
                    if (Fp.Team == ETeamType::TT_CIVILIAN && !bIsCivilian)
                        continue;

                    const bool bGuidMatch = Fp.bHasUniqueGuid && bHasNpcGuid && GuidsEqual(NpcGuid, Fp.Guid);
                    const bool bPairMatch = Fp.bHasUniquePair &&
                        ((NpcBody1 == Fp.BodyAsset && NpcHead1 == Fp.HeadAsset) ||
                         (NpcBody2 == Fp.BodyAsset && NpcHead2 == Fp.HeadAsset));
                    const bool bSpeechMatch = !Fp.UniqueSpeechHandle.empty() && !NpcSpeechLower.empty() &&
                        NpcSpeechLower == Fp.UniqueSpeechHandle;

                    if (bGuidMatch || bPairMatch || bSpeechMatch)
                    {
                        AddUniqueDtActor(Actor);
                        if (bIsSuspect) bDataTableMatchedSuspect = true;
                        if (bIsCivilian) bDataTableMatchedCivilian = true;
                        break;
                    }
                }
            }
        }
    }

    // 3. Build uniqueness-validated client inference list for hints lacking direct/DataTable/strong matches
    std::vector<AActor*> NewInferredActors;
    if (!NewHints.empty())
    {
        struct NpcDescriptor
        {
            AActor* Actor = nullptr;
            AReadyOrNotCharacter* Char = nullptr;
            bool bIsSuspect = false;
            bool bIsCivilian = false;
            std::string Speech;
            std::string SpeechHandle;
            std::string BodyMeshName;
            std::string FaceMeshName;
            std::string ClassName;
            std::string ActorName;
        };

        std::vector<NpcDescriptor> Npcs;
        int TotalSuspects = 0;
        int TotalCivilians = 0;

        for (AActor* Actor : ActorsSnap)
        {
            if (!Actor || !Utils::IsValidActor(Actor))
                continue;
            const bool bIsSuspect = Actor->IsA(ASuspectCharacter::StaticClass());
            const bool bIsCivilian = Actor->IsA(ACivilianCharacter::StaticClass());
            if (!bIsSuspect && !bIsCivilian)
                continue;

            NpcDescriptor Desc;
            Desc.Actor = Actor;
            Desc.Char = static_cast<AReadyOrNotCharacter*>(Actor);
            Desc.bIsSuspect = bIsSuspect;
            Desc.bIsCivilian = bIsCivilian;
            if (bIsSuspect) ++TotalSuspects;
            if (bIsCivilian) ++TotalCivilians;

            char SpeechBuf[128] = {};
            char SpeechHandleBuf[128] = {};
            UObject* BodyMesh = nullptr;
            UObject* FaceMesh = nullptr;
            UObject* ActorClass = nullptr;
            SafeCopyNpcReplicatedDescriptorsRaw(
                Desc.Char,
                SpeechBuf, static_cast<int32>(sizeof(SpeechBuf)),
                SpeechHandleBuf, static_cast<int32>(sizeof(SpeechHandleBuf)),
                &BodyMesh, &FaceMesh, &ActorClass);

            Desc.Speech = SpeechBuf;
            Desc.SpeechHandle = SpeechHandleBuf;
            Desc.BodyMeshName = SafeGetObjectName(BodyMesh);
            Desc.FaceMeshName = SafeGetObjectName(FaceMesh);
            Desc.ClassName = SafeGetObjectName(ActorClass);
            Desc.ActorName = Actor->GetName();

            Npcs.push_back(std::move(Desc));
        }

        auto AddUniqueInferred = [&NewInferredActors](AActor* Target)
        {
            if (!Target)
                return;
            for (AActor* Existing : NewInferredActors)
            {
                if (Existing == Target)
                    return;
            }
            NewInferredActors.push_back(Target);
        };

        for (const CachedObjectiveHint& Hint : NewHints)
        {
            if (Hint.MatchTokens.empty())
                continue;

            // Skip fuzzy inference if DataTable fingerprint matching already resolved this team
            if ((Hint.bIsSuspectObjective && bDataTableMatchedSuspect) ||
                (Hint.bIsCivilianObjective && bDataTableMatchedCivilian))
            {
                continue;
            }

            // Skip fuzzy inference if this hint already has a direct or strong tag match on any live NPC
            std::vector<FName> HintTagVec;
            std::vector<std::string> HintTagLowerVec;
            if (Hint.Tag.ComparisonIndex != 0 && !Hint.TagLower.empty())
            {
                HintTagVec.push_back(Hint.Tag);
                HintTagLowerVec.push_back(Hint.TagLower);
            }

            bool bHasStrongMatch = false;
            for (const NpcDescriptor& Npc : Npcs)
            {
                bool bDirect = false;
                for (AActor* DirectPtr : NewActors)
                {
                    if (DirectPtr == Npc.Actor)
                    {
                        bDirect = true;
                        break;
                    }
                }
                if (bDirect ||
                    (Hint.bIsSuspectObjective && SafeHasNeutralizeObjectivePtrRaw(Npc.Char)) ||
                    ActorMatchesStrongTagSources(Npc.Actor, Npc.Char, HintTagVec, HintTagLowerVec))
                {
                    bHasStrongMatch = true;
                    break;
                }
            }
            if (bHasStrongMatch)
                continue;

            const int TotalSameTeam = Hint.bIsSuspectObjective ? TotalSuspects : (Hint.bIsCivilianObjective ? TotalCivilians : 0);
            std::vector<AActor*> BestMatches;

            for (const std::string& Tok : Hint.MatchTokens)
            {
                std::vector<AActor*> TokenMatches;
                for (const NpcDescriptor& Npc : Npcs)
                {
                    if (Hint.bIsSuspectObjective && !Npc.bIsSuspect)
                        continue;
                    if (Hint.bIsCivilianObjective && !Npc.bIsCivilian)
                        continue;

                    if (TextMatchesToken(Npc.Speech, Tok) ||
                        TextMatchesToken(Npc.SpeechHandle, Tok) ||
                        TextMatchesToken(Npc.BodyMeshName, Tok) ||
                        TextMatchesToken(Npc.FaceMeshName, Tok) ||
                        TextMatchesToken(Npc.ClassName, Tok) ||
                        TextMatchesToken(Npc.ActorName, Tok))
                    {
                        TokenMatches.push_back(Npc.Actor);
                    }
                }

                // Uniqueness guard: reject tokens matching >= 3 NPCs or the entire team
                if (TokenMatches.empty() || TokenMatches.size() > 2)
                    continue;
                if (TotalSameTeam > 1 && static_cast<int>(TokenMatches.size()) >= TotalSameTeam)
                    continue;

                if (BestMatches.empty() || TokenMatches.size() < BestMatches.size())
                    BestMatches = std::move(TokenMatches);
            }

            for (AActor* Matched : BestMatches)
                AddUniqueInferred(Matched);
        }
    }

    std::string Summary = "objs=" + std::to_string(AllObjectives.size()) + " tags=[";
    for (size_t i = 0; i < NewTagLower.size(); ++i)
    {
        if (i > 0) Summary += ",";
        Summary += NewTagLower[i];
    }
    Summary += "] tokens=[";
    for (size_t i = 0; i < AllTokensForLog.size(); ++i)
    {
        if (i > 0) Summary += ",";
        Summary += AllTokensForLog[i];
    }
    Summary += "] direct=" + std::to_string(NewActors.size()) +
               " dtTables=" + std::to_string(DtTableCount) +
               " dtRows=" + std::to_string(DtMatchedRowCount) +
               " dtMeshes=" + std::to_string(DtFingerprintCount) +
               " dtMatched=" + std::to_string(NewDataTableActors.size()) +
               " inferred=" + std::to_string(NewInferredActors.size());

    bool bShouldLog = false;
    {
        std::lock_guard<std::mutex> Lock(g_ObjectivesMutex);
        g_CachedTargetTags = NewTags;
        g_CachedTargetTagLower = std::move(NewTagLower);
        g_CachedTargetActors = std::move(NewActors);
        g_CachedDataTableActors = std::move(NewDataTableActors);
        g_CachedInferredActors = std::move(NewInferredActors);
        g_CachedObjectiveHints = std::move(NewHints);
        CachedSuspectTagNames = std::move(NewTags);
        g_ObjectivesWorld = GVars.World;
        g_LastObjectivesRefreshMs = NowMs;

        if (Summary != g_LastObjectivesLogSummary)
        {
            g_LastObjectivesLogSummary = Summary;
            bShouldLog = true;
        }
    }

    if (bShouldLog)
        DX12::Log("[Objectives] %s", Summary.c_str());
}

void Utils::LogMissionTargetDiagnostics()
{
    std::vector<CachedObjectiveHint> Hints;
    {
        std::lock_guard<std::mutex> Lock(g_ObjectivesMutex);
        Hints = g_CachedObjectiveHints;
    }

    for (const CachedObjectiveHint& H : Hints)
    {
        std::string Toks;
        for (size_t i = 0; i < H.MatchTokens.size(); ++i)
        {
            if (i > 0) Toks += ",";
            Toks += H.MatchTokens[i];
        }
        DX12::Log("[ObjectivesDiag] hint type=%s tag=%s name=%s tokens=[%s]",
            H.bIsSuspectObjective ? "S" : (H.bIsCivilianObjective ? "C" : "?"),
            H.TagLower.c_str(),
            H.ObjectiveNameLower.c_str(),
            Toks.c_str());
    }

    const std::vector<AActor*> ActorsSnap = Utils::GetActorsSnapshot();
    int Logged = 0;
    for (AActor* Actor : ActorsSnap)
    {
        if (Logged >= 30)
            break;
        if (!Actor || !Utils::IsValidActor(Actor))
            continue;
        const bool bIsSuspect = Actor->IsA(ASuspectCharacter::StaticClass());
        const bool bIsCivilian = Actor->IsA(ACivilianCharacter::StaticClass());
        if (!bIsSuspect && !bIsCivilian)
            continue;

        auto* Char = static_cast<AReadyOrNotCharacter*>(Actor);
        char SpeechBuf[128] = {};
        char SpeechHandleBuf[128] = {};
        UObject* BodyMesh = nullptr;
        UObject* FaceMesh = nullptr;
        UObject* ActorClass = nullptr;
        SafeCopyNpcReplicatedDescriptorsRaw(
            Char,
            SpeechBuf, static_cast<int32>(sizeof(SpeechBuf)),
            SpeechHandleBuf, static_cast<int32>(sizeof(SpeechHandleBuf)),
            &BodyMesh, &FaceMesh, &ActorClass);

        FName CollectedTags[16];
        int32 TagCount = 0;
        SafeCopyActorTagsRaw(Actor, CollectedTags, 16, &TagCount);
        std::string TagsStr;
        for (int32 i = 0; i < TagCount; ++i)
        {
            if (i > 0) TagsStr += ",";
            TagsStr += CollectedTags[i].ToString();
        }

        DX12::Log("[ObjectivesDiag] npc type=%s class=%s name=%s speech=%s handle=%s body=%s face=%s tags=[%s]",
            bIsSuspect ? "S" : "C",
            SafeGetObjectName(ActorClass).c_str(),
            Actor->GetName().c_str(),
            SpeechBuf,
            SpeechHandleBuf,
            SafeGetObjectName(BodyMesh).c_str(),
            SafeGetObjectName(FaceMesh).c_str(),
            TagsStr.c_str());
        ++Logged;
    }
}

bool Utils::IsInLoadingState()
{
    if (!GVars.World || !GVars.World->VTable) return true;
    
    if (!GVars.Level || !GVars.Level->VTable) return true;

    if (!GVars.GameState || !GVars.GameState->VTable) return true;

    // Seamless Travel transition maps and empty lobby shells only hold a handful of actors.
    if (GVars.Level->Actors.Num() < 50) return true; 

    return false;
}

bool Utils::IsObjectiveCompletedForActor(AActor* Actor)
{
    if (!Actor || !GVars.GameState) return false;

    // First check if the actor itself is reported (if it's a reportable)
    if (Actor->IsA(AReportableActor::StaticClass()))
    {
        if (static_cast<AReportableActor*>(Actor)->bHasBeenReported)
            return true;
    }

    // Check mission objectives for tag matches
    TArray<AObjective*> Objectives = GVars.GameState->MissionObjectives;
    for (int i = 0; i < Objectives.Num(); i++)
    {
        AObjective* Obj = Objectives[i];
        if (!Obj || !Utils::IsValidActor(Obj)) continue;
        
        bool bMatch = false;
        
        // Handle different by-tag objective types
        if (Obj->IsA(AReportReportableByTag::StaticClass()))
        {
            FName ReportTag = static_cast<AReportReportableByTag*>(Obj)->ReportTag;
            for (int t = 0; t < Actor->Tags.Num(); t++)
            {
                if (Actor->Tags[t] == ReportTag) { bMatch = true; break; }
            }
        }
        else if (Obj->IsA(ARescueCivilianByTag::StaticClass()))
        {
            auto* RescueObj = static_cast<ARescueCivilianByTag*>(Obj);
            if (RescueObj->civilian == Actor)
            {
                bMatch = true;
            }
            else
            {
                FName CivilianTag = RescueObj->CivilianTag;
                for (int t = 0; t < Actor->Tags.Num(); t++)
                {
                    if (Actor->Tags[t] == CivilianTag) { bMatch = true; break; }
                }
            }
        }
        else if (Obj->IsA(ANeutralizeSuspectByTag::StaticClass()))
        {
            auto* NeutObj = static_cast<ANeutralizeSuspectByTag*>(Obj);
            if (NeutObj->suspect == Actor)
            {
                bMatch = true;
            }
            else
            {
                FName SuspectTag = NeutObj->SuspectTag;
                for (int t = 0; t < Actor->Tags.Num(); t++)
                {
                    if (Actor->Tags[t] == SuspectTag) { bMatch = true; break; }
                }
            }
        }

        if (bMatch && Obj->IsObjectiveCompleted())
            return true;
    }

    return false;
}

void cerrf(const char* Format, ...)
{
    va_list Args;
    va_start(Args, Format);

    // Print to stderr
    vfprintf(stderr, Format, Args);

    va_end(Args);
}

ACharacter* Utils::GetNearestCharacter(ETeam Team)
{
    if (!GVars.World || !GVars.World->VTable) return nullptr;
    if (!GVars.Level || !GVars.ReadyOrNotChar) return nullptr;
    
    ACharacter* NearestCharacter = nullptr;
    float NearestDistance = FLT_MAX;

    const std::vector<AActor*> ActorsSafe = GetActorsSnapshot();

    for (AActor* Actor : ActorsSafe)
    {
        if (!Actor || !Utils::IsValidActor(Actor))
            continue;
        AReadyOrNotCharacter* ReadyOrNotChar;
        if (Actor->IsA(AReadyOrNotCharacter::StaticClass()))
        {
            ReadyOrNotChar = reinterpret_cast<AReadyOrNotCharacter*>(Actor);
            if (!ReadyOrNotChar)
                continue;
            bool bIsCivilian = ReadyOrNotChar->IsCivilian();
            bool bIsSuspect = ReadyOrNotChar->IsSuspect();
            if (Team == ETeam::TEAM_CIVILIAN && !bIsCivilian)
                continue;
            if (Team == ETeam::TEAM_SUSPECT && !bIsSuspect)
                continue;
            if (Team == ETeam::TEAM_SWAT && (bIsCivilian || bIsSuspect))
                continue;
        }
        else
            continue;
        FVector PlayerLocation = GVars.ReadyOrNotChar->K2_GetActorLocation();
        FVector TargetLocation = ReadyOrNotChar->K2_GetActorLocation();
        float Distance = (float)PlayerLocation.GetDistanceTo(TargetLocation);
        if (Distance < NearestDistance)
        {
            NearestDistance = Distance;
            NearestCharacter = ReadyOrNotChar;
        }
    }
	return NearestCharacter;
}
