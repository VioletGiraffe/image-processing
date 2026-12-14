# Times one resize in N single-threaded processes at once, one pinned to each core, against one process alone and against the
# benchmark's own threads (pool), in alternating rounds of the given binaries. Linux only.
# A scenario: "<test case>|<section>|<samples>", the section a benchmark scenario name; fewer samples keep a long one short.
# The copies start together, but each first generates its source image: give a short resize enough samples that its timed
# part lasts seconds, or the copies overlap only partly. 1080p -> 240p at 25 samples (0.25 s) read 7-12 ms from run to run.
# The pool runs the section in --pool-test-case; a scenario without one there gets no pool result.
# Before a run the SoC must be at or below --start-temp; a run holds full load only as long as its samples take.
# On a Raspberry Pi, vcgencmd's throttle flags are sampled every 0.5 s: a run with a current flag is marked SUSPECT and left out
# of the summary. Elsewhere the temperature comes from thermal_zone0 and no flag is read. A run with a failed process is SUSPECT too.
# Results: <results>/<section>/<mode>[-c<core>]/r<round>_<binary>.xml, the layout compare_benchmark_rounds.py reads, and
# <results>/runs.log. --summary prints the tables from existing results.
import argparse
import os
import re
import shutil
import statistics
import subprocess
import sys
import threading
import time
import xml.etree.ElementTree as ET
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tests"))
from report_benchmark_ratios import read_benchmarks  # noqa: E402

KERNEL_VARIABLE = "IMAGE_PROCESSING_BENCHMARK_KERNEL"
NO_CONTROLS_VARIABLE = "IMAGE_PROCESSING_BENCHMARK_NO_CONTROLS"
HAS_VCGENCMD = shutil.which("vcgencmd") is not None


def vcgencmd(*arguments):
    return subprocess.run(["vcgencmd", *arguments], capture_output=True, text=True).stdout.strip()


def temperature():
    if HAS_VCGENCMD:
        return float(re.search(r"temp=([\d.]+)", vcgencmd("measure_temp")).group(1))
    return int(Path("/sys/class/thermal/thermal_zone0/temp").read_text()) / 1000


def wait_until_cool(limit, timeout):
    start = time.time()
    while temperature() > limit and time.time() - start < timeout:
        time.sleep(2)
    return time.time() - start


class ThrottleSampler:
    """vcgencmd's clock and throttle flags every 0.5 s while a run lasts"""

    def __init__(self):
        self.samples = []
        self.stopping = threading.Event()
        self.thread = threading.Thread(target=self.sample)

    def sample(self):
        while HAS_VCGENCMD and not self.stopping.is_set():
            clock = int(vcgencmd("measure_clock", "arm").partition("=")[2] or 0)
            flags = int(vcgencmd("get_throttled").partition("=")[2] or "0", 16)
            self.samples.append((clock, flags))
            self.stopping.wait(0.5)

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *_):
        self.stopping.set()
        self.thread.join()

    # The low 4 bits are the current state: under-voltage, frequency capped, throttled, soft temperature limit.
    # Not the clock: the ondemand governor drops it to 600 MHz in a run's idle moments.
    def suspect(self):
        return any(flags & 0xF for _, flags in self.samples)

    def describe(self):
        if not self.samples:
            return "no throttle samples"
        return f"min clock {min(clock for clock, _ in self.samples) / 1e6:.0f} MHz, flags {sorted({hex(flags) for _, flags in self.samples})}"


def start_pinned(command, core):
    return subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, preexec_fn=None if core is None else lambda: os.sched_setaffinity(0, {core}))


def slug(name):
    return re.sub(r"[^A-Za-z0-9]+", "-", name).strip("-")


def parse_scenario(text):
    parts = text.split("|")
    if len(parts) != 3:
        raise argparse.ArgumentTypeError(f'Expected "<test case>|<section>|<samples>": {text}')
    return parts[0], parts[1], int(parts[2])


def run_rounds(arguments):
    os.environ[KERNEL_VARIABLE] = arguments.kernel
    os.environ[NO_CONTROLS_VARIABLE] = "1"
    arguments.results.mkdir(parents=True, exist_ok=True)
    log = (arguments.results / "runs.log").open("a")
    start = time.time()
    for round_number in range(1, arguments.rounds + 1):
        binaries = arguments.binaries if round_number % 2 else list(reversed(arguments.binaries))
        for test_case, section, samples in arguments.scenarios:
            for binary in binaries:
                single = [str(binary.resolve()), test_case, "-c", section, "--benchmark-samples", str(samples)]
                pool = [str(binary.resolve()), arguments.pool_test_case, "-c", section, "--benchmark-samples", str(samples)]
                # mode, its commands and their cores: None leaves the pool's threads to the scheduler
                modes = [("alone", [single], [0]), ("copies", [single] * arguments.copies, list(range(arguments.copies))), ("pool", [pool], [None])]
                for mode, commands, cores in modes:
                    waited = wait_until_cool(arguments.start_temp, arguments.cool_timeout)
                    before = temperature()
                    outputs = []
                    for index in range(len(commands)):
                        directory = arguments.results / slug(section) / (f"{mode}-c{index}" if mode == "copies" else mode)
                        directory.mkdir(parents=True, exist_ok=True)
                        outputs.append(directory / f"r{round_number}_{binary.stem}.xml")
                    with ThrottleSampler() as sampler:
                        run_start = time.time()
                        processes = []
                        try:
                            for command, output, core in zip(commands, outputs, cores):
                                processes.append(start_pinned([*command, "--reporter", "xml", "--out", str(output)], core))
                            codes = [process.wait() for process in processes]
                        except BaseException:
                            # A failed start or an interrupt must not leave the other copies running
                            for process in processes:
                                process.kill()
                            raise
                        duration = time.time() - run_start
                    suspect = sampler.suspect() or any(codes)
                    line = (f"{time.strftime('%H:%M:%S')} r{round_number} {binary.stem} {slug(section)} {mode}: exit {codes}, {duration:.1f} s, "
                            f"waited {waited:.0f} s, {before:.1f}->{temperature():.1f} C, {sampler.describe()}{', SUSPECT' if suspect else ''}")
                    print(line, flush=True)
                    log.write(line + "\n")
                    log.flush()
    print(f"{time.time() - start:.0f} s")


