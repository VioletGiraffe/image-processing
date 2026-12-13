# Runs benchmark binaries in alternating rounds, one Catch2 XML per run, for compare_benchmark_rounds.py.
# Alternating: the machine's drift over the session lands on every binary alike.
# A binary's label is its file name without the extension; labels must differ.
# --kernels KERNEL,...: each binary runs once per kernel in a round, labelled <stem>-<kernel>.
# The Qt libraries must be loadable: QT_ROOT_DIR's bin directory is put on PATH when the variable is set.
# --pinned NAME=MASK, repeatable: a series of the same rounds pinned to the logical processors of a hexadecimal mask,
# its results in <results>/NAME. The series run each binary at the same time: one per core type of a hybrid CPU, P=4 and E=1000 on a 12600K.
# A mask of one logical processor gets no threaded rows: the benchmark skips them.
import argparse
import os
import platform
import subprocess
import sys
import time
from pathlib import Path


NO_CONTROLS_VARIABLE = "IMAGE_PROCESSING_BENCHMARK_NO_CONTROLS"
CONTROLS_ONLY_VARIABLE = "IMAGE_PROCESSING_BENCHMARK_CONTROLS_ONLY"
KERNEL_VARIABLE = "IMAGE_PROCESSING_BENCHMARK_KERNEL"
KERNELS = ("auto", "catmullrom", "lanczos3", "area")
# Other processes below this much CPU time over a run are not reported
REPORTED_CPU_SECONDS = 0.5
HIGH_PRIORITY_CLASS = 0x80


# Starts a benchmark run, pinned to the mask's logical processors where one is given.
# A pinned run on Windows also gets high priority; on Linux raising it needs privileges, and it is left as it is.
def start_run(command, environment, affinity_mask):
    if affinity_mask is None:
        return subprocess.Popen(command, env=environment, stdout=subprocess.DEVNULL)

    if platform.system() == "Windows":
        import ctypes
        process = subprocess.Popen(command, env=environment, stdout=subprocess.DEVNULL, creationflags=HIGH_PRIORITY_CLASS)
        # Set after the start: the loader's first milliseconds run unpinned
        set_affinity = ctypes.windll.kernel32.SetProcessAffinityMask
        set_affinity.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
        if not set_affinity(int(process._handle), affinity_mask):
            process.kill()
            raise SystemExit(f"Affinity mask {affinity_mask:x} was refused: does this machine have those processors?")
        return process

    processors = {index for index in range(affinity_mask.bit_length()) if affinity_mask >> index & 1}
    return subprocess.Popen(command, env=environment, stdout=subprocess.DEVNULL, preexec_fn=lambda: os.sched_setaffinity(0, processors))


# CPU seconds and name by process id; empty where the platform has no reader here
def process_cpu_seconds():
    system = platform.system()
    processes = {}
    if system == "Linux":
        ticks_per_second = os.sysconf("SC_CLK_TCK")
        for entry in Path("/proc").iterdir():
            if not entry.name.isdigit():
                continue
            try:
                stat = (entry / "stat").read_text()
            except OSError:
                continue  # The process ended
            # The name is parenthesized and may itself hold spaces and parentheses
            name = stat[stat.index("(") + 1:stat.rindex(")")]
            fields = stat[stat.rindex(")") + 2:].split()
            processes[int(entry.name)] = ((int(fields[11]) + int(fields[12])) / ticks_per_second, name)
    elif system == "Windows":
        # Protected processes report no CPU time
        command = "Get-Process | Where-Object { $null -ne $_.CPU } | ForEach-Object { '{0}|{1}|{2}' -f $_.Id, $_.CPU.ToString([cultureinfo]::InvariantCulture), $_.Name }"
        listing = subprocess.run(["powershell", "-NoProfile", "-Command", command], capture_output=True, text=True).stdout
        for line in listing.splitlines():
            process_id, seconds, name = line.split("|", 2)
            processes[int(process_id)] = (float(seconds), name)
    elif system == "Darwin":
        # time is [[dd-]hh:]mm:ss.ss; comm is the executable's path, which may hold spaces
        listing = subprocess.run(["ps", "-A", "-o", "pid=,time=,comm="], capture_output=True, text=True).stdout
        for line in listing.splitlines():
            process_id, cpu_time, path = line.split(None, 2)
            days, _, clock = cpu_time.rpartition("-")
            seconds = sum(float(part) * 60 ** power for power, part in enumerate(reversed(clock.split(":"))))
            processes[int(process_id)] = (int(days or 0) * 86400 + seconds, Path(path).name)
    return processes


