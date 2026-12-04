# 모델 로드(서버 시작 시 1회) + Intent 예측

from pathlib import Path
import json, joblib

ROOT = Path(__file__).resolve().parent.parent

class IntentPredictor:
    def __init__(self):
        self.model = joblib.load(ROOT / "models/intent_rf.joblib")
        self.feature_names = json.loads((ROOT / "feature_spec.json").read_text())["features"]

    def predict(self, features: dict, now: float | None = None, goal_distance_cm: float | None = None,
                nearest_poi_nav_distance_cm: float | None = None) -> str:   # 인터페이스 통일용 (미사용)
        x = [[features[name] for name in self.feature_names]]  # spec 순서대로 정렬
        return str(self.model.predict(x)[0])                   # numpy.str_ → str