"""Unreal telemetry CSV -> per-frame HybridAlgorithm diagnostics CSV.

Place in project/tools/, next to app/ in the project root.
Runs the same HybridAlgorithm used in production, but does not change
LostnessRuntime or the original TEST_HYBRID.py.
Writes CSV to tools/output/ by default; requires only Python stdlib.

From project root:
    py tools/EXPORT_HYBRID_CSV.py telemetry_20261007_070639.csv
    py tools/EXPORT_HYBRID_CSV.py source.csv --out tools/output/custom.csv
    py tools/EXPORT_HYBRID_CSV.py source.csv --all-frames
"""

import argparse
import csv
import math
import sys
from pathlib import Path

# py tools/EXPORT_HYBRID_CSV.py 로 실행해도 app/ 패키지를 찾도록 설정
PROJECT_ROOT = Path(__file__).resolve().parent.parent
if str(PROJECT_ROOT) not in sys.path:
    sys.path.insert(0, str(PROJECT_ROOT))

from app.algorithms.hybrid import HybridAlgorithm
from app.config import HybridConfig
from app.types import IntentMode, IntentState, TelemetryFrame, Vec3


COLUMNS = [
    'session_id', 'sequence', 'timestamp', 'goal_epoch', 'goal_id', 'intent_mode',
    'enabled', 'in_grace_period', 'is_lost', 'phase', 'lost_score', 'lost_threshold',
    'E', 'H', 'R', 'weight_E', 'weight_H', 'weight_R',
    'weighted_E', 'weighted_H', 'weighted_R',
    'term_E', 'term_H', 'term_R', 'sum_of_terms', 'score_preview',
    'window_samples', 'window_seconds', 'revisit_events',
    'traveled_window_cm', 'net_progress_cm',
    'player_x_cm', 'player_y_cm', 'player_z_cm', 'goal_distance_cm',
]


def read_telemetry(path: Path, all_frames: bool, sample_seconds: float):
    with path.open(encoding='utf-8-sig', newline='') as handle:
        reader = csv.DictReader(handle)
        required = {
            'session_elapsed_seconds', 'player_x_cm', 'player_y_cm',
            'player_z_cm', 'current_objective_id', 'objective_distance_cm',
            'camera_pitch_deg', 'camera_yaw_deg',
        }
        missing = required.difference(reader.fieldnames or [])
        if missing:
            raise ValueError('입력 CSV에 필요한 컬럼이 없습니다: ' + ', '.join(sorted(missing)))

        selected = []
        seen_buckets = set()
        for row in reader:
            t = float(row['session_elapsed_seconds'])
            if not all_frames:
                bucket = math.floor(t / sample_seconds + 1e-9)
                if bucket in seen_buckets:
                    continue
                seen_buckets.add(bucket)
            selected.append(row)
        return selected


