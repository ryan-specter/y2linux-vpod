#!/usr/bin/env python3
"""A minimal Google Cast v2 receiver for testing the Iridium sender.

The sender speaks Cast v2 over TLS on port 8009: length-prefixed protobuf
CastMessages whose payload is JSON.  This receiver answers the parts the
sender uses:

  CONNECT  urn:x-cast:com.google.cast.tp.connection
  LAUNCH   urn:x-cast:com.google.cast.receiver       (CC1AD845)
  CONNECT  urn:x-cast:com.google.cast.tp.connection (transportId)
  LOAD     urn:x-cast:com.google.cast.media
  PLAY     urn:x-cast:com.google.cast.media
  STOP     urn:x-cast:com.google.cast.media

It returns a RECEIVER_STATUS with a transportId, then a MEDIA_STATUS with a
mediaSessionId.  On LOAD it fetches the sender's live WAV URL, decodes the
PCM, and reports frames, bytes, peak, RMS and a per-second zero-crossing
progress estimate.  The final frequency uses normalized autocorrelation over
the captured left channel, because quantization noise near zero makes raw
crossings unreliable on a quiet tone.  With --expect-hz it checks that final
frequency against the known tone and fails the final status when the tone is
outside --tolerance-hz.  This is a test receiver only; it does not render to a
speaker.

Usage:
    python3 tools/cast-test-receiver.py [--port 8009] \\
        [--expect-hz 440 --tolerance-hz 5] \\
        [--cert /tmp/cast-cert.pem --key /tmp/cast-key.pem]

If no certificate is supplied, a temporary self-signed one is generated with
openssl.  The sender deliberately does not verify receiver certificates, so a
self-signed certificate is sufficient for this test.  The final line is
RECEIVER_CAST_AUDIO_OK once audio has been decoded.

To make the target discoverable, publish it separately:

    avahi-publish-service --no-reverse "Iridium Test Cast" _googlecast._tcp \\
        8009 "id=iridium-test-cast" "fn=Iridium Test Cast" "md=Chromecast" "ve=05"
"""

import argparse
import http.client
import json
import math
import os
import shutil
import socket
import ssl
import struct
import subprocess
import tempfile
import threading
import time
import urllib.parse


def log(message):
    print(f"[cast] {message}", flush=True)


class CastState:
    def __init__(self):
        self.lock = threading.Lock()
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
        self.uri = ""
        self.pcm_tail = []
        self.expect_hz = 0.0
        self.tolerance_hz = 5.0


STATE = CastState()
STOP = threading.Event()
SERVER = None


def rms():
    if STATE.frames <= 0:
        return 0.0
    return (STATE.squares / (STATE.frames * max(1, STATE.channels))) ** 0.5


def parse_wav_header(data, state):
    """Return the offset of the first PCM byte, or None for malformed WAV."""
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
    # Zero crossings on the left channel; exact for a tone, indicative for
    # music.  The channel count is read from the WAV header, so a mono stream
    # is measured on every sample rather than every other one.
    left = samples[::max(1, state.channels)]
    for before, after in zip(left, left[1:]):
        if (before < 0) != (after < 0):
            state.zero_crossings += 1
    # Keep one second for the final autocorrelation estimate.  Near-zero
    # quantization noise can add crossings to a quiet tone, so the displayed
    # per-second value is only a progress indicator and the final check uses
    # the periodic signal itself.
    if state.rate > 0:
        state.pcm_tail.extend(left)
        limit = state.rate * 2
        if len(state.pcm_tail) > limit:
            del state.pcm_tail[:-limit]


