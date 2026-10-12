"""HybridAlgorithm 단독 실행 테스트.

기존 app/config.py 및 app/runtime.py를 건드리지 않고 새 알고리즘만 검증한다.
(실제 서버에서 선택하려면 config와 runtime에 별도 등록이 필요하다.)

저장 위치: 프로젝트 루트 (TEST_LOSTNESS.py와 같은 위치)
실행:       py TEST_HYBRID.py
CSV 재생:   py TEST_HYBRID.py telemetry_20261007_070639.csv

Python 표준 라이브러리만 사용한다.
"""

import csv
import math
import sys
from pathlib import Path
from types import SimpleNamespace

from app.algorithms.base import LostnessAlgorithm
from app.algorithms.hybrid import HybridAlgorithm
from app.types import IntentMode, IntentState, LostnessResult, TelemetryFrame, Vec3


def test_settings(**overrides):
    """현재 config.py에 HybridConfig가 없으므로 단독 테스트용 설정값만 주입한다.

    운영 설정은 추후 app/config.py의 HybridConfig에서 관리한다.
    이 테스트의 값은 알고리즘 코드에 하드코딩되지 않는다.
    """
    values = dict(
        window_seconds=20.0,
        minimum_window_seconds=6.0,
        grace_seconds=5.0,
        stop_speed_cm_s=10.0,
        movement_epsilon_cm=1.0,
        revisit_radius_cm=300.0,
        departure_radius_cm=900.0,
        anchor_spacing_cm=400.0,
        revisit_min_elapsed_seconds=8.0,
        revisit_min_travel_cm=1000.0,
        revisit_full_count=3,
        max_anchors=2000,
        weight_efficiency=0.45,
        weight_hesitation=0.40,
        weight_revisit=0.15,
        lost_threshold=0.60,
    )
    values.update(overrides)
    return SimpleNamespace(**values)


def make_frame(seq, timestamp, position=(0, 0, 0), speed=0.0,
               goal='Tower', goal_distance=2000.0, session='TEST'):
    return TelemetryFrame(
        session_id=session,
        sequence=seq,
        timestamp=float(timestamp),
        position=Vec3(*position),
        velocity_cm_s=Vec3(float(speed), 0.0, 0.0),
        camera_yaw=0.0,
        camera_pitch=0.0,
        region_id=None,  # XYZ 기반 재방문, Region ID 불필요
        poi_nav_distance_cm={goal: float(goal_distance)} if goal else {},
    )


def make_intent(seq, timestamp, goal='Tower', epoch=1, session='TEST'):
    return IntentState(
        session_id=session,
        based_on_sequence=seq,
        timestamp=float(timestamp),
        mode=IntentMode.COMMITTED if goal else IntentMode.EXPLORING,
        goal_id=goal,
        goal_epoch=epoch,
    )


def assert_close(actual, expected, tolerance=1e-5):
    assert math.isclose(actual, expected, abs_tol=tolerance), (actual, expected)


def test_exploring():
    algorithm = HybridAlgorithm(test_settings())
    assert isinstance(algorithm, LostnessAlgorithm)
    result = algorithm.update(make_frame(1, 0), make_intent(1, 0, goal=None, epoch=0))
    assert isinstance(result, LostnessResult)
    assert result.enabled is False
    assert result.is_lost is False
    assert result.goal_id is None
    print('[PASS] EXPLORING 비활성화')


def test_stationary():
    algorithm = HybridAlgorithm(test_settings())
    results = []
    for t in range(9):
        results.append(algorithm.update(
            make_frame(t + 1, t, position=(0, 0, 0), speed=0),
            make_intent(t + 1, t),
        ))
    assert results[0].in_grace_period is True
    assert results[5].enabled is False  # 5초: 최소 관측 구간이 부족함
    assert results[6].enabled is True
    assert results[8].is_lost is True
    # 정지 시 E=0, H=1, R=0 -> sqrt(0.4)=0.63246...
    assert_close(results[-1].lost_score, math.sqrt(0.40))
    print(f'[PASS] 정지+Grace+Warmup: score={results[-1].lost_score:.4f}')


def test_direct_movement():
    algorithm = HybridAlgorithm(test_settings())
    last = None
    for t in range(12):
        last = algorithm.update(
            make_frame(t + 1, t, position=(100*t, 0, 0), speed=100,
                       goal_distance=3000 - 100*t),
            make_intent(t + 1, t),
        )
    assert last is not None and last.enabled is True
    assert_close(last.lost_score, 0.0)
    assert last.is_lost is False
    print(f'[PASS] 정상 목표 접근: score={last.lost_score:.4f}')


