#!/usr/bin/env python3
#
# SPDX-FileCopyrightText: The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#
"""Write an ath10k board-2.bin from board data files.

The container is what the kernel parses in
drivers/net/wireless/ath/ath10k/core.c (ath10k_core_fetch_board_data_api_n):
the magic "QCA-ATH10K-BOARD" and its NUL padded to 4 bytes, then BOARD IEs
(id 0), each holding a BOARD_NAME (0) and a BOARD_DATA (1) sub-IE. Every IE
is a le32 id, a le32 length and the data padded to 4 bytes. The output
matches qca-swiss-army-knife's ath10k-bdencoder --create.

usage: ath10k-board2.py <out.bin> <board name>=<board data file> [...]
       ath10k-board2.py --info <board-2.bin>
"""
import hashlib
import struct
import sys

MAGIC = b'QCA-ATH10K-BOARD\0'
IE_BOARD, IE_BOARD_EXT = 0, 1
IE_BOARD_NAME, IE_BOARD_DATA = 0, 1


def pad4(data):
    return data + b'\0' * (-len(data) % 4)


def ie(ie_id, data):
    return struct.pack('<II', ie_id, len(data)) + pad4(data)


def encode(boards):
    out = pad4(MAGIC)
    for name, data in boards:
        out += ie(IE_BOARD, ie(IE_BOARD_NAME, name.encode()) + ie(IE_BOARD_DATA, data))
    return out


def iter_ies(buf):
    while len(buf) > 8:
        ie_id, length = struct.unpack_from('<II', buf)
        data = buf[8:8 + length]
        if len(data) != length:
            raise ValueError('truncated IE')
        yield ie_id, data
        buf = buf[8 + length + (-length % 4):]


def decode(buf):
    if not buf.startswith(MAGIC):
        raise ValueError('bad magic')
    boards = []
    for ie_id, body in iter_ies(buf[len(pad4(MAGIC)):]):
        if ie_id not in (IE_BOARD, IE_BOARD_EXT):
            continue
        sub = dict(iter_ies(body))
        boards.append((sub[IE_BOARD_NAME].decode(), sub[IE_BOARD_DATA]))
    return boards


def main(argv):
    if len(argv) == 3 and argv[1] == '--info':
        for name, data in decode(open(argv[2], 'rb').read()):
            print('%s  %6d  %s' % (hashlib.md5(data).hexdigest(), len(data), name))
        return 0
    if len(argv) < 3:
        print(__doc__, file=sys.stderr)
        return 1
    boards = []
    for arg in argv[2:]:
        # board names contain '=' themselves: the file is after the last one
        name, path = arg.rsplit('=', 1)
        boards.append((name, open(path, 'rb').read()))
    data = encode(boards)
    if decode(data) != boards:
        raise SystemExit('round trip failed')
    open(argv[1], 'wb').write(data)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
