#!/usr/bin/env python3
"""Video frames are let go: builds package/tests/surface_pool_host.mm around the import table of the Metal frontend and runs it.

usage: check-surface-pool-host.py [UniXNU checkout with the patches applied]"""
import pathlib
import subprocess
import sys
import tempfile

here = pathlib.Path(__file__).resolve().parent.parent
tree = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else here.parent / 'UniXNU-ci')
source = (tree / 'drivers/AdrenoMetal/NativeBridgeMetalFrontend.mm').read_text()
start = source.index('static NSMapTable<NSValue *,NBBuffer *> *gSurfaceImports;')
part = source[start:source.index("// PVRTC (PowerVR's compressed formats", start)]
with tempfile.TemporaryDirectory() as out:
    (pathlib.Path(out) / 'frontend-imports.inc').write_text(part)
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-O2', '-fobjc-arc', '-Wno-deprecated', '-I', out, '-framework', 'Foundation', '-framework', 'IOSurface',
                    str(here / 'package/tests/surface_pool_host.mm'), '-o', out + '/host'], check=True)
    sys.exit(subprocess.run([out + '/host'], timeout=60).returncode)
