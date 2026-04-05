#ifndef PROCESS_H
#define PROCESS_H

/* ─────────────────────────────────────────────────
   PROCESS CONTROL BLOCK (PCB)

   In a real OS, the kernel keeps one of these for
   every running process.  We're simulating that.

   Interview tip: "A PCB is the OS's data structure
   that represents a process.  When the scheduler
   context-switches, it saves CPU registers into the
   outgoing PCB and restores them from the incoming
   one."
───────────────────────────────────────────────── */

#define MAX_PROCESSES 64

/* Every process is in exactly one of these states */
typedef enum {
    NEW,        /* just created, not yet in ready queue   */
    READY,      /* waiting for CPU time                   */
    RUNNING,    /* currently on the CPU                   */
    WAITING,    /* blocked on I/O or a semaphore          */
    TERMINATED  /* finished execution                     */
} ProcessState;

/* The PCB itself */
typedef struct {
    int          pid;            /* unique process ID                  */
    char         name[32];       /* human-readable label               */
    ProcessState state;          /* current lifecycle state            */

    int          burst_time;     /* total CPU time needed (ms)         */
    int          remaining_time; /* how much CPU time is left          */
    int          arrival_time;   /* when this process entered system   */
    int          priority;       /* lower number = higher priority     */

    /* Stats we'll visualise */
    int          waiting_time;   /* total time spent in READY state    */
    int          turnaround_time;/* completion_time - arrival_time     */
    int          completion_time;

    /* For Gantt chart: log of (start_tick, end_tick) slices */
    int          gantt_start[256];
    int          gantt_end[256];
    int          gantt_count;
} Process;

/* A fixed-size ready queue (circular array) */
typedef struct {
    Process *procs[MAX_PROCESSES]; /* pointers into our process table  */
    int      head;
    int      tail;
    int      size;
} ReadyQueue;

/* ── Queue helpers (implemented in scheduler.c) ── */
void    queue_init  (ReadyQueue *q);
int     queue_empty (ReadyQueue *q);
void    queue_push  (ReadyQueue *q, Process *p);
Process *queue_pop  (ReadyQueue *q);

#endif /* PROCESS_H */