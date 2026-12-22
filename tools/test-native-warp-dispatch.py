"""Lock the NB-05 warp failure semantics at the dispatch boundary.

The warp result is consumed at dispatch: a 0 return with no frame failure
is a validation skip (invalid/oversized viewport, logged once by the warp)
and presents unwarped, while LFB-stage failures fail/quarantine the frame
inside the warp and surface at the overlay check. This guards against
regressing to a discarded result or to quarantine-on-skip semantics.
"""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import importlib.util
from pathlib import Path

from native_production_source import production_source


ROOT = Path(__file__).resolve().parents[1]


def module(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'tools' / (name + '.py'))
    instance = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(instance)
    return instance


def require(condition, message):
    if not condition:
        raise ValueError(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.parse_args()
    dispatch = (ROOT / 'src/renderer/r_main.c').read_text(encoding='utf-8')
    frame = production_source(ROOT)
    extract = module('test-native-texture-oracle').function

    require('(void)R_NativeFrameWarpScreen' not in dispatch,
            'dispatch must not discard the warp result')
    require('R_NativeFrameWarpScreen () && !R_NativeEngineFrameFailed ()' in dispatch,
            'dispatch must distinguish validation skips from failed frames')
    require('NB-05 semantics' in dispatch,
            'dispatch must keep the warp semantics documented at the call site')

    warp = extract(frame, 'R_NativeFrameWarpScreen', 'int')
    require('frame_warp_failure' in warp,
            'LFB-stage warp failures must keep the quarantine path')
    require(warp.index('frame_warp_failure') > warp.index('return 0;'),
            'validation returns must precede the LFB failure path')
    require(warp.count('return 0;') >= 3,
            'validation skips must stay explicit early returns')
    require('r_native_frame_warp_failure_reported' in warp,
            'validation skips must keep their log-once reporting')

    print('Native warp-dispatch PASS: consumed result, validation-skip vs quarantine semantics locked')


if __name__ == '__main__':
    main()
