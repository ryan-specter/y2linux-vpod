#!/usr/bin/env python3
"""A small DLNA/UPnP renderer for testing the Iridium wireless sender.

It answers SSDP M-SEARCH requests for a MediaRenderer, serves a UPnP
description with an AVTransport service, accepts SetAVTransportURI and Play,
then fetches the live WAV URL and measures the PCM it receives. The output
proves audio arrived at the receiver: sample count, peak, RMS and frequency
for the test tone.

It also serves the RAOP subset used by AirPlay: RTSP OPTIONS, ANNOUNCE,
SETUP, RECORD, SET_PARAMETER and TEARDOWN, with an unencrypted L16 RTP stream.
The AirPlay target is published separately with mDNS if desired, for example
`avahi-publish-service "Iridium Test RAOP" _raop._tcp 5000 cn=0 et=0`.

It is deliberately dependency-free (Python standard library only) and
does not play audio through the host's speakers. Run it on a computer on the
same network as the player, then choose it in Iridium's Wireless audio page.

Usage:
    python3 tools/wireless-test-receiver.py [--http-port 8080] [--advertise-ip IP]
                                                 [--raop-port 5000]

The receiver logs one line per received second and a final
RECEIVER_AUDIO_OK (DLNA) or RECEIVER_RAOP_AUDIO_OK (AirPlay) line after the
sender closes the stream.
"""

import argparse
import http.client
import http.server
import socket
import struct
import threading
import time
import urllib.parse
import xml.etree.ElementTree as ET


class State:
    def __init__(self):
        self.lock = threading.Lock()
        self.uri = ""
        self.playing = False
        self.stop = threading.Event()
        self.thread = None
        self.frames = 0
        self.bytes = 0
        self.peak = 0
        self.squares = 0
        self.zero_crossings = 0
        self.last_frames = 0
        self.last_crossings = 0
        self.rate = 0
        self.channels = 0
        self.started = 0.0


STATE = State()


def log(message):
    print(f"[receiver] {message}", flush=True)


def raop_log(message):
    print(f"[raop] {message}", flush=True)


def local_ip():
    """The address the player can reach, without sending a packet."""
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.connect(("192.0.2.1", 9))
        return sock.getsockname()[0]
    finally:
        sock.close()


class RaopState:
    """RTP counters for one unencrypted L16 RAOP stream."""

    def __init__(self):
        self.lock = threading.Lock()
        self.stop = threading.Event()
        self.sock = None
        self.thread = None
        self.frames = 0
        self.bytes = 0
        self.peak = 0
        self.squares = 0
        self.zero_crossings = 0
        self.last_frames = 0
        self.last_crossings = 0
        self.rate = 44100
        self.channels = 2
        self.started = 0.0


RAOP = RaopState()


def raop_rms():
    if RAOP.frames <= 0:
        return 0.0
    return (RAOP.squares / (RAOP.frames * RAOP.channels)) ** 0.5


def measure_rtp(payload):
    """Measure big-endian L16 samples in one RTP audio packet."""
    if len(payload) < 4:
        return
    count = len(payload) // 2
    samples = struct.unpack(">" + "h" * count, payload[: count * 2])
    RAOP.frames += count // RAOP.channels
    RAOP.bytes += len(payload)
    for sample in samples:
        value = abs(sample)
        if value > RAOP.peak:
            RAOP.peak = value
        RAOP.squares += sample * sample
    left = samples[0::2]
    for before, after in zip(left, left[1:]):
        if (before < 0) != (after < 0):
            RAOP.zero_crossings += 1


def raop_receive(sock):
    """Read RTP until the stream closes and report the decoded PCM."""
    sock.settimeout(1.0)
    RAOP.started = time.monotonic()
    RAOP.last_frames = 0
    RAOP.last_crossings = 0
    last_report = RAOP.started
    try:
        while not RAOP.stop.is_set():
            try:
                data, _ = sock.recvfrom(4096)
            except socket.timeout:
                continue
            except OSError:
                break
            if len(data) < 12:
                continue
            measure_rtp(data[12:])
            now = time.monotonic()
            if now - last_report >= 1.0:
                frames = RAOP.frames - RAOP.last_frames
                crossings = RAOP.zero_crossings - RAOP.last_crossings
                freq = crossings / 2.0 / (frames / RAOP.rate) if frames else 0
                RAOP.last_frames = RAOP.frames
                RAOP.last_crossings = RAOP.zero_crossings
                raop_log(
                    f"audio frames={RAOP.frames} bytes={RAOP.bytes} "
                    f"peak={RAOP.peak} rms={raop_rms():.1f} "
                    f"freq~{freq:.1f} Hz"
                )
                last_report = now
    finally:
        frames = RAOP.frames - RAOP.last_frames
        crossings = RAOP.zero_crossings - RAOP.last_crossings
        freq = crossings / 2.0 / (frames / RAOP.rate) if frames else 0
        raop_log(
            f"stream closed: frames={RAOP.frames} bytes={RAOP.bytes} "
            f"peak={RAOP.peak} rms={raop_rms():.1f} freq~{freq:.1f} Hz"
        )
        if RAOP.frames > 0 and RAOP.peak > 0:
            raop_log("RECEIVER_RAOP_AUDIO_OK")
        else:
            raop_log("RECEIVER_RAOP_AUDIO_EMPTY")