def test_revisit_without_regions():
    algorithm = HybridAlgorithm(test_settings())
    positions = list(range(0, 4000, 500)) + list(range(3000, -1, -500))
    last = None
    for t, x in enumerate(positions):
        last = algorithm.update(
            make_frame(t + 1, t, position=(x, 0, 0), speed=500,
                       goal_distance=10000-x),
            make_intent(t + 1, t),
        )
    assert last is not None and last.enabled is True
    revisit_score = algorithm._calculate_revisit()  # 피처 자체의 작동 확인
    assert revisit_score > 0.0, revisit_score
    assert last.lost_score > math.sqrt(0.45), last.lost_score
    print(f'[PASS] XYZ 재방문: R={revisit_score:.3f}, score={last.lost_score:.4f}')


def test_goal_change():
    algorithm = HybridAlgorithm(test_settings())
    for t in range(10):
        algorithm.update(make_frame(t+1, t), make_intent(t+1, t))
    changed = algorithm.update(
        make_frame(11, 10, goal='Ruins', goal_distance=3000),
        make_intent(11, 10, goal='Ruins', epoch=2),
    )
    assert changed.goal_id == 'Ruins' and changed.goal_epoch == 2
    assert changed.in_grace_period is True
    assert changed.enabled is False
    assert len(algorithm._window) == 1
    assert not algorithm._revisit_events
    print('[PASS] Goal/Epoch 변경 시 초기화')


def test_invalid_duplicate_and_reset():
    algorithm = HybridAlgorithm(test_settings())
    first = algorithm.update(make_frame(1, 0), make_intent(1, 0))
    assert algorithm.update(make_frame(1, 0), make_intent(1, 0)) == first
    result = algorithm.update(make_frame(2, 1, goal_distance=-1), make_intent(2, 1))
    assert result.enabled is False and result.is_lost is False
    algorithm.reset()
    again = algorithm.update(make_frame(1, 0), make_intent(1, 0))
    assert again.in_grace_period is True
    print('[PASS] 중복 / 유효하지 않은 거리 / reset')


def sample_csv(path):
    with path.open('r', encoding='utf-8-sig', newline='') as f:
        rows = list(csv.DictReader(f))
    by_second = {}
    for row in rows:
        by_second.setdefault(int(float(row['session_elapsed_seconds'])), row)
    return list(by_second.values())


def replay_csv(path):
    """CSV의 quest objective를 시험용 Intent로 *가정*한다. B 예측 결과는 아니다."""
    algorithm = HybridAlgorithm(test_settings())
    prev = None
    prev_goal = None
    epoch = 0
    enabled = 0
    lost = []
    peak = (0.0, -1.0)
    rows = sample_csv(path)
    for seq, row in enumerate(rows, 1):
        t = float(row['session_elapsed_seconds'])
        pos = Vec3(float(row['player_x_cm']), float(row['player_y_cm']), float(row['player_z_cm']))
        speed = 0.0
        if prev is not None:
            dt = t - prev[0]
            if dt > 0:
                speed = math.dist((pos.x, pos.y, pos.z), prev[1]) / dt
        prev = (t, (pos.x, pos.y, pos.z))
        goal = row['current_objective_id'].strip() or None
        dist = float(row['objective_distance_cm'])
        if dist < 0:
            goal = None
        if goal != prev_goal:
            epoch += 1
            prev_goal = goal
        frame = TelemetryFrame(
            session_id='CSV_TEST', sequence=seq, timestamp=t,
            position=pos, velocity_cm_s=Vec3(speed, 0, 0),
            camera_yaw=float(row['camera_yaw_deg']),
            camera_pitch=float(row['camera_pitch_deg']),
            region_id=None,
            poi_nav_distance_cm={goal: dist} if goal else {},
        )
        intent = make_intent(seq, t, goal=goal, epoch=epoch, session='CSV_TEST')
        result = algorithm.update(frame, intent)
        if result.enabled:
            enabled += 1
            if result.lost_score > peak[1]:
                peak = (t, result.lost_score)
            if result.is_lost:
                lost.append((t, result.lost_score))

    print(f'[CSV] frames={len(rows)}, enabled={enabled}, lost_ticks={len(lost)}')
    print(f'[CSV] peak t={peak[0]:.1f}s, score={max(peak[1], 0):.4f}')
    print('[CSV] first lost:', [(round(t, 1), round(s, 4)) for t, s in lost[:10]])
    print('주의: CSV objective를 실제 B Intent 대신 사용한 시험용 재생입니다.')


def main():
    test_exploring()
    test_stationary()
    test_direct_movement()
    test_revisit_without_regions()
    test_goal_change()
    test_invalid_duplicate_and_reset()
    if len(sys.argv) > 1:
        replay_csv(Path(sys.argv[1]))
    print('\nALL HYBRID TESTS PASSED')


if __name__ == '__main__':
    main()
