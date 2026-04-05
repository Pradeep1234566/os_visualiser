#include <stdio.h>
#include <string.h>

#include "proccess.h"

/* ─────────────────────────────────────────────────
   SCHEDULER.C

   Implements three classic CPU scheduling algorithms:

   1. FCFS  – First Come First Served
              Simple queue: whoever arrived first runs
              to completion.  No preemption.

   2. Round Robin (RR)
              Each process gets a fixed TIME QUANTUM.
              If it doesn't finish, it goes back to the
              end of the ready queue.  Fair but adds
              context-switch overhead.

   3. Priority
              Highest priority (lowest number) runs
              first.  Can starve low-priority processes.

   Interview tip: "I implemented context switching by
   setting the outgoing process back to READY and
   pushing it onto the tail of the queue.  A tick
   counter drives the simulation — each tick is one
   millisecond of CPU time."
───────────────────────────────────────────────── */

/* ── Simulation state (read by Python via shared memory) ── */
typedef struct {
    int      current_tick;
    int      running_pid;        /* -1 if idle                     */
    char     algorithm[16];      /* "RR", "FCFS", "PRIORITY"       */
    int      quantum;            /* only used for RR               */

    Process  table[MAX_PROCESSES];
    int      process_count;

    /* Per-tick event log (last 512 events) */
    char     log[512][64];
    int      log_count;
} SimState;

/* Global sim state — Python reads this via ctypes */
SimState SIM;

/* ══════════════════ QUEUE HELPERS ══════════════════ */

void queue_init(ReadyQueue *q) {
    q->head = q->tail = q->size = 0;
}

int queue_empty(ReadyQueue *q) {
    return q->size == 0;
}

void queue_push(ReadyQueue *q, Process *p) {
    if (q->size >= MAX_PROCESSES) return;
    q->procs[q->tail] = p;
    q->tail = (q->tail + 1) % MAX_PROCESSES;
    q->size++;
}

Process *queue_pop(ReadyQueue *q) {
    if (queue_empty(q)) return NULL;
    Process *p = q->procs[q->head];
    q->head = (q->head + 1) % MAX_PROCESSES;
    q->size--;
    return p;
}

/* Pick highest-priority process without removing others */
Process *queue_pop_priority(ReadyQueue *q) {
    if (queue_empty(q)) return NULL;

    int best_idx = q->head;
    int best_pri = q->procs[q->head]->priority;

    for (int i = 0; i < q->size; i++) {
        int idx = (q->head + i) % MAX_PROCESSES;
        if (q->procs[idx]->priority < best_pri) {
            best_pri = q->procs[idx]->priority;
            best_idx = idx;
        }
    }

    /* Swap best to head so queue_pop grabs it */
    Process *tmp          = q->procs[q->head];
    q->procs[q->head]     = q->procs[best_idx];
    q->procs[best_idx]    = tmp;

    return queue_pop(q);
}

/* ══════════════════ SIM INIT ══════════════════ */

void sim_init(const char *algorithm, int quantum) {
    memset(&SIM, 0, sizeof(SIM));
    strncpy(SIM.algorithm, algorithm, 15);
    SIM.quantum       = quantum > 0 ? quantum : 4;
    SIM.running_pid   = -1;
    SIM.current_tick  = 0;
    SIM.process_count = 0;
    SIM.log_count     = 0;
}

void sim_add_process(int pid, const char *name,
                     int burst, int arrival, int priority) {
    if (SIM.process_count >= MAX_PROCESSES) return;
    Process *p       = &SIM.table[SIM.process_count++];
    p->pid           = pid;
    strncpy(p->name, name, 31);
    p->state         = NEW;
    p->burst_time    = burst;
    p->remaining_time= burst;
    p->arrival_time  = arrival;
    p->priority      = priority;
    p->waiting_time  = 0;
    p->turnaround_time = 0;
    p->gantt_count   = 0;
}

/* ══════════════════ TICK ENGINE ══════════════════ */