def autocorrelation_frequency(state):
    """Measure the dominant 200-2000 Hz period in the captured left channel.

    A one-second rectangular window is enough for the test tone and avoids a
    dependency on numpy.  The normalized autocorrelation is interpolated at
    its peak so the reported value is not limited to the integer sample lag.
    Returns 0 when there is not enough signal to measure.
    """
    rate = state.rate
    if rate <= 0 or len(state.pcm_tail) < rate // 2:
        return 0.0
    samples = state.pcm_tail[-rate:]
    mean = sum(samples) / len(samples)
    centred = [sample - mean for sample in samples]
    count = len(centred)
    prefix = [0.0] * (count + 1)
    for i, sample in enumerate(centred):
        prefix[i + 1] = prefix[i] + sample * sample
    low_lag = max(1, int(rate / 2000))
    high_lag = min(count - 2, int(rate / 200))
    best_lag = 0
    best_score = -1.0
    scores = {}
    for lag in range(low_lag, high_lag + 1):
        numerator = 0.0
        for i in range(count - lag):
            numerator += centred[i] * centred[i + lag]
        energy_a = prefix[count - lag]
        energy_b = prefix[count] - prefix[lag]
        denominator = math.sqrt(energy_a * energy_b)
        if denominator <= 0:
            continue
        score = numerator / denominator
        scores[lag] = score
        if score > best_score:
            best_score = score
            best_lag = lag
    if not best_lag:
        return 0.0
    # Fit a parabola to the three samples around the peak to recover a
    # fractional period instead of quantizing to the sample rate / lag.
    left_score = scores.get(best_lag - 1)
    right_score = scores.get(best_lag + 1)
    offset = 0.0
    if left_score is not None and right_score is not None:
        curvature = left_score - 2.0 * best_score + right_score
        if curvature < 0:
            offset = 0.5 * (left_score - right_score) / curvature
    period = best_lag + offset
    return rate / period if period > 0 else 0.0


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
            f"stream open: {STATE.rate} Hz, {STATE.channels} channel(s), WAV"
        )
        while not STATE.stop.is_set():
            block = response.read(4096)
            if not block:
                break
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
        freq = autocorrelation_frequency(STATE)
        tone_ok = True
        if STATE.expect_hz:
            tone_ok = abs(freq - STATE.expect_hz) <= STATE.tolerance_hz
            log(
                f"frequency check: measured={freq:.1f} Hz "
                f"expected={STATE.expect_hz:.1f} Hz "
                f"tolerance={STATE.tolerance_hz:.1f} Hz "
                f"result={'OK' if tone_ok else 'OUT_OF_RANGE'}"
            )
        log(
            f"stream closed: frames={STATE.frames} bytes={STATE.bytes} "
            f"peak={STATE.peak} rms={rms():.1f} freq~{freq:.1f} Hz"
        )
        if STATE.frames > 0 and STATE.peak > 0 and tone_ok:
            log("RECEIVER_CAST_AUDIO_OK")
        elif STATE.frames > 0 and STATE.peak > 0:
            log("RECEIVER_CAST_TONE_MISMATCH")
        else:
            log("RECEIVER_CAST_AUDIO_EMPTY")


def pb_varint(value):
    out = bytearray()
    while True:
        byte = value & 0x7F
        value >>= 7
        out.append(byte | (0x80 if value else 0))
        if not value:
            return bytes(out)


def pb_bytes(field, value):
    return pb_varint((field << 3) | 2) + pb_varint(len(value)) + value


def pb_uint(field, value):
    return pb_varint(field << 3) + pb_varint(value)


def cast_message(source, destination, namespace, payload):
    """Encode a CastMessage with a STRING payload and length prefix."""
    body = b"".join(
        [
            pb_uint(1, 0),  # protocol_version = CASTV2_1_0
            pb_bytes(2, source.encode()),
            pb_bytes(3, destination.encode()),
            pb_bytes(4, namespace.encode()),
            pb_uint(5, 0),  # payload_type = STRING
            pb_bytes(6, payload.encode()),
        ]
    )
    return struct.pack(">I", len(body)) + body


def read_exact(conn, size):
    data = b""
    while len(data) < size:
        chunk = conn.recv(size - len(data))
        if not chunk:
            return None
        data += chunk
    return data


def read_varint(data, pos):
    value = 0
    shift = 0
    while pos < len(data) and shift < 64:
        byte = data[pos]
        pos += 1
        value |= (byte & 0x7F) << shift
        shift += 7
        if not (byte & 0x80):
            return value, pos
    raise ValueError("truncated varint")


