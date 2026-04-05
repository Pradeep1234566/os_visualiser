#include <stdio.h>
#include <string.h>
#include "proccess.h"

/* Pull in the scheduler code directly for testing */
#include "scheduler.c"

void print_separator(void) {
    printf("\n%s\n", "─────────────────────────────────────────");
}

void run_test(const char *algo, int quantum) {
    print_separator();
    printf("Algorithm: %s  (quantum=%d)\n", algo, quantum);
    print_separator();

    sim_init(algo, quantum);

    /* Add 4 processes: pid, name, burst_time, arrival_time, priority */
    sim_add_process(1, "Chrome",   8,  0, 2);
    sim_add_process(2, "Spotify",  4,  1, 1);
    sim_add_process(3, "Terminal", 6,  2, 3);
    sim_add_process(4, "VSCode",   3,  3, 1);

    /* Run until all processes finish (max 100 ticks safety) */
    int safety = 0;
    while (!sim_all_done() && safety++ < 100)
        sim_tick();

    /* Print event log */
    printf("Event log:\n");
    for (int i = 0; i < SIM.log_count; i++)
        printf("  %s\n", SIM.log[i]);

    /* Print results table */
    printf("\nResults:\n");
    printf("  %-12s %6s %6s %8s %10s\n",
           "Process", "Burst", "Wait", "Turnaround", "Completion");
    for (int i = 0; i < SIM.process_count; i++) {
        Process *p = &SIM.table[i];
        printf("  %-12s %6d %6d %10d %10d\n",
               p->name, p->burst_time,
               p->waiting_time, p->turnaround_time, p->completion_time);
    }

    /* Print Gantt chart as ASCII */
    printf("\nGantt chart:\n  ");
    for (int i = 0; i < SIM.process_count; i++) {
        Process *p = &SIM.table[i];
        for (int g = 0; g < p->gantt_count; g++) {
            printf("[PID%d:%d-%d] ",
                   p->pid, p->gantt_start[g], p->gantt_end[g]);
        }
    }
    printf("\n");
}

int main(void) {
    run_test("FCFS",     4);
    run_test("RR",       4);
    run_test("PRIORITY", 4);
    return 0;
}