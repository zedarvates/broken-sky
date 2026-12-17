import argparse
import json
import time

from . import duo, jev, uo, sandbox, unreal


def main():
    parser = argparse.ArgumentParser(description="Paired QA bots. Default is offline.")
    parser.add_argument("--profile")
    parser.add_argument("--realtime", action="store_true")
    parser.add_argument("--jev", action="store_true", help="Billable API, fictional cues only")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--private-uo-port", type=int, help="Mutates two fresh test characters")
    mode.add_argument("--sandbox", action="store_true", help="Run both pilots over local HTTP")
    mode.add_argument("--unreal", metavar="ENGINE", help="Launch two unattended UE clients")
    parser.add_argument("--logs", help="New directory for Unreal logs")
    parser.add_argument("--grid", help="Trusted Dawnglade bake for private UO")
    args = parser.parse_args()
    config = duo.profile(args.profile) if args.profile else duo.profile()
    if (args.sandbox or args.unreal or args.private_uo_port is not None) and (args.jev or args.realtime):
        parser.error("--jev and --realtime apply to offline simulation only")
    if bool(args.unreal) != bool(args.logs) or (args.grid and args.private_uo_port is None):
        parser.error("Use --logs with --unreal and --grid with --private-uo-port")
    if args.private_uo_port is not None:
        if not 1 <= args.private_uo_port <= 65535:
            parser.error("Invalid port")
        report = uo.run(config, args.private_uo_port, args.grid)
    elif args.unreal:
        report = unreal.run(config, args.unreal, args.logs)
    elif args.sandbox:
        report = sandbox.run(config)
    else:
        pace = (lambda: time.sleep(1)) if args.realtime else (lambda: None)
        report = duo.simulate(config, jev.ask if args.jev else None, pace)
    print(json.dumps(report, indent=2))
    return int(report["status"] != "passed")


if __name__ == "__main__":
    raise SystemExit(main())
