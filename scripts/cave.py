# SPDX-License-Identifier: GPL-2.0-or-later
"""Code caves in the 1.09 eboot: a minimal x86-64 assembler for rip-relative code and the free
tail of the code segment's last page. Taken from Supermedo/bloodborne_pc scripts/quit_menu.py
(its Code class and segment check); the Mac port's menus are runtime hooks, so the whole page
from CAVE to CAVE_END is free for the code patches (cloth_time.py, cloth.py, ...)."""
import struct

EBOOT_BASE = 0x400000
CODE_END = 0x50D96DC                      # end of the code segment (image offset)
CAVE = 0x50D9700
CAVE_END = (CODE_END + 0xFFF) & ~0xFFF    # 0x50DA000: the end of that 4 KiB page


def rel32(at, end, target):
    return struct.pack('<i', target - (at + end))


class Code:
    """Machine code placed at an image offset, with rip-relative references."""

    def __init__(self, offset):
        self.offset, self.data, self.messages = offset, bytearray(), []

    @property
    def here(self):
        return self.offset + len(self.data)

    def raw(self, hexbytes):
        self.data += bytes.fromhex(hexbytes)

    def call(self, target):
        self.data += b'\xe8' + struct.pack('<i', target - (self.here + 5))

    def jmp(self, target):
        self.data += b'\xe9' + struct.pack('<i', target - (self.here + 5))

    def lea(self, prefix, target):  # prefix: '488d3d' (rdi), '488d05' (rax)
        self.data += bytes.fromhex(prefix) + struct.pack('<i', target - (self.here + 7))


def check_segments(segments):
    """segments: [(start, end)] of the eboot's PT_LOADs, as image offsets. Raises unless the code
    segment ends at CODE_END and nothing else lies in the rest of its page."""
    if not any(end == CODE_END for _, end in segments) or \
            any(start < CAVE_END and end > CODE_END for start, end in segments if end != CODE_END):
        raise ValueError('Code caves: unexpected code segment layout')
