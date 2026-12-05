#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""A tiny IPP Everywhere printer for tests. It answers Get-Printer-Attributes
with a driverless attribute set and accepts and discards print jobs. It is
not a real printer: it is just enough for CUPS to build an IPP Everywhere
queue against it.

    mock-ipp-printer.py PORT
"""
import http.server
import socketserver
import struct
import sys

PORT = int(sys.argv[1])

def attr(tag, name, *values):
    out = b""
    for index, value in enumerate(values):
        key = name.encode() if index == 0 else b""
        if isinstance(value, bytes):
            data = value
        elif tag in (0x21, 0x23):
            data = struct.pack(">i", value)
        elif tag == 0x22:
            data = b"\x01" if value else b"\x00"
        elif tag == 0x32:
            data = struct.pack(">iib", value[0], value[1], 3)
        elif tag == 0x33:
            data = struct.pack(">ii", value[0], value[1])
        else:
            data = value.encode()
        out += struct.pack(">bh", tag, len(key)) + key + struct.pack(">h", len(data)) + data
    return out

KW, URI, CHARSET, LANG, MIME, TEXT, NAME, INT, BOOL, ENUM, RES, RANGE = (
    0x44, 0x45, 0x47, 0x48, 0x49, 0x41, 0x42, 0x21, 0x22, 0x23, 0x32, 0x33)

def printer_attributes():
    uri = "ipp://127.0.0.1:%d/ipp/print" % PORT
    return b"".join([
        attr(URI, "printer-uri-supported", uri),
        attr(KW, "uri-security-supported", "none"),
        attr(KW, "uri-authentication-supported", "none"),
        attr(NAME, "printer-name", "Mock Printer"),
        attr(TEXT, "printer-info", "Mock Printer"),
        attr(TEXT, "printer-make-and-model", "Lunduke Mock LaserWriter"),
        attr(TEXT, "printer-location", "Test bench"),
        attr(ENUM, "printer-state", 3),
        attr(KW, "printer-state-reasons", "none"),
        attr(BOOL, "printer-is-accepting-jobs", True),
        attr(KW, "ipp-versions-supported", "1.1", "2.0"),
        attr(ENUM, "operations-supported", 0x02, 0x04, 0x05, 0x06, 0x08, 0x09, 0x0A, 0x0B),
        attr(CHARSET, "charset-configured", "utf-8"),
        attr(CHARSET, "charset-supported", "utf-8"),
        attr(LANG, "natural-language-configured", "en"),
        attr(LANG, "generated-natural-language-supported", "en"),
        attr(MIME, "document-format-default", "application/octet-stream"),
        attr(MIME, "document-format-supported", "application/octet-stream", "image/pwg-raster",
             "application/pdf"),
        attr(KW, "ipp-features-supported", "ipp-everywhere"),
        attr(BOOL, "color-supported", True),
        attr(KW, "compression-supported", "none"),
        attr(KW, "pdl-override-supported", "attempted"),
        attr(INT, "copies-default", 1),
        attr(RANGE, "copies-supported", (1, 99)),
        attr(KW, "media-default", "na_letter_8.5x11in"),
        attr(KW, "media-supported", "na_letter_8.5x11in", "na_legal_8.5x14in", "iso_a4_210x297mm",
             "iso_a5_148x210mm"),
        attr(KW, "media-type-supported", "stationery", "photographic"),
        attr(KW, "media-source-supported", "main"),
        attr(KW, "sides-default", "one-sided"),
        attr(KW, "sides-supported", "one-sided", "two-sided-long-edge", "two-sided-short-edge"),
        attr(KW, "print-color-mode-default", "color"),
        attr(KW, "print-color-mode-supported", "auto", "monochrome", "color"),
        attr(ENUM, "print-quality-default", 4),
        attr(ENUM, "print-quality-supported", 3, 4, 5),
        attr(RES, "printer-resolution-default", (300, 300)),
        attr(RES, "printer-resolution-supported", (300, 300), (600, 600)),
        attr(RES, "pwg-raster-document-resolution-supported", (300, 300), (600, 600)),
        attr(KW, "pwg-raster-document-type-supported", "black_1", "sgray_8", "srgb_8"),
        attr(KW, "pwg-raster-document-sheet-back", "normal"),
        attr(KW, "output-bin-default", "face-down"),
        attr(KW, "output-bin-supported", "face-down"),
        attr(ENUM, "finishings-default", 3),
        attr(ENUM, "finishings-supported", 3),
        attr(ENUM, "orientation-requested-supported", 3, 4, 5, 6),
        attr(KW, "printer-kind", "document"),
        attr(TEXT, "printer-device-id",
             "MFG:Lunduke;MDL:Mock LaserWriter;CMD:PWGRaster,PDF;"),
        attr(INT, "printer-up-time", 1),
        attr(BOOL, "multiple-document-jobs-supported", False),
    ])

class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def read_body(self):
        if self.headers.get("Transfer-Encoding", "").lower() == "chunked":
            data = b""
            while True:
                size = int(self.rfile.readline().strip().split(b";")[0], 16)
                if size == 0:
                    self.rfile.readline()
                    break
                data += self.rfile.read(size)
                self.rfile.readline()
            return data
        return self.rfile.read(int(self.headers.get("Content-Length", "0")))

    def do_POST(self):
        body = self.read_body()
        if len(body) < 8:
            self.send_response(400)
            self.end_headers()
            return
        version, op, request_id = struct.unpack(">hhi", body[:8])
        status = 0
        groups = attr(CHARSET, "attributes-charset", "utf-8") + attr(LANG, "attributes-natural-language", "en")
        reply = struct.pack(">hhi", 0x0200 if version >= 0x0200 else 0x0101, status, request_id)
        reply += b"\x01" + groups
        if op == 0x000B:
            reply += b"\x04" + printer_attributes()
        elif op in (0x0002, 0x0004, 0x0005, 0x0006):
            reply += b"\x02" + attr(INT, "job-id", 1) + attr(URI, "job-uri",
                                                             "ipp://127.0.0.1:%d/ipp/print/1" % PORT) + \
                attr(ENUM, "job-state", 9) + attr(KW, "job-state-reasons", "job-completed-successfully")
        elif op == 0x0009:
            reply += b"\x02" + attr(INT, "job-id", 1) + attr(ENUM, "job-state", 9)
        reply += b"\x03"
        self.send_response(200)
        self.send_header("Content-Type", "application/ipp")
        self.send_header("Content-Length", str(len(reply)))
        self.end_headers()
        self.wfile.write(reply)

class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True

Server(("127.0.0.1", PORT), Handler).serve_forever()
