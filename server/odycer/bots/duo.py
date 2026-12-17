"""One simulated second per tick. No account or game state is touched."""
import json
from pathlib import Path
import random

from .jev import CUES, interpret


def profile(path=Path(__file__).with_name("duo.json")):
    data = json.loads(Path(path).read_text(encoding="utf-8-sig"))
    names = [data[k] for k in ("guardian", "scout")]
    if not all(isinstance(n, str) and n.strip() for n in names) or names[0] == names[1]:
        raise ValueError("Expected distinct heroes")
    if (type(data["max_seconds"]) is not int or not 1 <= data["max_seconds"] <= 1200
            or type(data["seed"]) is not int or len(data["route"]) != len(CUES)):
        raise ValueError("Invalid scenario")
    for title, distance in data["route"]:
        if not isinstance(title, str) or type(distance) is not int or not 40 <= distance <= 2000:
            raise ValueError("Invalid waypoint")
    return data


def simulate(config, provider=None, pace=lambda: None):
    rng = random.Random(config["seed"])
    guard, scout = config["guardian"], config["scout"]
    events = []
    memory = {name: {"visited": [], "supplies": 0, "reward": 0} for name in (guard, scout)}
    now = 0

    def emit(who, action, **details):
        events.append(dict(second=now, actor=who, action=action, **details))

    def report(status):
        return dict(mode="simulation", status=status, seconds=now, events=events, heroes=memory)

    emit(scout, "invite")
    emit(guard, "join")
    for hero in memory:
        emit(hero, "accept")
    for index, (place, distance) in enumerate(config["route"]):
        obstacle = rng.randint(15, distance - 15)
        front = back = delay = 0
        handled = False
        while min(front, back) < distance:
            if now >= config["max_seconds"]:
                emit("duo", "timeout", place=place, progress=[front, back])
                return report("failed")
            pace()
            now += 1
            if delay:
                delay -= 1
                continue
            if not handled and front >= obstacle:
                handled = True
                source, signal = interpret(index, provider)
                emit(scout, "signal", text=CUES[index], source=source, signal=signal)
                # Physical distress always takes priority over language inference.
                if index == 0 or signal == "help":
                    emit(guard, "assist")
                    delay = 12
                elif signal == "clear":
                    emit(guard, "collect")
                    memory[guard]["supplies"] += 1
                    delay = 5
                else:
                    emit(guard, "regroup")
                    delay = 8
                continue
            # Scout moves faster but waits within sight of the guardian.
            if front - back < 5:
                front = min(distance, front + 2)
            back = min(distance, back + 1)
        for hero in memory:
            memory[hero]["visited"].append(place)
        emit("duo", "arrive", place=place)
        if memory[guard]["supplies"] > memory[scout]["supplies"]:
            memory[guard]["supplies"] -= 1
            memory[scout]["supplies"] += 1
            emit(guard, "share", recipient=scout)
    for hero in memory:
        memory[hero]["reward"] = 1
        emit(hero, "complete")
    return report("passed")