def raop_bind_audio():
    """Bind the UDP audio port advertised in the SETUP response."""
    for port in range(5001, 5011):
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            sock.bind(("0.0.0.0", port))
            return sock, port
        except OSError:
            sock.close()
    return None, 0


def raop_handle(conn):
    """Serve the small RTSP subset the sender uses: OPTIONS, ANNOUNCE,
    SETUP, RECORD, SET_PARAMETER and TEARDOWN. SETUP supplies an audio UDP
    port; RECORD starts the RTP measurement. Closing the control connection
    ends the stream even if the sender was killed before TEARDOWN. """
    conn.settimeout(15.0)
    buf = b""
    while not RAOP.stop.is_set():
        try:
            while b"\r\n\r\n" not in buf:
                chunk = conn.recv(4096)
                if not chunk:
                    RAOP.stop.set()
                    return
                buf += chunk
        except OSError:
            RAOP.stop.set()
            return
        header, _, rest = buf.partition(b"\r\n\r\n")
        lines = header.decode("latin-1", "replace").split("\r\n")
        request = lines[0].split(" ", 2)
        method = request[0] if request else ""
        headers = {}
        for line in lines[1:]:
            if ":" in line:
                key, value = line.split(":", 1)
                headers[key.strip().lower()] = value.strip()
        length = int(headers.get("content-length", "0") or "0")
        while len(rest) < length:
            chunk = conn.recv(4096)
            if not chunk:
                RAOP.stop.set()
                return
            rest += chunk
        buf = rest[length:]
        cseq = headers.get("cseq", "0")
        session = "1"
        extra = ""
        if method == "SETUP":
            sock, port = raop_bind_audio()
            if not sock:
                extra = ""
                raop_log("no free UDP audio port")
            else:
                RAOP.stop.set()
                if RAOP.thread and RAOP.thread.is_alive():
                    RAOP.thread.join(timeout=1)
                RAOP.stop.clear()
                RAOP.sock = sock
                RAOP.frames = RAOP.bytes = RAOP.peak = RAOP.squares = 0
                RAOP.zero_crossings = 0
                RAOP.thread = threading.Thread(
                    target=raop_receive, args=(sock,), daemon=True
                )
                RAOP.thread.start()
                extra = (
                    "Transport: RTP/AVP/UDP;unicast;mode=record;"
                    f"server_port={port};control_port=0;timing_port=0\r\n"
                )
                raop_log(f"SETUP: audio UDP {port}")
        elif method == "RECORD":
            raop_log("RECORD")
        elif method == "TEARDOWN":
            RAOP.stop.set()
            raop_log("TEARDOWN")
        elif method in ("OPTIONS", "ANNOUNCE", "SET_PARAMETER"):
            raop_log(method)
        else:
            raop_log(f"{method or 'unknown'}")
        response = (
            "RTSP/1.0 200 OK\r\n"
            f"CSeq: {cseq}\r\n"
            f"Session: {session}\r\n"
            f"{extra}"
            "\r\n"
        ).encode()
        try:
            conn.sendall(response)
        except OSError:
            RAOP.stop.set()
            return


def raop_server(port, stop):
    """Accept RTSP control connections until the receiver stops."""
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        sock.bind(("0.0.0.0", port))
        sock.listen(4)
    except OSError as exc:
        raop_log(f"cannot listen on {port}: {exc}")
        return
    sock.settimeout(1.0)
    sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    raop_log(f"RTSP listening on 0.0.0.0:{port}")
    while not stop.is_set():
        try:
            conn, _ = sock.accept()
        except socket.timeout:
            continue
        except OSError:
            break
        threading.Thread(target=raop_handle, args=(conn,), daemon=True).start()
    sock.close()


def parse_wav_header(data, state):
    """Return the offset of the first PCM byte, or None for a malformed WAV."""
    if len(data) < 12 or data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        return None
    pos = 12
    while pos + 8 <= len(data):
        chunk = data[pos : pos + 4]
        size = struct.unpack("<I", data[pos + 4 : pos + 8])[0]
        if chunk == b"fmt ":
            if size < 16 or pos + 8 + 16 > len(data):
                return None
            fmt = struct.unpack("<HHIIHH", data[pos + 8 : pos + 24])
            state.channels, state.rate = fmt[1], fmt[2]
        elif chunk == b"data":
            return pos + 8
        pos += 8 + size + (size & 1)
    return None