def parse_cast_message(data):
    """Return (source, destination, namespace, payload_utf8)."""
    pos = 0
    fields = {}
    while pos < len(data):
        key, pos = read_varint(data, pos)
        field, wire = key >> 3, key & 7
        if wire == 0:
            value, pos = read_varint(data, pos)
            fields[field] = value
        elif wire == 2:
            length, pos = read_varint(data, pos)
            if pos + length > len(data):
                raise ValueError("truncated length-delimited field")
            fields[field] = data[pos : pos + length]
            pos += length
        else:
            raise ValueError(f"unsupported wire type {wire}")
    return (
        fields.get(2, b"").decode("utf-8", "replace"),
        fields.get(3, b"").decode("utf-8", "replace"),
        fields.get(4, b"").decode("utf-8", "replace"),
        fields.get(6, b"").decode("utf-8", "replace"),
    )


def send_message(conn, source, destination, namespace, payload):
    conn.sendall(cast_message(source, destination, namespace, payload))


def receiver_status(request_id, transport_id):
    return {
        "type": "RECEIVER_STATUS",
        "requestId": request_id,
        "status": {
            "applications": [
                {
                    "appId": "CC1AD845",
                    "displayName": "Default Media Receiver",
                    "namespaces": [
                        {"name": "urn:x-cast:com.google.cast.media"}
                    ],
                    "sessionId": "iridium-test-cast",
                    "statusText": "Ready",
                    "transportId": transport_id,
                }
            ],
            "volume": {
                "controlType": "attenuation",
                "level": 1,
                "muted": False,
                "stepInterval": 0.05,
            },
        },
    }


def media_status(request_id, media_session_id, uri):
    return {
        "type": "MEDIA_STATUS",
        "requestId": request_id,
        "status": [
            {
                "mediaSessionId": media_session_id,
                "playbackRate": 1,
                "playerState": "PLAYING",
                "currentTime": 0,
                "supportedMediaCommands": 15,
                "volume": {"level": 1, "muted": False},
                "media": {
                    "contentId": uri,
                    "contentType": "audio/wav",
                    "streamType": "LIVE",
                },
            }
        ],
    }


def start_stream(uri):
    with STATE.lock:
        if STATE.thread and STATE.thread.is_alive():
            STATE.stop.set()
            STATE.thread.join(timeout=2)
        STATE.stop.clear()
        STATE.frames = STATE.bytes = STATE.peak = STATE.squares = 0
        STATE.zero_crossings = 0
        STATE.pcm_tail = []
        STATE.rate = STATE.channels = 0
        STATE.uri = uri
        STATE.thread = threading.Thread(target=receive_stream, args=(uri,), daemon=True)
        STATE.thread.start()
    log(f"LOAD: {uri}")


def stop_stream(reason):
    STATE.stop.set()
    if STATE.thread and STATE.thread.is_alive():
        STATE.thread.join(timeout=2)
    log(reason)