# Names of the Windows services each process hosts, by process id: an svchost is anonymous without them. Empty elsewhere.
# Missing for a service that stopped before the lookup.
def hosted_services(process_ids):
    if platform.system() != "Windows" or not process_ids:
        return {}
    process_filter = " OR ".join(f"ProcessId={process_id}" for process_id in process_ids)
    command = f"Get-CimInstance Win32_Service -Filter '{process_filter}' | ForEach-Object {{ '{{0}}|{{1}}' -f $_.ProcessId, $_.Name }}"
    listing = subprocess.run(["powershell", "-NoProfile", "-Command", command], capture_output=True, text=True).stdout
    services = {}
    for line in listing.splitlines():
        process_id, name = line.split("|", 1)
        services.setdefault(int(process_id), []).append(name)
    return services


def busiest_other_processes(before, after, own_name):
    # Linux reports a name's first 15 characters
    own_names = (own_name, own_name[:15])
    used = [(after[process_id][0] - seconds, name, process_id) for process_id, (seconds, name) in before.items() if process_id in after and name not in own_names]
    used = sorted((item for item in used if item[0] >= REPORTED_CPU_SECONDS), reverse=True)[:4]
    services = hosted_services([process_id for _, _, process_id in used])
    return ", ".join(f"{name}{' (' + ', '.join(sorted(services[process_id])) + ')' if process_id in services else ''} {seconds:.1f} s"
                     for seconds, name, process_id in used) or f"none above {REPORTED_CPU_SECONDS} s"


# runs: (binary, label, environment) each, in a round's order.
# series: (name, affinity mask or None, results directory) each. Every series runs a binary at the same time as the others.
# Returns whether every run exited with 0.
def run_rounds(runs, rounds, series, catch_arguments):
    for _, _, results in series:
        results.mkdir(parents=True, exist_ok=True)
    succeeded = True
    for round_number in range(1, rounds + 1):
        for binary, label, environment in runs:
            # The snapshots stay outside the timed work, every series' alike
            before = process_cpu_seconds()
            started = time.monotonic()
            running = {}
            try:
                for name, mask, results in series:
                    output = results / f"r{round_number}_{label}.xml"
                    running[name] = start_run([str(binary.resolve()), *catch_arguments, "--reporter", "xml", "--out", str(output)], environment, mask)
            except BaseException:
                # A series that could not start must not leave the others' runs behind
                for process in running.values():
                    process.kill()
                raise
            finished = {}
            while len(finished) < len(running):
                for name, process in running.items():
                    if name not in finished and process.poll() is not None:
                        finished[name] = time.monotonic() - started
                time.sleep(0.1)
            others = busiest_other_processes(before, process_cpu_seconds(), binary.stem)
            for name, process in running.items():
                print(f"{time.strftime('%H:%M:%S')} {name + ' ' if name else ''}round {round_number} {label}: exit {process.returncode}, {finished[name]:.0f} s; other CPU: {others}", flush=True)
                succeeded = succeeded and process.returncode == 0
    return succeeded


def parse_pinned_series(text):
    name, separator, mask = text.partition("=")
    try:
        if not name or not separator:
            raise ValueError
        return name, int(mask, 16)
    except ValueError:
        raise argparse.ArgumentTypeError(f"'{text}' is not NAME=MASK with a hexadecimal mask") from None