def measure_pcm(raw, state):
    if len(raw) < 2:
        return
    count = len(raw) // 2
    samples = struct.unpack("<" + "h" * count, raw[: count * 2])
    state.frames += count // max(1, state.channels)
    state.bytes += len(raw)
    for sample in samples:
        value = abs(sample)
        if value > state.peak:
            state.peak = value
        state.squares += sample * sample
    # The test tone is mono, equal in both channels. Counting sign changes on
    # the left channel gives its frequency without an FFT.
    left = samples[0::2]
    for before, after in zip(left, left[1:]):
        if (before < 0) != (after < 0):
            state.zero_crossings += 1


def receive_stream(uri):
    parsed = urllib.parse.urlparse(uri)
    if parsed.scheme != "http":
        log(f"unsupported stream URL: {uri}")
        return
    host = parsed.hostname
    port = parsed.port or 80
    path = parsed.path or "/"
    if parsed.query:
        path += "?" + parsed.query
    try:
        conn = http.client.HTTPConnection(host, port, timeout=15)
        conn.request("GET", path)
        response = conn.getresponse()
        if response.status != 200:
            log(f"stream returned HTTP {response.status}")
            return
        header = response.read(44)
        offset = parse_wav_header(header, STATE)
        if offset is None:
            log("stream is not a WAV file")
            return
        header = header[offset:]
        STATE.started = time.monotonic()
        STATE.last_frames = 0
        STATE.last_crossings = 0
        last_report = STATE.started
        log(
            f"stream open: {STATE.rate} Hz, {STATE.channels} channel(s), "
            f"WAV"
        )
        while not STATE.stop.is_set():
            block = response.read(4096)
            if not block:
                break
            # The first read may still contain the header remainder before PCM.
            if header:
                block = header + block
                header = b""
            measure_pcm(block, STATE)
            now = time.monotonic()
            if now - last_report >= 1.0:
                frames = STATE.frames - STATE.last_frames
                crossings = STATE.zero_crossings - STATE.last_crossings
                freq = crossings / 2.0 / (frames / STATE.rate) if frames else 0
                STATE.last_frames = STATE.frames
                STATE.last_crossings = STATE.zero_crossings
                log(
                    f"audio frames={STATE.frames} bytes={STATE.bytes} "
                    f"peak={STATE.peak} rms={rms():.1f} "
                    f"freq~{freq:.1f} Hz"
                )
                last_report = now
        conn.close()
    except OSError as exc:
        if not STATE.stop.is_set():
            log(f"stream error: {exc}")
    finally:
        STATE.playing = False
        frames = STATE.frames - STATE.last_frames
        crossings = STATE.zero_crossings - STATE.last_crossings
        freq = crossings / 2.0 / (frames / STATE.rate) if frames else 0
        log(
            f"stream closed: frames={STATE.frames} bytes={STATE.bytes} "
            f"peak={STATE.peak} rms={rms():.1f} freq~{freq:.1f} Hz"
        )
        if STATE.frames > 0 and STATE.peak > 0:
            log("RECEIVER_AUDIO_OK")
        else:
            log("RECEIVER_AUDIO_EMPTY")


def rms():
    if STATE.frames <= 0:
        return 0.0
    return (STATE.squares / (STATE.frames * max(1, STATE.channels))) ** 0.5


DESCRIPTION = """<?xml version="1.0"?>
<root xmlns="urn:schemas-upnp-org:device-1-0">
  <specVersion><major>1</major><minor>0</minor></specVersion>
  <device>
    <deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType>
    <friendlyName>Iridium Test Renderer</friendlyName>
    <manufacturer>Iridium</manufacturer>
    <modelName>Network audio test receiver</modelName>
    <UDN>uuid:iridium-test-renderer</UDN>
    <serviceList>
      <service>
        <serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType>
        <serviceId>urn:upnp-org:serviceId:AVTransport</serviceId>
        <SCPDURL>/scpd.xml</SCPDURL>
        <controlURL>/control</controlURL>
        <eventSubURL>/event</eventSubURL>
      </service>
    </serviceList>
  </device>
</root>
"""


def soap_response(action):
    return (
        '<?xml version="1.0"?>'
        '<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
        's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/">'
        f"<s:Body><u:{action}Response "
        'xmlns:u="urn:schemas-upnp-org:service:AVTransport:1">'
        f"</u:{action}Response></s:Body></s:Envelope>"
    ).encode()


