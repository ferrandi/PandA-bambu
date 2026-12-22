import os
import re
import shutil
from pathlib import Path

os.environ.setdefault('TF_CPP_MIN_LOG_LEVEL', '3')

import numpy as np
import pytest
import tensorflow as tf

import hls4ml

N_SAMPLES = 5
MAX_ERROR_LINES = 10


def pytest_addoption(parser):
    parser.addoption('--outdir', default='out_bambu2hls4ml_gen', help='directory of the generated hls4ml projects')


def pytest_configure(config):
    config.addinivalue_line('markers', 'quick: subset run by the minimal workflow')


@pytest.fixture(scope='session')
def outdir(request):
    path = Path(request.config.getoption('--outdir')).resolve()
    path.mkdir(parents=True, exist_ok=True)
    return path


@pytest.fixture(autouse=True)
def seed():
    tf.keras.utils.set_random_seed(0)


def log_errors(prj_dir):
    lines = []
    for log in ('build_stdout.log', 'build_stderr.log'):
        path = prj_dir / log
        if path.exists():
            with open(path, errors='replace') as f:
                lines += [line for line in f if line.lower().startswith('error')]
    return ''.join(lines[:MAX_ERROR_LINES])


def convert_and_build(model, prj_dir, project_name, io_type, strategy, reuse_factor):
    x = np.random.rand(N_SAMPLES, *model.input_shape[1:]).astype(np.float32)
    np.save(prj_dir / 'input.npy', x)
    np.save(prj_dir / 'output.npy', model.predict(x, verbose=0))

    config = hls4ml.utils.config_from_keras_model(model, granularity='model', backend='Bambu')
    config['Model']['Strategy'] = strategy
    config['Model']['ReuseFactor'] = reuse_factor
    hls_model = hls4ml.converters.convert_from_keras_model(
        model,
        hls_config=config,
        output_dir=str(prj_dir),
        project_name=project_name,
        backend='Bambu',
        io_type=io_type,
        input_data_tb=str(prj_dir / 'input.npy'),
        output_data_tb=str(prj_dir / 'output.npy'),
    )
    hls_model.write()
    return hls_model.build(csim=True, synth=True, cosim=True, log_to_stdout=False)


@pytest.fixture
def run_bambu(request, outdir):
    project_name = re.sub(r'\W+', '_', request.node.name).strip('_').lower()
    prj_dir = outdir / project_name
    shutil.rmtree(prj_dir, ignore_errors=True)
    prj_dir.mkdir(parents=True)

    def run(model, io_type, strategy='Latency', reuse_factor=1):
        error = None
        try:
            result = convert_and_build(model, prj_dir, project_name, io_type, strategy, reuse_factor)
        except Exception as e:
            error = str(e).splitlines()[0]

        if error:
            pytest.fail(f'{error} ({prj_dir})\n{log_errors(prj_dir)}', pytrace=False)
        assert 'CSimResults' in result and 'CosimResults' in result, f'missing results: {sorted(result)}'
        np.testing.assert_array_equal(result['CosimResults'], result['CSimResults'])

    return run