/*
   sim_tick() advances the simulation by ONE millisecond.

   Each tick:
     1. Move newly arrived processes from NEW → READY queue
     2. Pick the next process according to the algorithm
     3. Run it for 1ms (decrement remaining_time)
     4. If quantum expired or process finished → context switch
     5. Log what happened

   This is the heart of the scheduler.
*/

static ReadyQueue ready_queue;
static int        queue_ready = 0;   /* 1 after first tick inits queue */
static int        quantum_counter = 0;
static Process   *current = NULL;

void sim_tick(void) {

    /* Lazy-init the queue on first tick */
    if (!queue_ready) {
        queue_init(&ready_queue);
        queue_ready = 1;
    }

    int tick = SIM.current_tick;

    /* ── Step 1: Admit newly arrived processes ── */
    for (int i = 0; i < SIM.process_count; i++) {
        Process *p = &SIM.table[i];
        if (p->state == NEW && p->arrival_time <= tick) {
            p->state = READY;
            queue_push(&ready_queue, p);
            if (SIM.log_count < 512)
                snprintf(SIM.log[SIM.log_count++], 64,
                    "[%d] %s (PID %d) arrived → READY",
                    tick, p->name, p->pid);
        }
    }

    /* ── Step 2: Pick next process if CPU is idle ── */
    if (current == NULL && !queue_empty(&ready_queue)) {
        if (strcmp(SIM.algorithm, "PRIORITY") == 0)
            current = queue_pop_priority(&ready_queue);
        else
            current = queue_pop(&ready_queue);  /* FCFS and RR same pop */

        current->state = RUNNING;
        quantum_counter = 0;

        /* Record Gantt start */
        int g = current->gantt_count;
        current->gantt_start[g] = tick;

        SIM.running_pid = current->pid;

        if (SIM.log_count < 512)
            snprintf(SIM.log[SIM.log_count++], 64,
                "[%d] Dispatch PID %d (%s)",
                tick, current->pid, current->name);
    }

    /* ── Step 3: Run current process for 1 tick ── */
    if (current != NULL) {
        current->remaining_time--;
        quantum_counter++;

        /* Increment waiting time for all READY processes */
        for (int i = 0; i < SIM.process_count; i++) {
            if (SIM.table[i].state == READY)
                SIM.table[i].waiting_time++;
        }

        int done     = (current->remaining_time == 0);
        int preempt  = (strcmp(SIM.algorithm, "RR") == 0 &&
                        quantum_counter >= SIM.quantum &&
                        !done);

        if (done || preempt) {
            /* Close the Gantt slice */
            int g = current->gantt_count;
            current->gantt_end[g] = tick + 1;
            current->gantt_count++;

            if (done) {
                current->state           = TERMINATED;
                current->completion_time = tick + 1;
                current->turnaround_time = current->completion_time
                                         - current->arrival_time;
                SIM.running_pid = -1;

                if (SIM.log_count < 512)
                    snprintf(SIM.log[SIM.log_count++], 64,
                        "[%d] PID %d DONE  wait=%d  TAT=%d",
                        tick + 1, current->pid,
                        current->waiting_time,
                        current->turnaround_time);
            } else {
                /* Preempt: push back to tail of ready queue */
                current->state = READY;
                queue_push(&ready_queue, current);
                SIM.running_pid = -1;

                if (SIM.log_count < 512)
                    snprintf(SIM.log[SIM.log_count++], 64,
                        "[%d] PID %d preempted (quantum=%d)",
                        tick + 1, current->pid, SIM.quantum);
            }
            current = NULL;
        }
    } else {
        SIM.running_pid = -1;  /* CPU idle */
    }

    SIM.current_tick++;
}

/* ══════════════════ QUERY HELPERS ══════════════════ */
/* Called by Python to read state without advancing time */

SimState *sim_get_state(void) {
    return &SIM;
}

int sim_all_done(void) {
    for (int i = 0; i < SIM.process_count; i++)
        if (SIM.table[i].state != TERMINATED) return 0;
    return 1;
}

void sim_reset(void) {
    queue_ready = 0;
    current     = NULL;
    sim_init(SIM.algorithm, SIM.quantum);
}