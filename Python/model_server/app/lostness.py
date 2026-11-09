# C: Lostness 라이브러리(model_server/lostness/) 어댑터
# 라이브러리는 팀원 코드로 수정하지 않고, 서버와 다른 부분만 여기서 맞춘다.
#   - pydantic 스키마 ↔ 라이브러리 dataclass 변환
#   - 음수 POI 거리(경로 탐색 실패)는 라이브러리에 넘기지 않음
#   - detour: 라이브러리에 개념이 없으므로 결과를 덮어씀 (window는 계속 쌓이도록 호출은 함)
#   - reason: 라이브러리 결과에 없으므로 여기서 추론
# 판정 상수(가중치·임계값·grace·warm-up)는 lostness/config.py에서 관리한다.

from lostness import runtime as lib_runtime, types as lib

from .schemas import TelemetryFrame, IntentOut, LostnessOut

_runtime = lib_runtime.LostnessRuntime()          # 서버 시작 시 1회 생성, session_id별 상태는 라이브러리가 관리


def _vec(v) -> lib.Vec3:
    return lib.Vec3(x=v.x, y=v.y, z=v.z)


class LostnessEngine:
    def __init__(self, session_id: str):
        self.session_id = session_id
        _runtime.remove_session(session_id)           # 같은 id의 이전 상태가 남아 있으면 버림

    def close(self):
        """세션 reset 시 호출: 라이브러리 쪽 세션 상태 제거."""
        _runtime.remove_session(self.session_id)

    def update(self, frame: TelemetryFrame, intent: IntentOut, detour: bool = False) -> LostnessOut:
        telemetry = lib.TelemetryFrame(
            session_id=frame.session_id, sequence=frame.sequence, timestamp=frame.timestamp,
            position=_vec(frame.position), velocity_cm_s=_vec(frame.velocity_cm_s),
            camera_yaw=frame.camera_yaw, camera_pitch=frame.camera_pitch, region_id=frame.region_id,
            poi_nav_distance_cm={k: d for k, d in frame.poi_nav_distance_cm.items() if d >= 0},
        )
        # Intent는 이 frame 기준으로 확정된 값 (오래된 주입은 session에서 이미 걸러짐)
        state = lib.IntentState(
            session_id=frame.session_id, based_on_sequence=frame.sequence, timestamp=frame.timestamp,
            mode=lib.IntentMode(intent.mode), goal_id=intent.goal_id, goal_epoch=intent.goal_epoch,
        )
        r = _runtime.update(telemetry, state)

        if intent.mode == "EXPLORING":
            reason = "exploring"
        elif detour:                                  # 의도적 우회: Goal은 유지, 판정만 끔
            return LostnessOut(enabled=False, goal_id=intent.goal_id, goal_epoch=intent.goal_epoch,
                               reason="detour")
        elif r.in_grace_period:
            reason = "grace_period"
        elif not r.enabled:                           # window 6초 미만 또는 Goal 거리 없음
            reason = "warming_up"
        else:
            reason = "evaluated"
        return LostnessOut(enabled=r.enabled, goal_id=r.goal_id, goal_epoch=r.goal_epoch,
                           lost_score=r.lost_score, is_lost=r.is_lost,
                           in_grace_period=r.in_grace_period, reason=reason)
