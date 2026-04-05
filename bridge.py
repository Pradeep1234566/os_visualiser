"""
bridge.py — Python ↔ C bridge using ctypes

What's happening here:
  1. We load scheduler.dll into Python's memory
  2. We mirror every C struct as a Python class
     (ctypes.Structure maps field-by-field to the exact
      same memory layout the C code uses)
  3. We expose clean Python functions that call sim_init,
     sim_add_process, sim_tick, sim_get_state

Interview tip:
  "ctypes.Structure lets you describe a C struct's memory
   layout in Python. When C writes into that memory and
   Python reads it via a pointer, no serialization happens
   — both sides look at the same bytes. That's why it's
   fast enough to stream 60 ticks/second to a Flutter UI."
"""

import ctypes
import os
import sys

# ── Load the shared library ──────────────────────────────
# Look for the DLL next to this file
BASE = os.path.dirname(os.path.abspath(__file__))

if sys.platform == "win32":
    LIB_PATH = os.path.join(BASE, "scheduler.dll")
else:
    LIB_PATH = os.path.join(BASE, "scheduler.so")

try:
    lib = ctypes.CDLL(LIB_PATH)
    print(f"[bridge] Loaded {LIB_PATH}")
except OSError as e:
    raise RuntimeError(
        f"Could not load scheduler library at {LIB_PATH}.\n"
        f"Did you run: gcc -shared -fPIC -o scheduler.dll scheduler.c ?\n"
        f"Original error: {e}"
    )

# ── Mirror the C structs in Python ───────────────────────
MAX_PROCESSES = 64
MAX_GANTT     = 256
MAX_LOG       = 512

class Process(ctypes.Structure):
    """
    Mirrors the Process struct from process.h exactly.
    Field order and types MUST match the C definition —
    ctypes lays them out in memory the same way GCC does.
    """
    _fields_ = [
        ("pid",             ctypes.c_int),
        ("name",            ctypes.c_char * 32),
        ("state",           ctypes.c_int),          # ProcessState enum

        ("burst_time",      ctypes.c_int),
        ("remaining_time",  ctypes.c_int),
        ("arrival_time",    ctypes.c_int),
        ("priority",        ctypes.c_int),

        ("waiting_time",    ctypes.c_int),
        ("turnaround_time", ctypes.c_int),
        ("completion_time", ctypes.c_int),

        ("gantt_start",     ctypes.c_int * MAX_GANTT),
        ("gantt_end",       ctypes.c_int * MAX_GANTT),
        ("gantt_count",     ctypes.c_int),
    ]

class SimState(ctypes.Structure):
    """
    Mirrors the SimState struct from scheduler.c.
    Python reads this pointer directly — whatever C wrote
    is immediately visible here with zero copying.
    """
    _fields_ = [
        ("current_tick",    ctypes.c_int),
        ("running_pid",     ctypes.c_int),
        ("algorithm",       ctypes.c_char * 16),
        ("quantum",         ctypes.c_int),

        ("table",           Process * MAX_PROCESSES),
        ("process_count",   ctypes.c_int),

        ("log",             (ctypes.c_char * 64) * MAX_LOG),
        ("log_count",       ctypes.c_int),
    ]

# ── Tell ctypes the return types of each C function ──────
# Without this ctypes assumes every function returns int,
# which corrupts pointer returns on 64-bit systems.
lib.sim_get_state.restype  = ctypes.POINTER(SimState)
lib.sim_get_state.argtypes = []

lib.sim_init.restype       = None
lib.sim_init.argtypes      = [ctypes.c_char_p, ctypes.c_int]

lib.sim_add_process.restype  = None
lib.sim_add_process.argtypes = [
    ctypes.c_int,    # pid
    ctypes.c_char_p, # name
    ctypes.c_int,    # burst_time
    ctypes.c_int,    # arrival_time
    ctypes.c_int,    # priority
]

lib.sim_tick.restype    = None
lib.sim_tick.argtypes   = []

lib.sim_all_done.restype  = ctypes.c_int
lib.sim_all_done.argtypes = []

lib.sim_reset.restype   = None
lib.sim_reset.argtypes  = []

# ── Clean Python API ─────────────────────────────────────
# These are what the FastAPI server will call.
# We convert C types to plain Python dicts here so the
# rest of the codebase never has to touch ctypes.

STATE_NAMES = {0: "NEW", 1: "READY", 2: "RUNNING",
               3: "WAITING", 4: "TERMINATED"}

def init(algorithm: str = "RR", quantum: int = 4):
    """Initialise (or re-initialise) the simulation."""
    lib.sim_init(algorithm.encode(), quantum)


def add_process(pid: int, name: str,
                burst: int, arrival: int, priority: int):
    """Add one process to the simulation before it starts."""
    lib.sim_add_process(pid, name.encode(), burst, arrival, priority)


def tick():
    """Advance simulation by exactly 1 ms."""
    lib.sim_tick()


def all_done() -> bool:
    """True when every process has TERMINATED."""
    return bool(lib.sim_all_done())


def get_state() -> dict:
    """
    Return the full simulation state as a plain Python dict.
    This is what gets serialised to JSON and sent over WebSocket.
    """
    ptr = lib.sim_get_state()
    s   = ptr.contents          # dereference the pointer

    processes = []
    for i in range(s.process_count):
        p = s.table[i]
        gantt = [
            {"start": p.gantt_start[g], "end": p.gantt_end[g]}
            for g in range(p.gantt_count)
        ]
        processes.append({
            "pid":             p.pid,
            "name":            p.name.decode(),
            "state":           STATE_NAMES.get(p.state, "UNKNOWN"),
            "burst_time":      p.burst_time,
            "remaining_time":  p.remaining_time,
            "arrival_time":    p.arrival_time,
            "priority":        p.priority,
            "waiting_time":    p.waiting_time,
            "turnaround_time": p.turnaround_time,
            "completion_time": p.completion_time,
            "gantt":           gantt,
        })

    logs = [
        bytes(s.log[i]).decode(errors="ignore").rstrip("\x00")
        for i in range(s.log_count)
    ]

    return {
        "tick":        s.current_tick,
        "running_pid": s.running_pid,
        "algorithm":   s.algorithm.decode(),
        "quantum":     s.quantum,
        "processes":   processes,
        "logs":        logs,
    }


def reset():
    """Reset simulation keeping the same algorithm/quantum."""
    lib.sim_reset()


# ── Quick self-test ───────────────────────────────────────
if __name__ == "__main__":
    print("\n── Testing Round Robin ──")
    init("RR", 4)
    add_process(1, "Chrome",   8, 0, 2)
    add_process(2, "Spotify",  4, 1, 1)
    add_process(3, "Terminal", 6, 2, 3)
    add_process(4, "VSCode",   3, 3, 1)

    while not all_done():
        tick()

    state = get_state()
    print(f"Finished at tick: {state['tick']}")
    print(f"\n{'Name':<12} {'Burst':>6} {'Wait':>6} {'TAT':>6}")
    print("─" * 34)
    for p in state["processes"]:
        print(f"{p['name']:<12} {p['burst_time']:>6} "
              f"{p['waiting_time']:>6} {p['turnaround_time']:>6}")

    print(f"\nLast 5 log entries:")
    for entry in state["logs"][-5:]:
        print(f"  {entry}")