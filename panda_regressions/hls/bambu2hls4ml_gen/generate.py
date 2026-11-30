#!/usr/bin/env python3
import argparse
import os
import sys
import traceback
import xml.etree.ElementTree as ET
from collections import deque
from pathlib import Path

import numpy as np
import tensorflow as tf
from tensorflow.keras.layers import Activation, Conv1D, Conv2D, Dense, Input
from tensorflow.keras.models import Sequential

import hls4ml

N_SAMPLES = 5
LOG_TAIL = 300


def dense():
    return Sequential([Input(shape=(16,)), Dense(8), Activation('relu'), Dense(4)])


def conv1d():
    return Sequential([Input(shape=(16, 2)), Conv1D(4, 3), Activation('relu')])


def conv2d():
    return Sequential([Input(shape=(8, 8, 1)), Conv2D(4, (3, 3)), Activation('relu')])


MODELS = {'dense': dense, 'conv1d': conv1d, 'conv2d': conv2d}


def run_model(name, outdir):
    tf.keras.utils.set_random_seed(0)
    model = MODELS[name]()

    x = np.random.rand(N_SAMPLES, *model.input_shape[1:]).astype(np.float32)
    y = model.predict(x, verbose=0)

    prj_dir = outdir / name
    prj_dir.mkdir(parents=True, exist_ok=True)
    np.save(prj_dir / 'input.npy', x)
    np.save(prj_dir / 'output.npy', y)

    config = hls4ml.utils.config_from_keras_model(model, granularity='model', backend='Bambu')
    hls_model = hls4ml.converters.convert_from_keras_model(
        model,
        hls_config=config,
        output_dir=str(prj_dir),
        project_name=name,
        backend='Bambu',
        io_type='io_stream',
        input_data_tb=str(prj_dir / 'input.npy'),
        output_data_tb=str(prj_dir / 'output.npy'),
    )
    hls_model.write()
    hls_model.build(reset=True, csim=True, synth=True, cosim=True, log_to_stdout=False)


def log_tail(prj_dir, error):
    text = ''
    for log in ('build_stdout.log', 'build_stderr.log'):
        path = prj_dir / log
        if path.exists():
            with open(path, errors='replace') as f:
                text += f'--- {log}\n' + ''.join(deque(f, maxlen=LOG_TAIL))
    return text + '--- exception\n' + error


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('-o', '--outdir', default='out_bambu2hls4ml_gen')
    parser.add_argument('--junitdir')
    parser.add_argument('models', nargs='*', default=list(MODELS))
    args = parser.parse_args()

    unknown = [m for m in args.models if m not in MODELS]
    if unknown:
        parser.error(f'unknown models: {", ".join(unknown)}')

    outdir = Path(args.outdir).resolve()
    outdir.mkdir(parents=True, exist_ok=True)

    testsuites = ET.Element('testsuites')
    testsuite = ET.SubElement(testsuites, 'testsuite', {'name': 'bambu2hls4ml_gen', 'tests': str(len(args.models))})
    failures = 0

    for name in args.models:
        print(f'[{name}] running', flush=True)
        testcase = ET.SubElement(testsuite, 'testcase', {'classname': 'bambu2hls4ml_gen', 'name': name})
        try:
            run_model(name, outdir)
            print(f'[{name}] PASS', flush=True)
        except Exception:
            failures += 1
            tail = log_tail(outdir / name, traceback.format_exc())
            print(f'[{name}] FAIL\n{tail}', flush=True)
            ET.SubElement(testcase, 'failure', {'type': 'FAILURE'})
            ET.SubElement(testcase, 'stdout').text = tail

    testsuite.set('failures', str(failures))
    testsuites.set('failures', str(failures))
    junitdir = Path(args.junitdir) if args.junitdir else outdir
    junitdir.mkdir(parents=True, exist_ok=True)
    ET.indent(testsuites)
    ET.ElementTree(testsuites).write(junitdir / 'test_report.xml', encoding='utf-8')

    print(f'{len(args.models) - failures}/{len(args.models)} passed')
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
