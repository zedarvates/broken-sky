"""Small integration workload for an isolated pair of loopback TLS listeners."""
from concurrent.futures import ThreadPoolExecutor
import json
import math
import os
import platform
import ssl
import statistics
import sys
import threading
import time

from accounts.odycer_transport import AccountProvider, prepare_world_stream
from odycer.world import WEST_FIELD
from long_session import LongSession


def latency(samples):
    ordered = sorted(samples)
    if not ordered:
        raise ValueError("No movement acknowledgements")
    return dict(samples=len(ordered), median_ms=round(statistics.median(ordered), 2),
                p95_ms=round(ordered[math.ceil(.95 * len(ordered)) - 1], 2),
                p99_ms=round(ordered[math.ceil(.99 * len(ordered)) - 1], 2),
                max_ms=round(ordered[-1], 2))


def disconnect(world):
    # Zig queues the logout for its next world tick. Drain any outstanding
    # rosters until its close, with one deadline for the entire drain.
    deadline = time.monotonic() + 3
    stream = world.stream
    try:
        world.send(3)
        while time.monotonic() < deadline:
            stream.settimeout(max(.01, deadline - time.monotonic()))
            if not stream.recv(65536):
                return True
    except ConnectionResetError:
        return True
    except OSError:
        return False
    finally:
        stream.close()
    return False


def run(params):
    users = params["users"]
    duration = params["seconds"]
    if not 1 <= len(users) <= 20 or not 5 <= duration <= 3600:
        raise ValueError("Expected 1..20 temporary users for 5..3600 seconds")
    os.environ.update(BS_ODYCER_HOST="127.0.0.1", BS_ODYCER_GAME_HOST="127.0.0.1",
                      BS_ODYCER_PORT=str(params["login"]), BS_ODYCER_GAME_PORT=str(params["game"]),
                      BS_ODYCER_ISSUER="isolated", BS_ODYCER_CA="", BS_ODYCER_WEST_LAYOUT="5")
    provider = AccountProvider()
    provider.context.load_verify_locations(cadata=params["ca"])
    if provider.context.verify_mode != ssl.CERT_REQUIRED or not provider.context.check_hostname:
        raise ValueError("Verified TLS required")
    manifest = bytes.fromhex(params["manifest"])
    lock = threading.Lock()
    ready = threading.Event()
    stop = threading.Event()
    population = set()
    started = time.monotonic()
    plateau = None

    def player(i):
        nonlocal plateau
        user, password, name = users[i]
        result = dict(index=i, phase="ramp", accepted=0, blocked=0, full=0, peak=0, changed=0)
        world = None
        samples = []
        try:
            if stop.wait(i * 1.15):
                return result
            result["phase"] = "login"
            before = time.monotonic()
            world = LongSession.connect(provider, user, password, manifest)
            prepare_world_stream(world.stream)
            result.update(tls=world.stream.version(), login_ms=round((time.monotonic()-before)*1000, 1))
            result["phase"] = "create"
            uid = world.create(name)
            result["phase"] = "enter"
            world.enter(uid, WEST_FIELD)
            result.update(actor=world.runtime, joined_s=round(time.monotonic() - started, 2))
            with lock:
                population.add(world.runtime)
                if len(population) == len(users):
                    plateau = time.monotonic()
                    ready.set()
            result["phase"] = "movement"
            tick = 0
            next_move = time.monotonic()
            while not stop.is_set():
                if ready.is_set() and time.monotonic() >= plateau + duration:
                    break
                if not ready.is_set() and time.monotonic() - started > 90:
                    raise TimeoutError("Admission")
                world.renew_if_due()
                stamp = time.monotonic()
                previous = world.position
                dx, dz = ((1, 0), (0, 1), (-1, 0), (0, -1))[(tick // 6 + i) % 4]
                status = world.move(dx, dz)
                elapsed = (time.monotonic() - stamp) * 1000
                result["peak"] = max(result["peak"], len(world.players))
                if ready.is_set() and stamp >= plateau:
                    samples.append(round(elapsed, 2))
                    result["full"] += int(set(world.players) == population)
                    result["changed"] += int(previous != world.position)
                    result["accepted" if status == 0 else "blocked"] += 1
                tick += 1
                next_move = max(next_move + .25, time.monotonic() + .01)
                stop.wait(max(0, next_move - time.monotonic()))
            if not stop.is_set():
                result.update(phase="done", generation=world.generation, renewals=world.renewals, **latency(samples))
        except Exception as exc:
            result["error"] = type(exc).__name__
            stop.set()
        finally:
            if world:
                if result["phase"] == "done":
                    time.sleep(i * .05)
                    result["disconnected"] = disconnect(world)
                else:
                    world.close()
        return result, samples

    with ThreadPoolExecutor(max_workers=len(users)) as pool:
        rows = list(pool.map(player, range(len(users))))
    results = [r[0] if isinstance(r, tuple) else r for r in rows]
    samples = [v for row in rows if isinstance(row, tuple) for v in row[1]]
    complete = all(r["phase"] == "done" and r["disconnected"] and r["full"] and r["changed"] for r in results)
    return dict(ok=complete, system=platform.system(), population=len(population),
                seconds=duration, clients=results, verified_tls=True,
                ack=latency(samples) if samples else None,
                full_rosters=sum(r["full"] for r in results),
                changed=sum(r["changed"] for r in results))


if __name__ == "__main__":
    report = run(json.load(sys.stdin))
    print(json.dumps(report), flush=True)
    sys.exit(0 if report["ok"] else 1)
