import pytest
from tensorflow.keras.layers import Activation, Conv1D, Conv2D, Input
from tensorflow.keras.models import Sequential


def conv1d_model():
    return Sequential([Input(shape=(16, 2)), Conv1D(4, 3), Activation('relu')])


def conv2d_model():
    return Sequential([Input(shape=(8, 8, 1)), Conv2D(4, (3, 3)), Activation('relu')])


CONV_CASES = [
    pytest.param('io_stream', 'Latency', marks=pytest.mark.quick),
    ('io_stream', 'Resource'),
    ('io_parallel', 'Latency'),
    ('io_parallel', 'Resource'),
]


@pytest.mark.parametrize('io_type, strategy', CONV_CASES)
def test_conv1d(io_type, strategy, run_bambu):
    run_bambu(conv1d_model(), io_type, strategy)


@pytest.mark.parametrize('io_type, strategy', CONV_CASES)
def test_conv2d(io_type, strategy, run_bambu):
    run_bambu(conv2d_model(), io_type, strategy)
