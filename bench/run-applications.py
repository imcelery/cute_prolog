#!/usr/bin/env python3
"""Compare application phases with Linux wall time and GNU time peak RSS."""

import argparse
import csv
import os
from pathlib import Path
import select
import statistics
import subprocess
import tempfile
import time


APPS = Path(__file__).resolve().parent / "applications"


def routes_dataset():
    edges = {(line + index, line + index + 1)
             for line in (100, 200, 300) for index in range(35)}
    edges.update({(115, 208), (220, 303), (126, 318)})
    departures = [100, 108, 114, 120, 200, 210, 222, 300, 310, 325]
    graph = {}
    for source, target in edges:
        graph.setdefault(source, []).append(target)
    count = 0
    for source in departures:
        pending = list(graph.get(source, []))
        seen = set()
        while pending:
            target = pending.pop()
            if target not in seen:
                seen.add(target)
                pending.extend(graph.get(target, []))
        count += len(seen)
    facts = [f"routes_edge({a},{b})." for a, b in sorted(edges)]
    facts += [f"routes_departure({a})." for a in departures]
    return facts, count


def access_dataset():
    users = {user: user % 7 for user in range(1, 38)}
    resources = {res: res % 7 for res in range(1, 28)}
    grants = {(user, res) for user in users for res in resources if (user * 7 + res) % 17 == 0}
    denies = {(user, res) for user in users for res in resources if (user + res * 3) % 19 == 0}
    count = sum((team == owner or (user, res) in grants) and (user, res) not in denies
                for user, team in users.items() for res, owner in resources.items())
    facts = [f"audit_account({user},{team})." for user, team in users.items()]
    facts += [f"audit_resource({res},{owner})." for res, owner in resources.items()]
    facts += [f"audit_grant({a},{b})." for a, b in sorted(grants)]
    facts += [f"audit_deny({a},{b})." for a, b in sorted(denies)]
    return facts, count


def quoted(path):
    return "'" + str(path).replace("\\", "\\\\").replace("'", "''") + "'"


def marker(process, prefix):
    deadline = time.monotonic() + 60
    lines = []
    pending = b""
    while time.monotonic() < deadline:
        if not select.select([process.stdout], [], [], max(0, deadline - time.monotonic()))[0]:
            break
        block = os.read(process.stdout.fileno(), 4096)
        if not block:
            break
        pending += block
        while b"\n" in pending:
            line, pending = pending.split(b"\n", 1)
            line = line.decode(errors="replace").strip()
            if line == prefix or line.startswith(prefix + ","):
                return line, time.perf_counter_ns()
            lines.append(line)
    raise RuntimeError(f"missing {prefix}: {lines[-12:]} {pending[-1000:]!r}")


def measurement(command, source, data, name, expected, repeats, temp, label):
    rss_file = temp / "rss.txt"
    log = temp / "stderr.txt"
    with log.open("wb") as errors:
        start = time.perf_counter_ns()
        with subprocess.Popen(
            ["/usr/bin/time", "-f", "%M", "-o", str(rss_file), *command],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=errors, bufsize=0,
        ) as process:
            try:
                _, ready = marker(process, "cute_ready")
                process.stdin.write(f"{source}.\n{quoted(data)}.\n".encode())
                _, loaded = marker(process, "cute_loaded")
                process.stdin.write(f"run({name},{repeats}).\n".encode())
                answer, done = marker(process, "cute_answer")
                status = process.wait(timeout=10)
                if status or answer != f"cute_answer,{expected}":
                    raise RuntimeError(f"exit {status}, {answer}, expected {expected}")
            except Exception as error:
                if process.poll() is None:
                    process.kill()
                raise RuntimeError(f"{label}/{name}: {error}\n{log.read_text(errors='replace')}") from error
    return dict(startup_ms=(ready - start) / 1e6, load_ms=(loaded - ready) / 1e6,
                query_ms=(done - loaded) / 1e6, peak_rss_kib=int(rss_file.read_text().strip()),
                checksum=expected)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cute", type=Path, required=True)
    parser.add_argument("--cute-aot", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--samples", type=int, default=5)
    parser.add_argument("--repeats", type=int, default=8)
    args = parser.parse_args()
    if args.samples < 1 or not 1 <= args.repeats <= 32:
        parser.error("expected at least one sample and 1–32 repeats")
    args.out.mkdir(parents=True, exist_ok=True)
    prefix = ["--load", str(APPS / "session.pl"), "--query", "app_session."]
    rows = []
    with tempfile.TemporaryDirectory(dir=args.out.resolve(), prefix="applications-") as directory:
        temp = Path(directory)
        entry = temp / "entry.pl"
        entry.write_text(":- initialization(app_session).\n", encoding="ascii")
        gnu = temp / "gnu-session"
        gnu_aot = temp / "gnu-session-aot"
        for target, programs in ((gnu, []), (gnu_aot, [APPS / "routes.pl", APPS / "access.pl"])):
            subprocess.run(["gplc", "--no-top-level", "-o", str(target),
                            str(APPS / "session.pl"), *map(str, programs), str(entry)], check=True)
        engines = [
            ("CUTE runtime", [str(args.cute.resolve()), *prefix], False),
            ("SWI runtime", ["swipl", "-q", "-f", "none", "-O", "-s", str(APPS / "session.pl"),
                             "-g", "app_session", "-t", "halt(1)"], False),
            ("GNU runtime", [str(gnu)], False),
            ("GNU native", [str(gnu_aot)], True),
        ]
        if args.cute_aot:
            engines.append(("CUTE AOT", [str(args.cute_aot.resolve()), *prefix], True))
        for name, dataset in (("routes", routes_dataset), ("access", access_dataset)):
            facts, expected = dataset()
            data = temp / f"{name}-data.pl"
            data.write_text("\n".join(facts) + "\n", encoding="ascii")
            for sample in range(args.samples + 1):
                for label, command, precompiled in engines[sample % len(engines):] + engines[:sample % len(engines)]:
                    source = "precompiled" if precompiled else quoted(APPS / f"{name}.pl")
                    result = measurement(command, source, data, name, expected * args.repeats,
                                         args.repeats, temp, label)
                    rows.append(dict(application=name, engine=label, sample=sample, **result))
    with (args.out / "samples.csv").open("w", newline="", encoding="utf-8") as report:
        writer = csv.DictWriter(report, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
    versions = [subprocess.check_output(command, text=True, stderr=subprocess.STDOUT).splitlines()[0]
                for command in ([str(args.cute.resolve()), "--version"], ["swipl", "--version"], ["gplc", "--version"])]
    summary = ["# Application benchmarks", "", ", ".join(versions), "",
               f"{args.samples} samples after warm-up, {args.repeats} workload runs per query.",
               "", "| Application | Engine | Startup ms | Load ms | Query ms | Peak RSS KiB |",
               "|---|---|---:|---:|---:|---:|"]
    for name in ("routes", "access"):
        for label, _, _ in engines:
            samples = [row for row in rows if row["application"] == name and row["engine"] == label and row["sample"]]
            startup, load, query, rss = (statistics.median(row[key] for row in samples)
                                         for key in ("startup_ms", "load_ms", "query_ms", "peak_rss_kib"))
            summary.append(f"| {name} | {label} | {startup:.2f} | {load:.2f} | {query:.2f} | {rss:.0f} |")
    report = "\n".join(summary) + "\n"
    (args.out / "summary.md").write_text(report, encoding="utf-8")
    print(report)


if __name__ == "__main__":
    main()