def export(source: Path, target: Path, *, all_frames=False, sample_seconds=1.0):
    source = source.resolve()
    target = target.resolve()
    if source == target:
        raise ValueError('입력 CSV를 덮어쓸 수 없습니다. --out 경로를 바꿔주세요.')
    if sample_seconds <= 0:
        raise ValueError('sample-seconds는 0보다 커야 합니다.')

    telemetry_rows = read_telemetry(source, all_frames, sample_seconds)
    algorithm = HybridAlgorithm(HybridConfig())  # 중앙 config의 실제 값 사용
    if not hasattr(algorithm, 'get_diagnostics'):
        raise RuntimeError('hybrid.py에 HYBRID_DIAGNOSTICS.patch를 먼저 적용해야 합니다.')

    session_id = source.stem
    previous_position = None
    previous_timestamp = None
    previous_goal = None
    goal_epoch = 0
    lost_ticks = 0
    active_ticks = 0
    output_rows = []

    for sequence, row in enumerate(telemetry_rows, 1):
        timestamp = float(row['session_elapsed_seconds'])
        position = Vec3(
            float(row['player_x_cm']),
            float(row['player_y_cm']),
            float(row['player_z_cm']),
        )
        distance_cm = float(row['objective_distance_cm'])
        goal_id = row['current_objective_id'].strip() or None
        # 기존 TEST_HYBRID.py와 동일: 유효한 목표 거리가 없으면 EXPLORING으로 가정
        if not math.isfinite(distance_cm) or distance_cm < 0:
            goal_id = None
        if goal_id != previous_goal:
            goal_epoch += 1
            previous_goal = goal_id

        speed_cm_s = 0.0
        if previous_position is not None and previous_timestamp is not None:
            dt = timestamp - previous_timestamp
            if dt > 0:
                speed_cm_s = math.dist(
                    (position.x, position.y, position.z), previous_position
                ) / dt
        previous_position = (position.x, position.y, position.z)
        previous_timestamp = timestamp

        frame = TelemetryFrame(
            session_id=session_id,
            sequence=sequence,
            timestamp=timestamp,
            position=position,
            velocity_cm_s=Vec3(speed_cm_s, 0.0, 0.0),
            camera_yaw=float(row['camera_yaw_deg']),
            camera_pitch=float(row['camera_pitch_deg']),
            region_id=None,
            poi_nav_distance_cm={goal_id: distance_cm} if goal_id is not None else {},
        )
        mode = IntentMode.COMMITTED if goal_id else IntentMode.EXPLORING
        intent = IntentState(
            session_id=session_id,
            based_on_sequence=sequence,
            timestamp=timestamp,
            mode=mode,
            goal_id=goal_id,
            goal_epoch=goal_epoch,
        )
        result = algorithm.update(frame, intent)
        snapshot = algorithm.get_diagnostics()
        if result.enabled:
            phase = 'ACTIVE'
        elif result.in_grace_period:
            phase = 'GRACE'
        elif mode == IntentMode.EXPLORING:
            phase = 'EXPLORING'
        else:
            phase = 'WARMUP_OR_NO_DATA'

        # enabled=True인 프레임은 공식과 진단값이 동일해야 한다.
        if result.enabled:
            if snapshot['score_preview'] is None:
                raise AssertionError(f'seq={sequence}: 진단 피처가 없습니다.')
            if not math.isclose(
                result.lost_score, snapshot['score_preview'], abs_tol=1e-9
            ):
                raise AssertionError(f'seq={sequence}: 실제 Score와 진단 Score가 다릅니다.')
            active_ticks += 1
            lost_ticks += int(result.is_lost)

        record = {
            'session_id': session_id,
            'sequence': sequence,
            'timestamp': timestamp,
            'goal_epoch': result.goal_epoch,
            'goal_id': result.goal_id or '',
            'intent_mode': mode.value,
            'enabled': result.enabled,
            'in_grace_period': result.in_grace_period,
            'is_lost': result.is_lost,
            'phase': phase,
            'lost_score': result.lost_score,
            'lost_threshold': algorithm.config.lost_threshold,
            'player_x_cm': position.x,
            'player_y_cm': position.y,
            'player_z_cm': position.z,
            'goal_distance_cm': distance_cm if goal_id else None,
        }
        record.update(snapshot)
        output_rows.append(record)

    target.parent.mkdir(parents=True, exist_ok=True)
    with target.open('w', encoding='utf-8-sig', newline='') as handle:
        writer = csv.DictWriter(handle, fieldnames=COLUMNS, extrasaction='ignore')
        writer.writeheader()
        writer.writerows(output_rows)

    print(f'[DONE] {target}')
    print(f'입력={len(telemetry_rows)}프레임, 평가 가능={active_ticks}, Lost={lost_ticks}')
    print('주의: goal_id / goal_epoch는 CSV의 퀘스트 목표를 이용한 모의 Intent입니다.')
    print('E/H/R은 Grace/Warmup에도 참고용으로 계산될 수 있지만, 이때 실제 score는 0입니다.')
    return target


def main():
    parser = argparse.ArgumentParser(description='Hybrid Lostness 프레임별 진단 CSV 생성')
    parser.add_argument('input', type=Path, help='Unreal 텔레메트리 원본 CSV')
    parser.add_argument('--out', type=Path, help='저장할 진단 CSV 경로')
    parser.add_argument('--all-frames', action='store_true', help='원본 10Hz 등 모든 행을 사용')
    parser.add_argument('--sample-seconds', type=float, default=1.0,
                        help='첫 프레임을 선택할 구간 간격 (기본 1.0초)')
    args = parser.parse_args()
    source = args.input
    if not source.is_file():
        parser.error(f'파일이 없습니다: {source}')
    out = args.out or (Path(__file__).resolve().parent / 'output' / (source.stem + '_hybrid_diagnostics.csv'))
    export(source, out, all_frames=args.all_frames, sample_seconds=args.sample_seconds)


if __name__ == '__main__':
    main()
