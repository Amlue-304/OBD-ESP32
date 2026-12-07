#!/usr/bin/env python3
"""Generate a project-local Bluedroid short-continuation fix; leave the SDK intact.

Backport of Espressif commit 051e0e671cb5cdc1d6ec96b2715d20b448cd7d81.
The generated source retains the upstream Apache-2.0 notice.
"""
import argparse
from pathlib import Path

def corrected_source(text):
    start = text.index('static void reassemble_and_dispatch(BT_HDR *packet)')
    before, body = text[:start], text[start:]
    old = '''        if (packet->len < HCI_ACL_PREAMBLE_SIZE + L2CAP_LENGTH_SIZE) {'''
    if old in body and 'ACL START packet too short' not in body:
        if body.count(old) != 1 or body.count('        STREAM_TO_UINT16(l2cap_length, stream);') != 1:
            raise ValueError('Unrecognized Bluedroid fragmenter; review the upstream fix.')
        body = body.replace(old, '        if (packet->len < HCI_ACL_PREAMBLE_SIZE) {', 1)
        body = body.replace('        STREAM_TO_UINT16(l2cap_length, stream);\n', '', 1)
        marker = '        if (boundary_flag == START_PACKET_BOUNDARY) {\n'
        if body.count(marker) != 1:
            raise ValueError('Unrecognized Bluedroid START handling.')
        body = body.replace(marker, marker+'''            if (packet->len < HCI_ACL_PREAMBLE_SIZE + L2CAP_LENGTH_SIZE) {
                HCI_TRACE_ERROR("ACL START packet too short for L2CAP header (len=%u)\\n", packet->len);
                osi_free(packet);
                return;
            }
            STREAM_TO_UINT16(l2cap_length, stream);
''', 1)
    else:
        # A newer SDK already carries the upstream correction. Do not patch it twice.
        boundary = body.index('if (boundary_flag == START_PACKET_BOUNDARY)')
        read = body.index('STREAM_TO_UINT16(l2cap_length, stream)')
        if 'if (packet->len < HCI_ACL_PREAMBLE_SIZE)' not in body[:boundary] or read < boundary:
            raise ValueError('Cannot verify safe ACL continuation handling in this SDK.')
    return before+body

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    fixed = corrected_source(args.source.read_text())
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if not args.output.exists() or args.output.read_text() != fixed:
        args.output.write_text(fixed)

if __name__ == '__main__':
    main()
