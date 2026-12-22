"""Aggregate native-renderer production source for text-extraction host tests.

The native frame frontend was split into several translation units
(r_native_frame.c plus r_native_*.c seams). Tests that slice production text
for a symbol should read this aggregate instead of one file, so moving a
function between the frame TUs does not silently break them. File order is
stable: r_native_frame.c first, then the remaining files sorted by name.
"""
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path


FRAME_SOURCE = Path('src/renderer/r_native_frame.c')


def frame_sources(root):
    """Return the ordered list of native frame-frontend source files.

    Excludes the provider layer (r_native_sst_*) and the lifecycle TU: they
    are separate subsystems with their own test sources, and lifecycle holds
    a static helper name that also exists in the provider.
    """
    renderer = Path(root) / 'src/renderer'
    frame = renderer / 'r_native_frame.c'
    if not frame.is_file():
        raise ValueError('missing ' + str(frame))
    others = sorted(path for path in renderer.glob('r_native_*.c')
                    if path != frame
                    and not path.name.startswith('r_native_sst_')
                    and path.name != 'r_native_lifecycle.c')
    return [frame, *others]


def production_source(root):
    """Return the concatenated text of the native frame-family sources."""
    return '\n'.join(path.read_text(encoding='utf-8')
                     for path in frame_sources(root))
