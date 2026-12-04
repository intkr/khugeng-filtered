#include "TelemetrySample.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"

namespace
{
	FString Quote(FString Value) { Value.ReplaceInline(TEXT("\""), TEXT("\"\"")); return TEXT("\"") + Value + TEXT("\""); }
	FString Number(double Value) { return FString::Printf(TEXT("%.6f"), Value); }
	TSharedRef<FJsonObject> VectorJson(const FVector& V)
	{
		auto O = MakeShared<FJsonObject>();
		O->SetNumberField(TEXT("x"), V.X); O->SetNumberField(TEXT("y"), V.Y); O->SetNumberField(TEXT("z"), V.Z);
		return O;
	}
}

FString FPlayerTelemetrySample::CsvHeader()
{
	return TEXT("timestamp_utc,session_elapsed_seconds,player_x_cm,player_y_cm,player_z_cm,objective_distance_cm,nav_path_distance_cm,camera_pitch_deg,camera_yaw_deg,camera_roll_deg,current_quest,current_objective_id,current_objective_name,quest_completed,total_distance_cm,velocity_x_cm_s,velocity_y_cm_s,velocity_z_cm_s,speed_cm_s,horizontal_speed_cm_s,world_elapsed_seconds,session_id,sequence,current_quest_id,region_id,scenario_id,scenario_condition,scenario_step_index,scenario_phase,self_reported_lost,lost_segment_id,nav_path_status,nav_query_age_seconds,nav_goal_x_cm,nav_goal_y_cm,nav_goal_z_cm\n");
}

FString FPlayerTelemetrySample::ToCsvRow() const
{
	TArray<FString> C = {Quote(Utc), Number(Elapsed), Number(Position.X), Number(Position.Y), Number(Position.Z),
		Number(StraightDistance), Number(NavDistance), Number(Camera.Pitch), Number(Camera.Yaw), Number(Camera.Roll),
		Quote(QuestName), Quote(ObjectiveId), Quote(ObjectiveName), bQuestCompleted ? TEXT("true") : TEXT("false"), Number(TotalDistance),
		Number(Velocity.X), Number(Velocity.Y), Number(Velocity.Z), Number(Velocity.Size()), Number(Velocity.Size2D()), Number(WorldElapsed),
		Quote(SessionId), LexToString(Sequence), Quote(QuestId), Quote(RegionId), Quote(ScenarioId), Quote(ScenarioCondition),
		LexToString(ScenarioStep), Quote(ScenarioPhase), bSelfReportedLost ? TEXT("true") : TEXT("false"), LexToString(LostSegment),
		Quote(NavStatus), Number(NavAge), bHasNavGoal ? Number(NavGoal.X) : FString(),
		bHasNavGoal ? Number(NavGoal.Y) : FString(), bHasNavGoal ? Number(NavGoal.Z) : FString()};
	return FString::Join(C, TEXT(",")) + TEXT("\n");
}

FString FPlayerTelemetrySample::ToJson() const
{
	auto O = MakeShared<FJsonObject>();
	O->SetNumberField(TEXT("schema_version"), 2);
	O->SetStringField(TEXT("session_id"), SessionId);
	O->SetNumberField(TEXT("sequence"), Sequence);
	O->SetStringField(TEXT("timestamp_utc"), Utc);
	O->SetNumberField(TEXT("timestamp"), Elapsed);
	O->SetNumberField(TEXT("session_elapsed_seconds"), Elapsed);
	O->SetNumberField(TEXT("world_elapsed_seconds"), WorldElapsed);
	O->SetObjectField(TEXT("position"), VectorJson(Position));
	O->SetObjectField(TEXT("velocity_cm_s"), VectorJson(Velocity));
	O->SetNumberField(TEXT("speed_cm_s"), Velocity.Size());
	O->SetNumberField(TEXT("horizontal_speed_cm_s"), Velocity.Size2D());
	O->SetNumberField(TEXT("camera_yaw"), Camera.Yaw);
	O->SetNumberField(TEXT("camera_pitch"), Camera.Pitch);
	O->SetNumberField(TEXT("camera_roll"), Camera.Roll);
	O->SetStringField(TEXT("region_id"), RegionId);
	auto Distances = MakeShared<FJsonObject>();
	// A failed query is missing data, never a straight-line substitute or a zero distance.
	for (const TPair<FString, double>& Poi : PoiNavDistances) Distances->SetNumberField(Poi.Key, Poi.Value);
	if (!ObjectiveId.IsEmpty() && NavDistance >= 0) Distances->SetNumberField(ObjectiveId, NavDistance);
	O->SetObjectField(TEXT("poi_nav_distance_cm"), Distances);
	O->SetNumberField(TEXT("objective_distance_cm"), StraightDistance);
	O->SetNumberField(TEXT("nav_path_distance_cm"), NavDistance);
	O->SetStringField(TEXT("nav_path_status"), NavStatus);
	O->SetNumberField(TEXT("nav_query_age_seconds"), NavAge);
	if (bHasNavGoal) O->SetObjectField(TEXT("nav_goal_cm"), VectorJson(NavGoal));
	else O->SetField(TEXT("nav_goal_cm"), MakeShared<FJsonValueNull>());
	O->SetStringField(TEXT("current_quest_id"), QuestId);
	O->SetStringField(TEXT("current_quest"), QuestName);
	O->SetStringField(TEXT("current_objective_id"), ObjectiveId);
	O->SetStringField(TEXT("current_objective_name"), ObjectiveName);
	O->SetBoolField(TEXT("quest_completed"), bQuestCompleted);
	O->SetNumberField(TEXT("total_distance_cm"), TotalDistance);
	O->SetStringField(TEXT("scenario_id"), ScenarioId);
	O->SetStringField(TEXT("scenario_condition"), ScenarioCondition);
	O->SetNumberField(TEXT("scenario_step_index"), ScenarioStep);
	O->SetStringField(TEXT("scenario_phase"), ScenarioPhase);
	O->SetBoolField(TEXT("self_reported_lost"), bSelfReportedLost);
	O->SetNumberField(TEXT("lost_segment_id"), LostSegment);
	FString Result;
	FJsonSerializer::Serialize(O, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Result));
	return Result;
}
