import numpy as np
import pytest
from tensorflow.keras.layers import BatchNormalization, Input
from tensorflow.keras.models import Sequential


def batchnorm_model():
    model = Sequential([Input(shape=(8,)), BatchNormalization()])
    # An untrained batch normalization is almost the identity
    model.set_weights([np.random.uniform(0.5, 1.5, w.shape) for w in model.get_weights()])
    return model


@pytest.mark.parametrize('io_type', ['io_stream', 'io_parallel'])
def test_batchnorm(io_type, run_bambu):
    run_bambu(batchnorm_model(), io_type)
