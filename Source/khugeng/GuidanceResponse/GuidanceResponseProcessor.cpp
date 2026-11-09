#include "GuidanceResponseProcessor.h"

#include "GuidanceTelemetryTypes.h"
#include "Serialization/JsonReader.h"

namespace
{
	struct FReplyField
	{
		EJsonNotation Type = EJsonNotation::Null;
		FString Text;
		bool bValue = false;
	};

	using FReplyFields = TMap<FString, FReplyField>;

	bool ReadFields(TJsonReader<>& Reader, FReplyFields& Fields,
		FReplyFields* Intent = nullptr, FReplyFields* Lostness = nullptr)
	{
		EJsonNotation Type;
		while (Reader.ReadNext(Type))
		{
			if (Type == EJsonNotation::ObjectEnd)
			{
				return true;
			}
			if (Type == EJsonNotation::Error || Fields.Contains(Reader.GetIdentifier()))
			{
				return false;
			}

			const FString Name = Reader.GetIdentifier();
			FReplyField& Field = Fields.Add(Name);
			Field.Type = Type;

			switch (Type)
			{
			case EJsonNotation::ObjectStart:
				if (Intent && Name == TEXT("intent"))
				{
					if (!ReadFields(Reader, *Intent))
					{
						return false;
					}
				}
				else if (Lostness && Name == TEXT("lostness"))
				{
					if (!ReadFields(Reader, *Lostness))
					{
						return false;
					}
				}
				else if (!Reader.SkipObject())
				{
					return false;
				}
				break;
			case EJsonNotation::ArrayStart:
				if (!Reader.SkipArray())
				{
					return false;
				}
				break;
			case EJsonNotation::String:
				Field.Text = Reader.GetValueAsString();
				break;
			case EJsonNotation::Number:
				Field.Text = Reader.GetValueAsNumberString();
				break;
			case EJsonNotation::Boolean:
				Field.bValue = Reader.GetValueAsBoolean();
				break;
			case EJsonNotation::Null:
				break;
			default:
				return false;
			}
		}
		return false;
	}

	const FReplyField* FindField(const FReplyFields& Fields, const TCHAR* Name, EJsonNotation Type)
	{
		const FReplyField* Field = Fields.Find(Name);
		return Field && Field->Type == Type ? Field : nullptr;
	}

	bool ReadNullableString(const FReplyFields& Fields, const TCHAR* Name, FString& Out, bool& bHasValue)
	{
		if (const FReplyField* Field = FindField(Fields, Name, EJsonNotation::String))
		{
			Out = Field->Text;
			bHasValue = true;
			return true;
		}
		if (!FindField(Fields, Name, EJsonNotation::Null))
		{
			return false;
		}
		Out.Reset();
		bHasValue = false;
		return true;
	}

	bool ReadBool(const FReplyFields& Fields, const TCHAR* Name, bool& Out)
	{
		const FReplyField* Field = FindField(Fields, Name, EJsonNotation::Boolean);
		if (!Field)
		{
			return false;
		}
		Out = Field->bValue;
		return true;
	}

	bool ReadNonNegativeInteger(const FReplyFields& Fields, const TCHAR* Name, int64& Out)
	{
		const FReplyField* Field = FindField(Fields, Name, EJsonNotation::Number);
		return Field && LexTryParseString(Out, *Field->Text) && Out >= 0 &&
			Field->Text == LexToString(Out);
	}

	bool ReadIntent(const FReplyFields& Fields, FGuidanceIntentState& Out)
	{
		const FReplyField* Mode = FindField(Fields, TEXT("mode"), EJsonNotation::String);
		if (!Mode)
		{
			return false;
		}

		if (Mode->Text.Equals(TEXT("EXPLORING"), ESearchCase::CaseSensitive))
		{
			Out.Mode = EGuidanceIntentMode::Exploring;
		}
		else if (Mode->Text.Equals(TEXT("COMMITTED"), ESearchCase::CaseSensitive))
		{
			Out.Mode = EGuidanceIntentMode::Committed;
		}
		else
		{
			return false;
		}

		return ReadNullableString(Fields, TEXT("goal_id"), Out.GoalId, Out.bHasGoalId) &&
			ReadNonNegativeInteger(Fields, TEXT("goal_epoch"), Out.GoalEpoch);
	}

	bool ReadLostness(const FReplyFields& Fields, FGuidanceLostnessState& Out)
	{
		const FReplyField* Score = FindField(Fields, TEXT("lost_score"), EJsonNotation::Number);
		return Score && LexTryParseString(Out.LostScore, *Score->Text) && FMath::IsFinite(Out.LostScore) &&
			ReadBool(Fields, TEXT("enabled"), Out.bEnabled) &&
			ReadNullableString(Fields, TEXT("goal_id"), Out.GoalId, Out.bHasGoalId) &&
			ReadNonNegativeInteger(Fields, TEXT("goal_epoch"), Out.GoalEpoch) &&
			ReadBool(Fields, TEXT("is_lost"), Out.bIsLost) &&
			ReadBool(Fields, TEXT("in_grace_period"), Out.bInGracePeriod) &&
			ReadNullableString(Fields, TEXT("reason"), Out.Reason, Out.bHasReason);
	}
}

void FGuidanceResponseProcessor::BeginSession(const FString& SessionId)
{
	ActiveSessionId = SessionId;
	LatestResponse.Reset();
}

bool FGuidanceResponseProcessor::TryProcessReply(
	const FGuidanceTelemetryReply& Reply, FGuidanceTickResponse& OutResponse)
{
	if (Reply.HttpStatusCode != 200 || !ActiveSessionId.IsSet() ||
		!ActiveSessionId.GetValue().Equals(Reply.SessionId, ESearchCase::CaseSensitive))
	{
		return false;
	}

	UE_LOG(LogTemp, Log, TEXT("%s"), *Reply.Body);
	// The templated reader is usable without linking the Json module.
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Reply.Body);
	EJsonNotation Type;
	FReplyFields Root;
	FReplyFields Intent;
	FReplyFields Lostness;
	if (!Reader->ReadNext(Type) || Type != EJsonNotation::ObjectStart ||
		!ReadFields(*Reader, Root, &Intent, &Lostness) || Reader->ReadNext(Type))
	{
		return false;
	}

	FGuidanceTickResponse Parsed;
	bool bAccepted = false;
	if (!ReadBool(Root, TEXT("accepted"), bAccepted) || !bAccepted ||
		!ReadNonNegativeInteger(Root, TEXT("sequence"), Parsed.Sequence) ||
		Parsed.Sequence != Reply.RequestSequence ||
		(LatestResponse.IsSet() && Parsed.Sequence <= LatestResponse->Sequence) ||
		!ReadIntent(Intent, Parsed.Intent) || !ReadLostness(Lostness, Parsed.Lostness))
	{
		return false;
	}

	OutResponse = Parsed;
	LatestResponse = MoveTemp(Parsed);
	return true;
}
