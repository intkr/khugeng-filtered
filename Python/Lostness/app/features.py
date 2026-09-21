from collections import Counter
from collections.abc import Sequence

from app.config import SETTINGS
from app.schemas import LostnessFeatures, TelemetryFrame


def clamp01(value: float) -> float:
    return max(0.0, min(1.0, value))


def shortest_angle_delta_deg(a: float, b: float) -> float:
    """
    예:
    179 -> -179 를 358도로 계산하지 않고
    2도로 계산한다.
    """
    return (b - a + 180.0) % 360.0 - 180.0


def _goal_distance(
    frame: TelemetryFrame,
    goal_id: str,
) -> float:
    return frame.poi_nav_distance_cm[goal_id]


def extract_features(
    frames: Sequence[TelemetryFrame],
    goal_id: str,
) -> LostnessFeatures:

    if len(frames) < 2:
        return LostnessFeatures(
            window_seconds=0.0,
            progress_rate_cm_s=0.0,
            progress_failure=0.0,
            revisit_count=0,
            revisit_score=0.0,
            backtracking_score=0.0,
            hesitation_ratio=0.0,
            camera_scan_score=0.0,
            no_progress_duration_s=0.0,
        )

    first = frames[0]
    last = frames[-1]

    duration = max(
        last.timestamp - first.timestamp,
        0.001,
    )

    # --------------------------------
    # 1. Goal Progress
    # --------------------------------

    start_distance = _goal_distance(first, goal_id)
    end_distance = _goal_distance(last, goal_id)

    # +이면 목표에 접근
    progress_cm = start_distance - end_distance

    progress_rate = progress_cm / duration

    positive_progress_rate = max(
        0.0,
        progress_rate,
    )

    progress_success = clamp01(
        positive_progress_rate
        / SETTINGS.GOOD_PROGRESS_CM_S
    )

    progress_failure = 1.0 - progress_success

    # --------------------------------
    # 2. Hesitation / Stop
    # --------------------------------

    stopped_frames = sum(
        1
        for frame in frames
        if frame.speed_cm_s <= SETTINGS.STOP_SPEED_CM_S
    )

    hesitation_ratio = (
        stopped_frames / len(frames)
    )

    # --------------------------------
    # 3. Region Revisit
    # --------------------------------

    # 같은 Region에 계속 서 있는 것은
    # 재방문이 아니므로 연속 중복 제거
    region_sequence: list[str] = []

    for frame in frames:
        if (
            not region_sequence
            or region_sequence[-1] != frame.region_id
        ):
            region_sequence.append(frame.region_id)

    region_counts = Counter(region_sequence)

    revisit_count = sum(
        max(0, count - 1)
        for count in region_counts.values()
    )

    revisit_score = clamp01(
        revisit_count
        / SETTINGS.REVISIT_FULL_COUNT
    )

    # --------------------------------
    # 4. Backtracking
    # --------------------------------

    away_steps = 0
    moving_steps = 0

    last_progress_timestamp = first.timestamp

    for previous, current in zip(
        frames[:-1],
        frames[1:],
    ):
        previous_distance = _goal_distance(
            previous,
            goal_id,
        )
        current_distance = _goal_distance(
            current,
            goal_id,
        )

        delta = (
            current_distance
            - previous_distance
        )

        if current.speed_cm_s > SETTINGS.STOP_SPEED_CM_S:
            moving_steps += 1

            # 목표에서 유의미하게 멀어짐
            if (
                delta
                > SETTINGS.PROGRESS_STEP_EPS_CM
            ):
                away_steps += 1

        # 목표에 유의미하게 접근했는가?
        if (
            previous_distance
            - current_distance
            > SETTINGS.PROGRESS_STEP_EPS_CM
        ):
            last_progress_timestamp = (
                current.timestamp
            )

    if moving_steps > 0:
        backtracking_score = (
            away_steps / moving_steps
        )
    else:
        backtracking_score = 0.0

    no_progress_duration = max(
        0.0,
        last.timestamp - last_progress_timestamp,
    )

    # --------------------------------
    # 5. Camera Scan
    # --------------------------------

    total_yaw_rotation = 0.0

    for previous, current in zip(
        frames[:-1],
        frames[1:],
    ):
        total_yaw_rotation += abs(
            shortest_angle_delta_deg(
                previous.camera_yaw,
                current.camera_yaw,
            )
        )

    camera_scan_score = clamp01(
        total_yaw_rotation
        / SETTINGS.CAMERA_SCAN_FULL_DEG
    )

    return LostnessFeatures(
        window_seconds=duration,

        progress_rate_cm_s=progress_rate,
        progress_failure=progress_failure,

        revisit_count=revisit_count,
        revisit_score=revisit_score,

        backtracking_score=backtracking_score,

        hesitation_ratio=hesitation_ratio,

        camera_scan_score=camera_scan_score,

        no_progress_duration_s=no_progress_duration,
    )