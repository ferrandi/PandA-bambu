import pytest
from tensorflow.keras.layers import Input, MaxPooling1D, MaxPooling2D
from tensorflow.keras.models import Sequential


@pytest.mark.parametrize('io_type', ['io_stream', 'io_parallel'])
def test_maxpool1d(io_type, run_bambu):
    run_bambu(Sequential([Input(shape=(16, 2)), MaxPooling1D(2)]), io_type)


@pytest.mark.parametrize('io_type', ['io_stream', 'io_parallel'])
def test_maxpool2d(io_type, run_bambu):
    run_bambu(Sequential([Input(shape=(8, 8, 2)), MaxPooling2D((2, 2))]), io_type)
