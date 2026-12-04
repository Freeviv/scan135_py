from __future__ import annotations

import os
from pathlib import Path

import numpy as np
import pytest


@pytest.fixture
def rng() -> np.random.Generator:
    return np.random.default_rng(135)


@pytest.fixture
def model_file() -> Path:
    """The scanner's model file, from SCAN135_MODEL_FILE; hardware tests skip without it."""
    path = os.environ.get("SCAN135_MODEL_FILE")
    if not path:
        pytest.skip("set SCAN135_MODEL_FILE to the model file to run hardware tests")
    return Path(path)