def cast_connection(conn):
    conn.settimeout(15.0)
    transport = "iridium-test-transport"
    media_session = 1
    request_id = 0
    try:
        while not STOP.is_set():
            header = read_exact(conn, 4)
            if header is None:
                break
            length = struct.unpack(">I", header)[0]
            if not length or length > 65535:
                log(f"bad frame length {length}")
                break
            body = read_exact(conn, length)
            if body is None:
                break
            try:
                source, destination, namespace, payload = parse_cast_message(body)
            except (ValueError, UnicodeDecodeError) as exc:
                log(f"invalid CastMessage: {exc}")
                break
            try:
                message = json.loads(payload) if payload else {}
            except json.JSONDecodeError:
                log(f"invalid JSON in {namespace}: {payload!r}")
                continue
            message_type = message.get("type", "")
            request_id = int(message.get("requestId", 0) or 0)
            log(
                f"{namespace.rsplit('.', 1)[-1]}: {message_type} "
                f"{source}->{destination}"
            )
            if message_type == "LAUNCH":
                send_message(
                    conn,
                    "receiver-0",
                    source or "sender-0",
                    "urn:x-cast:com.google.cast.receiver",
                    json.dumps(receiver_status(request_id, transport)),
                )
            elif message_type == "GET_STATUS":
                send_message(
                    conn,
                    "receiver-0",
                    source or "sender-0",
                    "urn:x-cast:com.google.cast.receiver",
                    json.dumps(receiver_status(request_id, transport)),
                )
            elif message_type == "LOAD":
                media = message.get("media", {})
                uri = media.get("contentId", "")
                if not uri:
                    log("LOAD has no contentId")
                    continue
                send_message(
                    conn,
                    transport,
                    source or "sender-0",
                    "urn:x-cast:com.google.cast.media",
                    json.dumps(media_status(request_id, media_session, uri)),
                )
                start_stream(uri)
            elif message_type == "PLAY":
                send_message(
                    conn,
                    transport,
                    source or "sender-0",
                    "urn:x-cast:com.google.cast.media",
                    json.dumps(
                        media_status(request_id, media_session, STATE.uri)
                    ),
                )
            elif message_type == "STOP":
                stop_stream("STOP")
                send_message(
                    conn,
                    transport,
                    source or "sender-0",
                    "urn:x-cast:com.google.cast.media",
                    json.dumps(
                        {
                            "type": "MEDIA_STATUS",
                            "requestId": request_id,
                            "status": [],
                        }
                    ),
                )
            elif message_type == "PING":
                send_message(
                    conn,
                    transport,
                    source or "sender-0",
                    "urn:x-cast:com.google.cast.tp.heartbeat",
                    json.dumps({"type": "PONG"}),
                )
            elif message_type in ("CONNECT", "CLOSE", "PONG"):
                pass
            else:
                log(f"unhandled message type {message_type!r}")
    except (OSError, ssl.SSLError) as exc:
        log(f"connection error: {exc}")
    finally:
        stop_stream("connection closed")
        try:
            conn.close()
        except OSError:
            pass


def ensure_certificate(cert, key, workdir):
    if cert and key:
        if not (os.path.exists(cert) and os.path.exists(key)):
            raise SystemExit("both --cert and --key must exist")
        return cert, key
    cert = cert or os.path.join(workdir, "cast-cert.pem")
    key = key or os.path.join(workdir, "cast-key.pem")
    if os.path.exists(cert) and os.path.exists(key):
        return cert, key
    openssl = shutil.which("openssl")
    if not openssl:
        raise SystemExit("openssl is required to create the test certificate")
    subprocess.run(
        [
            openssl,
            "req",
            "-x509",
            "-newkey",
            "rsa:2048",
            "-nodes",
            "-days",
            "1",
            "-subj",
            "/CN=iridium-test-cast",
            "-keyout",
            key,
            "-out",
            cert,
        ],
        check=True,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    return cert, key


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--port", type=int, default=8009)
    parser.add_argument("--expect-hz", type=float, default=0.0)
    parser.add_argument("--tolerance-hz", type=float, default=5.0)
    parser.add_argument("--cert")
    parser.add_argument("--key")
    args = parser.parse_args()

    STATE.expect_hz = args.expect_hz
    STATE.tolerance_hz = args.tolerance_hz
    workdir = tempfile.mkdtemp(prefix="iridium-cast-")
    cert, key = ensure_certificate(args.cert, args.key, workdir)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(certfile=cert, keyfile=key)
    server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind(("0.0.0.0", args.port))
    server.listen(4)
    server.settimeout(1.0)
    log(f"Cast v2 TLS listening on 0.0.0.0:{args.port}")
    log(f"certificate: {cert}")
    try:
        while not STOP.is_set():
            try:
                raw, peer = server.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            log(f"TLS connection from {peer[0]}:{peer[1]}")
            try:
                conn = context.wrap_socket(raw, server_side=True)
            except (OSError, ssl.SSLError) as exc:
                log(f"TLS handshake failed: {exc}")
                raw.close()
                continue
            threading.Thread(target=cast_connection, args=(conn,), daemon=True).start()
    except KeyboardInterrupt:
        pass
    finally:
        STOP.set()
        STATE.stop.set()
        server.close()


if __name__ == "__main__":
    main()