def parse_kernels(text):
    kernels = text.split(",")
    if any(kernel not in KERNELS for kernel in kernels) or len(set(kernels)) != len(kernels):
        raise argparse.ArgumentTypeError(f"'{text}' is not a list of distinct kernels out of {', '.join(KERNELS)}")
    return kernels


def main():
    parser = argparse.ArgumentParser(
        description="Runs benchmark binaries in alternating rounds, one Catch2 XML per run.",
        epilog="Arguments after -- go to each binary: a test spec, -c <section>, --benchmark-samples <n>.")
    parser.add_argument("binaries", nargs="+", type=Path, help="test executables, each built from one variant")
    parser.add_argument("--rounds", type=int, default=6)
    parser.add_argument("--results", type=Path, default=Path("benchmark-rounds"), help="directory for r<round>_<label>.xml (default: %(default)s)")
    controls = parser.add_mutually_exclusive_group()
    controls.add_argument("--no-controls", action="store_true", help="skip the QImage and SSE4.1 runs: about half the time")
    controls.add_argument("--controls-only", action="store_true", help="only the QImage runs: one binary times them for every build")
    parser.add_argument("--pinned", action="append", default=[], type=parse_pinned_series, metavar="NAME=MASK",
        help="a series pinned to a hexadecimal affinity mask, results in <results>/NAME; repeat for series that run at the same time")
    parser.add_argument("--kernels", type=parse_kernels, metavar="KERNEL,...",
        help=f"each binary runs once per kernel, labelled <stem>-<kernel>; kernels: {', '.join(KERNELS)}")
    # Split by hand: argparse would take what follows -- as more binaries
    own_arguments, catch_arguments = sys.argv[1:], []
    if "--" in own_arguments:
        separator = own_arguments.index("--")
        own_arguments, catch_arguments = own_arguments[:separator], own_arguments[separator + 1:]
    arguments = parser.parse_args(own_arguments)

    for binary in arguments.binaries:
        if not binary.is_file():
            raise SystemExit(f"Not found: {binary}")

    # Catch2 rejects a repeated option, so a default is added only when the caller did not pass that option
    if not catch_arguments or catch_arguments[0].startswith("-"):
        catch_arguments.insert(0, "[!benchmark]")
    if "--benchmark-samples" not in catch_arguments:
        catch_arguments += ["--benchmark-samples", "10"]
    if "--benchmark-no-analysis" not in catch_arguments:
        catch_arguments.append("--benchmark-no-analysis")

    environment = dict(os.environ)
    # Keeps QImage::scaled, the control, single-threaded
    environment["QT_NO_GUI_THREADPOOL"] = "1"
    if arguments.no_controls:
        environment[NO_CONTROLS_VARIABLE] = "1"
    if arguments.controls_only:
        environment[CONTROLS_ONLY_VARIABLE] = "1"
    if environment.get("QT_ROOT_DIR"):
        environment["PATH"] = str(Path(environment["QT_ROOT_DIR"]) / "bin") + os.pathsep + environment["PATH"]

    if arguments.kernels:
        runs = [(binary, f"{binary.stem}-{kernel}", {**environment, KERNEL_VARIABLE: kernel})
                for binary in arguments.binaries for kernel in arguments.kernels]
    else:
        runs = [(binary, binary.stem, environment) for binary in arguments.binaries]
    labels = [label for _, label, _ in runs]
    if len(set(labels)) != len(labels):
        raise SystemExit("Two runs share a label: rename one file.")

    names = [name for name, _ in arguments.pinned]
    if len(set(names)) != len(names):
        raise SystemExit("Two pinned series share a name.")

    series = [(name, mask, arguments.results / name) for name, mask in arguments.pinned] or [("", None, arguments.results)]
    sys.exit(0 if run_rounds(runs, arguments.rounds, series, catch_arguments) else 1)

if __name__ == "__main__":
    main()