def read_suspects(results):
    suspects = set()
    for line in (results / "runs.log").read_text().splitlines():
        match = re.match(r"\S+ r(\d+) (\S+) (\S+) (\S+):.*SUSPECT", line)
        if match:
            suspects.add((int(match.group(1)), match.group(2), match.group(3), match.group(4)))
    return suspects


# Mean ms by round; copies: the round's mean over the copies. A file without the benchmark (no pool section) counts as absent.
def round_times(results, section, mode, label, suspects):
    by_round = {}
    directories = sorted((results / section).glob(f"{mode}-c*")) if mode == "copies" else [results / section / mode]
    for directory in directories:
        if not directory.is_dir():
            continue
        for path in directory.iterdir():
            # A full match: "r1_base.xml" must not count for a binary named "fixed_base" or the reverse.
            # Suspect runs are skipped before parsing: a failed process may leave a partial XML.
            match = re.fullmatch(rf"r(\d+)_{re.escape(label)}\.xml", path.name)
            if not match or (int(match.group(1)), label, section, mode) in suspects:
                continue
            benchmarks = read_benchmarks(ET.parse(path))
            if benchmarks:
                by_round.setdefault(int(match.group(1)), []).append(next(iter(benchmarks.values())) / 1e6)
    return {round_number: statistics.mean(times) for round_number, times in by_round.items()}


def print_summary(results, labels, copies):
    suspects = read_suspects(results)
    sections = sorted(path.name for path in results.iterdir() if path.is_dir())
    print(f"Suspect runs left out: {len(suspects)}")
    print(f"| Scenario | Binary | Alone ms | {copies} at once, each ms | At once / alone | Pool ms | At once / {copies} against pool |")
    print("|---|---|---:|---:|---:|---:|---:|")
    for section in sections:
        for label in labels:
            alone, at_once, pool = (round_times(results, section, mode, label, suspects) for mode in ("alone", "copies", "pool"))
            if not alone or not at_once:
                continue
            alone_ms, at_once_ms = statistics.median(alone.values()), statistics.median(at_once.values())
            pool_cells = f"{statistics.median(pool.values()):.2f} | {at_once_ms / copies / statistics.median(pool.values()):.2f}x" if pool else "- | -"
            print(f"| {section} | {label} | {alone_ms:.2f} | {at_once_ms:.2f} | {at_once_ms / alone_ms:.2f}x | {pool_cells} |")

    for label in labels[1:]:
        print()
        print(f"| Scenario | Mode | {label} against {labels[0]}: median of same-round ratios |")
        print("|---|---|---:|")
        for section in sections:
            for mode in ("alone", "copies", "pool"):
                reference, other = (round_times(results, section, mode, name, suspects) for name in (labels[0], label))
                ratios = [other[round_number] / reference[round_number] for round_number in reference if round_number in other]
                if ratios:
                    print(f"| {section} | {mode} | {(statistics.median(ratios) - 1) * 100:+.1f}% ({len(ratios)} rounds) |")


def main():
    parser = argparse.ArgumentParser(description="One resize in N single-threaded processes at once, against one alone and against the pool.")
    parser.add_argument("binaries", nargs="+", type=Path, help="test executables; the first is the reference of the summary")
    parser.add_argument("--scenario", dest="scenarios", action="append", type=parse_scenario, default=[], help='"<test case>|<section>|<samples>", repeatable')
    parser.add_argument("--results", type=Path, required=True)
    parser.add_argument("--rounds", type=int, default=3)
    parser.add_argument("--copies", type=int, default=os.cpu_count())
    parser.add_argument("--kernel", default="area")
    parser.add_argument("--pool-test-case", default="Parallel resize")
    parser.add_argument("--start-temp", type=float, default=65.0,
        help="the Pi 4 reached 80 C without a throttle flag; the default only stops back-to-back runs from adding up")
    parser.add_argument("--cool-timeout", type=float, default=180.0)
    parser.add_argument("--summary", action="store_true", help="print the tables from existing results, run nothing")
    arguments = parser.parse_args()
    if len({binary.stem for binary in arguments.binaries}) != len(arguments.binaries):
        raise SystemExit("The binaries' file names must differ: they label the results")
    if not arguments.summary:
        if not arguments.scenarios:
            raise SystemExit("Give at least one --scenario")
        if not set(range(arguments.copies)) <= os.sched_getaffinity(0):
            raise SystemExit(f"--copies {arguments.copies}: the copies need logical processors 0 to {arguments.copies - 1}")
        run_rounds(arguments)
    print_summary(arguments.results, [binary.stem for binary in arguments.binaries], arguments.copies)


if __name__ == "__main__":
    main()
