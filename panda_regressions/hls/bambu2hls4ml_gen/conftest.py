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


@pytest.fixture(scope='session')
def outdir(request):
    path = Path(request.config.getoption('--outdir')).resolve()
    path.mkdir(parents=True, exist_ok=True)
    return path


@pytest.fixture(autouse=True)
def seed():
    tf.keras.utils.set_random_seed(0)


def report_failure(prj_dir, error):
    # The command and the paths of the runner are only useful in failure.log
    lines = [line for line in error.splitlines() if not re.match(r'\s+(command|directory|std\w+ log): ', line)]
    summary, details = lines[:5], lines[5:]
    for log in ('build_stdout.log', 'build_stderr.log'):
        path = prj_dir / log
        if path.exists():
            details += path.read_text(errors='replace').splitlines()
    errors = [line for line in details if re.search(r'error:|error ->|%error|undefined reference', line, re.IGNORECASE)]

    # collect-post-mortem.sh archives the directories that contain a failure.log
    (prj_dir / 'failure.log').write_text('\n'.join([error] + errors) + '\n')
    pytest.fail('\n'.join(summary + errors[:MAX_ERROR_LINES]), pytrace=False)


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
    return hls_model.build(csim=True, synth=True, cosim=True, log_to_stdout=False, args=['--simulator=VERILATOR'])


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
            assert len(result['CSimResults']) == N_SAMPLES
            np.testing.assert_array_equal(result['CosimResults'], result['CSimResults'])
        except Exception as e:
            error = f'{type(e).__name__}: {e}'

        if error:
            report_failure(prj_dir, error)

    return run
