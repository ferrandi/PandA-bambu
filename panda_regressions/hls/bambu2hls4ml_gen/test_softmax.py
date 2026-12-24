import pytest
from tensorflow.keras.layers import Activation, Input
from tensorflow.keras.models import Sequential


@pytest.mark.parametrize('io_type', ['io_stream', 'io_parallel'])
def test_softmax(io_type, run_bambu):
    run_bambu(Sequential([Input(shape=(8,)), Activation('softmax')]), io_type)
