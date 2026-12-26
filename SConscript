# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Genitop (高通字库)
# RT-Thread SCons Build Script for GT-NanoType

import os
from building import *

cwd = GetCurrentDir()

src = Glob('src/*.c')
if not GetDepend(['PKG_GT_NANOTYPE_WITHOUT_LVGL']):
    src += Glob('adapters/lvgl/*.c')

CPPPATH = [
    os.path.join(cwd, 'include'),
    os.path.join(cwd, 'adapters', 'lvgl'),
]

LOCAL_CPPPATH = [
    os.path.join(cwd, 'src'),
]

group = DefineGroup(
    'GT-NanoType',
    src,
    depend=[''],
    CPPPATH=CPPPATH,
    LOCAL_CPPPATH=LOCAL_CPPPATH,
)

Return('group')
