# tests/test_lostness_lib.py (팀원 Lostness 라이브러리 단독 테스트, 원본: Lostness/TEST_LOSTNESS.py)

from lostness.runtime import LostnessRuntime

from lostness.types import (
    IntentMode,
    IntentState,
    TelemetryFrame,
    Vec3,
)


def make_telemetry(
    session_id: str,
    sequence: int,
    timestamp: float,
    goal_distance: float,
    region_id: str,
    camera_yaw: float,
    speed: float = 100.0,
) -> TelemetryFrame:

    return TelemetryFrame(
        session_id=session_id,
        sequence=sequence,
        timestamp=timestamp,

        position=Vec3(
            x=speed * timestamp,
            y=0.0,
            z=0.0,
        ),

        velocity_cm_s=Vec3(
            x=speed,
            y=0.0,
            z=0.0,
        ),

        camera_yaw=camera_yaw,
        camera_pitch=0.0,

        region_id=region_id,

        poi_nav_distance_cm={
            "Tower": goal_distance,
        },
    )


def make_intent(
    session_id: str,
    sequence: int,
    timestamp: float,
    mode: IntentMode,
    goal_id: str | None,
    goal_epoch: int,
) -> IntentState:

    return IntentState(
        session_id=session_id,
        based_on_sequence=sequence,
        timestamp=timestamp,

        mode=mode,

        goal_id=goal_id,
        goal_epoch=goal_epoch,
    )


# ============================================================
# Test 1
# EXPLORING 상태에서는 Lostness가 꺼져 있어야 한다.
# ============================================================

def test_exploring():

    runtime = LostnessRuntime()

    session_id = "TEST_EXPLORING"

    telemetry = make_telemetry(
        session_id=session_id,
        sequence=1,
        timestamp=1.0,
        goal_distance=2000.0,
        region_id="A",
        camera_yaw=0.0,
    )

    intent = make_intent(
        session_id=session_id,
        sequence=1,
        timestamp=1.0,

        mode=IntentMode.EXPLORING,
        goal_id=None,
        goal_epoch=0,
    )

    result = runtime.update(
        telemetry,
        intent,
    )

    print("\n[EXPLORING]")
    print(result)

    assert result.enabled is False
    assert result.is_lost is False
    assert result.goal_id is None


# ============================================================
# Test 2
# 목표를 향해 정상적으로 이동하는 경우.
#
# - GoalDistance 지속 감소
# - Region 반복 없음
# - Backtracking 없음
# - Camera Scan 없음
#
# 따라서 LostScore가 낮아야 한다.
# ============================================================

def test_normal_navigation():

    runtime = LostnessRuntime()

    session_id = "TEST_NORMAL"

    last_result = None

    for second in range(0, 12):

        telemetry = make_telemetry(
            session_id=session_id,
            sequence=second + 1,
            timestamp=float(second),

            # 매초 150cm씩 목표에 접근
            goal_distance=3000.0 - second * 150.0,

            region_id="A",
            camera_yaw=0.0,

            speed=150.0,
        )

        intent = make_intent(
            session_id=session_id,
            sequence=second + 1,
            timestamp=float(second),

            mode=IntentMode.COMMITTED,
            goal_id="Tower",
            goal_epoch=1,
        )

        last_result = runtime.update(
            telemetry,
            intent,
        )

        print(
            f"[NORMAL {second:02d}s] "
            f"{last_result}"
        )

    assert last_result is not None

    assert last_result.enabled is True
    assert last_result.is_lost is False

    print(
        "\nNORMAL FINAL SCORE:",
        last_result.lost_score,
    )


# ============================================================
# Test 3
# 명백하게 길을 잃은 패턴을 강제로 만든다.
#
# - 목표와 계속 멀어짐
# - Region 반복 방문
# - 계속 Backtracking
# - Camera를 크게 회전
#
# 현재 Mock Weighted 공식에서 높은 점수가 나와야 한다.
# ============================================================

def test_lost_navigation():

    runtime = LostnessRuntime()

    session_id = "TEST_LOST"

    regions = [
        "A",
        "B",
        "A",
        "B",
        "A",
        "B",
        "A",
        "B",
        "A",
        "B",
        "A",
        "B",
    ]

    last_result = None

    for second in range(0, 12):

        telemetry = make_telemetry(
            session_id=session_id,
            sequence=second + 1,
            timestamp=float(second),

            # 매초 목표에서 100cm씩 멀어진다.
            goal_distance=2000.0 + second * 100.0,

            # A ↔ B 반복 이동
            region_id=regions[second],

            # 매초 120도씩 Camera Scan
            camera_yaw=float(
                (second * 120) % 360
            ),

            # 정지가 아니라 실제 이동 중
            speed=100.0,
        )

        intent = make_intent(
            session_id=session_id,
            sequence=second + 1,
            timestamp=float(second),

            mode=IntentMode.COMMITTED,
            goal_id="Tower",
            goal_epoch=1,
        )

        last_result = runtime.update(
            telemetry,
            intent,
        )

        print(
            f"[LOST {second:02d}s] "
            f"{last_result}"
        )

    assert last_result is not None

    assert last_result.enabled is True
    assert last_result.is_lost is True

    print(
        "\nLOST FINAL SCORE:",
        last_result.lost_score,
    )


# ============================================================
# Run
# ============================================================

if __name__ == "__main__":

    print("=" * 60)
    print("Lostness Runtime Test")
    print("=" * 60)

    test_exploring()
    test_normal_navigation()
    test_lost_navigation()

    print()
    print("=" * 60)
    print("ALL TESTS PASSED")
    print("=" * 60)
