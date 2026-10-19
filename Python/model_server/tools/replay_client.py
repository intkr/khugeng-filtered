# tools/replay_client.py
# 녹화된 CSV를 1Hz로 다운샘플링해 1초마다 서버로 전송 (가짜 Unreal)
# CSV → TelemetryFrame 변환은 training/preprocess_features.py와 같은 함수를 쓴다.
#
#   python tools/replay_client.py                          # logs/telemetry_20261007_070639.csv
#   python tools/replay_client.py --csv logs/X.csv --interval 0   # 대기 없이 전송
#   python tools/replay_client.py --csv logs/X.csv --external     # INTENT_SOURCE=external 서버, goal_id 컬럼으로 Intent 주입

import argparse, sys, time
from pathlib import Path
import requests

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from app import features                                                        # noqa: E402
from app.schemas import TickResponse, IntentAck                                 # noqa: E402
from training.preprocess_features import load_csv, downsample, poi_columns, row_to_frame, _opt_str   # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("--csv", type=Path, default=ROOT / "logs/telemetry_20261007_070639.csv")
ap.add_argument("--session", help="session_id (기본: 파일 이름)")
ap.add_argument("--url", default="http://127.0.0.1:8000")
ap.add_argument("--interval", type=float, default=1.0, help="전송 간격(초)")
ap.add_argument("--external", action="store_true",
                help="INTENT_SOURCE=external 서버용. CSV goal_id가 바뀌면 /v1/intent/*로 주입 (가짜 B)")
args = ap.parse_args()

sid = args.session or args.csv.stem
df = downsample(load_csv(args.csv), features.SAMPLE_RATE_HZ)
pois = poi_columns(df)
if args.external and "goal_id" not in df.columns:
    sys.exit(f"--external에는 goal_id 컬럼이 필요합니다: {args.csv}")


def inject_goal(seq: int, ts: float, old: str | None, new: str | None, epoch: int) -> int:
    """CSV goal_id 변경 → Intent 주입. 서버에 반영된 goal_epoch 반환"""
    base = {"session_id": sid, "based_on_sequence": seq, "timestamp": ts}
    if new is None:
        path, body = "state", {**base, "mode": "EXPLORING", "goal_epoch": epoch}
    else:
        path, body = "goal-changed", {**base, "old_goal_id": old, "new_goal_id": new, "goal_epoch": epoch + 1}
    r = requests.post(f"{args.url}/v1/intent/{path}", json=body, timeout=2)
    r.raise_for_status()
    ack = IntentAck.model_validate(r.json())
    if not ack.accepted:
        raise RuntimeError(f"seq {seq}: Intent 주입 거부 {body}")
    print(f"     inject {old} → {new} (epoch {ack.intent.goal_epoch})")
    return ack.intent.goal_epoch


requests.post(f"{args.url}/v1/session/{sid}/reset", timeout=2).raise_for_status()

goal, epoch = None, 0
for seq, (_, row) in enumerate(df.iterrows(), start=1):
    frame = row_to_frame(row, seq, sid, pois)
    if args.external and (new_goal := _opt_str(row["goal_id"])) != goal:
        epoch, goal = inject_goal(seq, frame.timestamp, goal, new_goal, epoch), new_goal
    body = frame.model_dump()
    t0 = time.perf_counter()
    r = requests.post(f"{args.url}/v1/telemetry", json=body, timeout=2)
    ms = (time.perf_counter() - t0) * 1000
    r.raise_for_status()
    res = TickResponse.model_validate(r.json())          # R3 형식 확인
    i, l = res.intent, res.lostness
    print(f"{seq:3d}  {i.mode:<9} goal={i.goal_id!s:<6} epoch={i.goal_epoch}  "
          f"score={l.lost_score:.2f} lost={l.is_lost!s:<5} grace={l.in_grace_period!s:<5} "
          f"reason={l.reason:<12} {ms:5.1f}ms")
    time.sleep(args.interval)
