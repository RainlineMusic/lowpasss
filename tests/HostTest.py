"""Load the actual release VST3 in Pedalboard and exercise plugin state and latency."""
import sys
from pathlib import Path
import numpy as np
from pedalboard import load_plugin


def check(ok, why):
    if not ok:
        raise RuntimeError(why)


bundle = str(Path(sys.argv[1]).resolve())
for i, sr in enumerate([44100, 48000, 96000, 192000, 32000, 88200, 176400, 44100, 48000, 96000]):
    p = load_plugin(bundle)
    check(p.version == '1.0.0', 'Unexpected version')
    check(set(p.parameters) == {'frequency_hz', 'bypass'}, 'Parameter mismatch')
    p.process(np.zeros((2, 8192), 'f'), sr)
    p.frequency_hz = 34.3
    p.bypass = True
    state = p.raw_state
    p.frequency_hz = 5.0
    p.bypass = False
    p.raw_state = state
    check(p.bypass and abs(p.frequency_hz - 34.3) < 0.01, 'Preset recall')
    source = np.random.default_rng(i).uniform(-.9, .9, (2, sr // 2)).astype('f')
    buf = [64, 127, 512, 2048, 4096][i % 5]
    dry = p.process(source, sr, buffer_size=buf)
    check(p.reported_latency_samples == (sr * 45 + 500) // 1000, 'Latency')
    check(np.array_equal(source, dry), 'Bypass misaligned')
    p.bypass = False
    p.frequency_hz = 30.
    y = p.process(source, sr, buffer_size=buf)
    check(np.isfinite(y).all() and np.max(np.abs(y)) <= 1., 'Invalid output')
    check(not np.array_equal(y, source), 'Filter inactive')
    print(i + 1, 'passed', sr, buf, p.reported_latency_samples)
    del p