def action_name(header):
    return header.rsplit("#", 1)[-1] if "#" in header else header


def text_of(xml, tag):
    try:
        root = ET.fromstring(xml)
    except ET.ParseError:
        return ""
    for element in root.iter():
        if element.tag.rsplit("}", 1)[-1] == tag:
            return element.text or ""
    return ""


class Handler(http.server.BaseHTTPRequestHandler):
    server_version = "IridiumTestReceiver/1.0"

    def log_message(self, fmt, *args):
        log("http: " + fmt % args)

    def do_GET(self):
        if self.path.startswith("/description.xml"):
            body = DESCRIPTION.encode()
            content_type = "text/xml; charset=utf-8"
        elif self.path.startswith("/scpd.xml"):
            body = (
                '<?xml version="1.0"?><scpd xmlns="urn:schemas-upnp-org:'
                'service-1-0"><actionList/></scpd>'
            ).encode()
            content_type = "text/xml; charset=utf-8"
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        if not self.path.startswith("/control"):
            self.send_error(404)
            return
        length = int(self.headers.get("Content-Length", "0") or "0")
        body = self.rfile.read(length).decode("utf-8", "replace")
        action = action_name(self.headers.get("SOAPACTION", "").strip('"'))
        if action == "SetAVTransportURI":
            uri = text_of(body, "CurrentURI")
            with STATE.lock:
                STATE.uri = uri
            log(f"SetAVTransportURI: {uri}")
        elif action == "Play":
            with STATE.lock:
                uri = STATE.uri
                if STATE.thread and STATE.thread.is_alive():
                    STATE.stop.set()
                    STATE.thread.join(timeout=2)
                STATE.stop.clear()
                STATE.frames = STATE.bytes = STATE.peak = STATE.squares = 0
                STATE.zero_crossings = 0
                STATE.playing = True
                STATE.thread = threading.Thread(
                    target=receive_stream, args=(uri,), daemon=True
                )
                STATE.thread.start()
            log("Play")
        elif action in ("Stop", "Pause"):
            STATE.stop.set()
            with STATE.lock:
                STATE.playing = False
            log(action)
        else:
            log(f"{action or 'unknown action'}")
        response = soap_response(action or "Action")
        self.send_response(200)
        self.send_header("Content-Type", 'text/xml; charset="utf-8"')
        self.send_header("Content-Length", str(len(response)))
        self.end_headers()
        self.wfile.write(response)


def ssdp_server(advertise_ip, http_port, stop):
    group = "239.255.255.250"
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
    except OSError:
        pass
    sock.bind(("", 1900))
    membership = struct.pack("4s4s", socket.inet_aton(group), socket.inet_aton("0.0.0.0"))
    try:
        sock.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, membership)
    except OSError as exc:
        log(f"SSDP multicast join failed: {exc}")
    sock.settimeout(1.0)
    log(f"SSDP listening on {group}:1900 for {advertise_ip}:{http_port}")
    usn = "uuid:iridium-test-renderer::urn:schemas-upnp-org:device:MediaRenderer:1"
    while not stop.is_set():
        try:
            data, addr = sock.recvfrom(4096)
        except socket.timeout:
            continue
        except OSError:
            break
        if b"M-SEARCH" not in data.upper():
            continue
        response = (
            "HTTP/1.1 200 OK\r\n"
            "CACHE-CONTROL: max-age=1800\r\n"
            "EXT:\r\n"
            f"LOCATION: http://{advertise_ip}:{http_port}/description.xml\r\n"
            "SERVER: Linux/1.0 UPnP/1.1 IridiumTest/1.0\r\n"
            "ST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n"
            f"USN: {usn}\r\n"
            "\r\n"
        ).encode()
        sock.sendto(response, addr)
        log(f"SSDP reply to {addr[0]}:{addr[1]}")
    sock.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--http-port", type=int, default=8080)
    parser.add_argument("--advertise-ip", default=local_ip())
    parser.add_argument("--raop-port", type=int, default=5000)
    args = parser.parse_args()
    stop = threading.Event()
    threading.Thread(
        target=ssdp_server,
        args=(args.advertise_ip, args.http_port, stop),
        daemon=True,
    ).start()
    threading.Thread(
        target=raop_server, args=(args.raop_port, stop), daemon=True
    ).start()
    server = http.server.ThreadingHTTPServer(("0.0.0.0", args.http_port), Handler)
    log(f"description: http://{args.advertise_ip}:{args.http_port}/description.xml")
    raop_log(f"AirPlay RTSP: {args.advertise_ip}:{args.raop_port}")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        stop.set()
        server.server_close()
        STATE.stop.set()
        RAOP.stop.set()
        if RAOP.sock:
            RAOP.sock.close()


if __name__ == "__main__":
    main()
