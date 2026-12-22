import pytest
from tensorflow.keras.layers import Activation, Dense, Input
from tensorflow.keras.models import Sequential


def dense_model():
    return Sequential([Input(shape=(16,)), Dense(8), Activation('relu'), Dense(4)])


@pytest.mark.parametrize(
    'io_type, strategy',
    [
        pytest.param('io_stream', 'Latency', marks=pytest.mark.quick),
        ('io_stream', 'Resource'),
        ('io_parallel', 'Latency'),
        ('io_parallel', 'Resource'),
    ],
)
def test_dense(io_type, strategy, run_bambu):
    run_bambu(dense_model(), io_type, strategy)
