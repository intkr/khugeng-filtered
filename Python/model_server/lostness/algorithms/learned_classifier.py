from .learned_model import LearnedModelAlgorithm


class LearnedClassifierAlgorithm(LearnedModelAlgorithm):
    """A learned logistic or Random Forest classifier over causal window features."""

    expected_methods = ("logistic", "random_forest")
