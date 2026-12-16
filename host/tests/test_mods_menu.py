import re
import shutil
import struct
import subprocess
from pathlib import Path

import pytest

REPO = Path(__file__).resolve().parents[2]
BUILD = REPO / 'build' / 'mods_menu'


def test_one_row_menu_layout(tmp_path):
    compiler = shutil.which('cc')
    if not compiler:
        pytest.skip('host C compiler is not available')
    executable = tmp_path / 'test-layout'
    subprocess.run(
        [
            compiler,
            '-std=c11',
            '-Wall',
            '-Wextra',
            '-Werror',
            f'-I{REPO / "native/mods_menu"}',
            str(REPO / 'native/mods_menu/tests/test_layout.c'),
            '-o',
            str(executable),
        ],
        check=True,
    )
    subprocess.run([executable], check=True)


def test_payload_context_relocation_at_two_synthetic_layouts():
    payload_file = BUILD / 'payload.bin'
    offsets_file = BUILD / 'payload_offsets.h'
    relocations_file = BUILD / 'relocations.txt'
    disassembly_file = BUILD / 'payload.dis'
    symbols_file = BUILD / 'payload.sym'
    if not all(
        path.exists()
        for path in (payload_file, offsets_file, relocations_file, disassembly_file, symbols_file)
    ):
        pytest.skip('run make to build the ARM payload first')

    payload = payload_file.read_bytes()
    offsets = {
        name: int(value, 16)
        for name, value in re.findall(r'#define (MM_[A-Z_]+_OFF) 0x([0-9a-f]+)u', offsets_file.read_text())
    }
    assert 'There are no relocations' in relocations_file.read_text()
    symbols = {
        parts[2]: int(parts[0], 16)
        for line in symbols_file.read_text().splitlines()
        if len(parts := line.split()) == 3
    }
    disassembly = disassembly_file.read_text()
    adr_targets = {
        ((int(address, 16) + 4) & ~3) + int(offset)
        for address, offset in re.findall(
            r'^\s*([0-9a-f]+):\s+[0-9a-f ]+\s+adr(?:\.w)?\s+\w+,\s+#(\d+)',
            disassembly,
            re.MULTILINE,
        )
    }
    assert {
        symbols['devmem_path'],
        symbols['logc3_gamma'],
        symbols['slog2_gamma'],
        symbols['awg3_coefficients'],
    } <= adr_targets
    slog2_source = (REPO / 'native/mods_menu/payload/look_slog2.inc').read_text()
    slog2_values = [
        int(value)
        for value in re.findall(r'\d+', re.sub(r'/\*.*?\*/', '', slog2_source, flags=re.DOTALL))
    ]
    assert len(slog2_values) == 96
    assert all(0 <= value <= 1023 for value in slog2_values)
    assert slog2_values == sorted(slog2_values)
    assert (slog2_values[0], slog2_values[-1]) == (106, 852)
    context_offset = offsets['MM_CONTEXT_PTR_OFF']
    handlers = (
        offsets['MM_GET_VALUE_OFF'],
        offsets['MM_IS_GRAY_OFF'],
        offsets['MM_IS_VALUE_GRAY_OFF'],
        offsets['MM_IS_INVALID_OFF'],
        offsets['MM_SET_VALUE_OFF'],
    )
    relocated = []
    for cave_base, state_address in ((0x12000000, 0x24000000), (0x36000000, 0x48000000)):
        image = bytearray(payload)
        struct.pack_into('<I', image, context_offset, state_address)
        assert struct.unpack_from('<I', image, context_offset)[0] == state_address
        assert image[:context_offset] == payload[:context_offset]
        assert image[context_offset + 4:] == payload[context_offset + 4:]
        targets = tuple((cave_base + offset) | 1 for offset in handlers)
        assert all(target & 1 and cave_base <= (target & ~1) < cave_base + len(payload) for target in targets)
        relocated.append(bytes(image))
    assert relocated[0] != relocated[1]
