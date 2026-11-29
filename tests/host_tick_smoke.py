"""Build Debug x64, start team_project.exe --host, and leave the host idle.

From the repository root, run: python tests/host_tick_smoke.py
"""

import math
import socket
import struct
import sys
import time


PORT = 50000
VERSION = 1
TIMEOUT = 5
MAX_FRAME_BODY = 64 * 1024

JOIN_REQUEST, JOIN_ACCEPT, WORLD_INIT, CLIENT_READY, MATCH_START = range(1, 6)
PLAYER_INPUT, WORLD_SNAPSHOT, COMBAT_EVENT = 6, 7, 9
FORWARD, FIRE = 1 << 0, 1 << 5
HOST_PLAYER_ID = 1

FRAME_HEADER = struct.Struct("!HHII")
CHUNK_HEADER = struct.Struct("!III")
INIT_HEADER = struct.Struct("!II3B4f4I")
SNAPSHOT_HEADER = struct.Struct("!I3B4f3I")
PLAYER = struct.Struct("!I5f")
PROJECTILE = struct.Struct("!II7f")
PLANET_SIZE, ASTEROID_SIZE = 33, 60
MAX_WORLD_SIZE = INIT_HEADER.size + 2 * PLAYER.size + 8 * PLANET_SIZE + 1500 * ASTEROID_SIZE + 4096 * PROJECTILE.size


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


class Peer:
    def __init__(self, connection):
        self.connection = connection
        self.send_sequence = 1
        self.receive_sequence = 1

    def send(self, kind, body=b""):
        header = FRAME_HEADER.pack(VERSION, kind, len(body), self.send_sequence)
        self.connection.sendall(header + body)
        self.send_sequence += 1

    def read_exact(self, size, deadline):
        received = bytearray()
        while len(received) < size:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError("timed out waiting for the host")
            self.connection.settimeout(remaining)
            part = self.connection.recv(size - len(received))
            require(part, "host disconnected before completing a frame")
            received.extend(part)
        return received

    def expect(self, expected_kind, deadline):
        while True:
            header = self.read_exact(FRAME_HEADER.size, deadline)
            version, kind, size, sequence = FRAME_HEADER.unpack(header)
            require(version == VERSION and size <= MAX_FRAME_BODY, "invalid frame header")
            require(sequence == self.receive_sequence, "unexpected host frame sequence")
            self.receive_sequence += 1
            body = self.read_exact(size, deadline)
            if kind == COMBAT_EVENT:
                continue
            require(kind == expected_kind, f"expected message {expected_kind}, received {kind}")
            return body

    def read_world(self, kind, deadline):
        world = bytearray()
        expected_id = expected_size = None
        while True:
            body = self.expect(kind, deadline)
            chunk_id, total, offset = CHUNK_HEADER.unpack_from(body)
            if expected_id is None:
                expected_id, expected_size = chunk_id, total
            require(chunk_id != 0 and chunk_id == expected_id and total == expected_size,
                    "world chunks have different IDs or sizes")
            require(offset == len(world) and CHUNK_HEADER.size < len(body), "invalid world chunk offset")
            world.extend(body[CHUNK_HEADER.size:])
            require(len(world) <= total <= MAX_WORLD_SIZE, "invalid world size")
            if len(world) == total:
                return chunk_id, world


def read_players(world, offset, count, guest_id):
    require(count == 2, "expected one host and one guest")
    players = {}
    for index in range(count):
        player_id, *state = PLAYER.unpack_from(world, offset + index * PLAYER.size)
        players[player_id] = state
    require(players.keys() == {HOST_PLAYER_ID, guest_id}, "snapshot has unexpected player IDs")
    return players


def read_snapshot(peer, deadline, guest_id, previous_tick):
    _, body = peer.read_world(WORLD_SNAPSHOT, deadline)
    values = SNAPSHOT_HEADER.unpack_from(body)
    tick = values[0]
    player_count, projectile_count, planet_count = values[-3:]
    offset = SNAPSHOT_HEADER.size + player_count * PLAYER.size
    expected_size = offset + projectile_count * PROJECTILE.size + planet_count * PLANET_SIZE
    require(tick > previous_tick and expected_size == len(body), "invalid snapshot tick or length")
    players = read_players(body, SNAPSHOT_HEADER.size, player_count, guest_id)
    has_guest_missile = any(
        PROJECTILE.unpack_from(body, offset + index * PROJECTILE.size)[1] == guest_id
        for index in range(projectile_count)
    )
    return tick, players, has_guest_missile


def test_host_tick(peer):
    deadline = time.monotonic() + TIMEOUT
    peer.send(JOIN_REQUEST)
    guest_id, session_id = struct.unpack("!II", peer.expect(JOIN_ACCEPT, deadline))
    require(guest_id > HOST_PLAYER_ID and session_id != 0, "invalid session approval")

    init_id, world = peer.read_world(WORLD_INIT, deadline)
    init_tick, _, *fields = INIT_HEADER.unpack_from(world)
    players, planets, asteroids, projectiles = fields[-4:]
    expected_size = INIT_HEADER.size + players * PLAYER.size + planets * PLANET_SIZE
    expected_size += asteroids * ASTEROID_SIZE + projectiles * PROJECTILE.size
    require(init_id == session_id and len(world) == expected_size, "invalid initial world")
    peer.send(CLIENT_READY, struct.pack("!I", init_id))
    start_id, start_tick = struct.unpack("!II", peer.expect(MATCH_START, deadline))
    require(start_id == init_id and start_tick > init_tick, "invalid match start")

    tick, before, _ = read_snapshot(peer, time.monotonic() + TIMEOUT, guest_id, init_tick)
    require(tick >= start_tick, "received a snapshot from before the match")
    peer.send(PLAYER_INPUT, struct.pack("!IHff", 1, FORWARD | FIRE, 0.0, 0.0))
    deadline = time.monotonic() + TIMEOUT
    while True:
        tick, state, fired = read_snapshot(peer, deadline, guest_id, tick)
        if state[guest_id][2] > before[guest_id][2] and fired:
            require(state[HOST_PLAYER_ID][:3] == before[HOST_PLAYER_ID][:3],
                    "guest input moved the host ship")
            break

    peer.send(PLAYER_INPUT, struct.pack("!IHff", 2, 0, 0.0, 0.0))
    deadline = time.monotonic() + TIMEOUT
    previous_z = state[guest_id][2]
    while True:
        tick, state, _ = read_snapshot(peer, deadline, guest_id, tick)
        z = state[guest_id][2]
        if math.isclose(z, previous_z, rel_tol=0, abs_tol=0.001):
            break
        previous_z = z

    print(f"PASS: guest {guest_id} moved, fired, and stopped by server tick {tick}.")


def main():
    try:
        with socket.create_connection(("127.0.0.1", PORT), timeout=TIMEOUT) as connection:
            test_host_tick(Peer(connection))
    except (OSError, RuntimeError, struct.error) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
