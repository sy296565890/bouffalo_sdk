/* C++ runtime support: implement __cxa_atexit, __cxa_finalize, and __dso_handle */

#include "FreeRTOS.h"
#include "task.h"
#include <stdlib.h>
#include <stdint.h>

typedef void (*cxa_dtor_t)(void*);

#define MAX_CXA_ATEXIT 128

typedef struct {
    cxa_dtor_t dtor;
    void *arg;
    void *dso;
} cxa_entry_t;

static cxa_entry_t cxa_table[MAX_CXA_ATEXIT];
static int cxa_count = 0;

/* Provide a __dso_handle symbol required by libstdc++ */
void * __dso_handle = &__dso_handle;

int __cxa_atexit(void (*func)(void *), void *arg, void *d) {
    taskENTER_CRITICAL();
    if (cxa_count >= MAX_CXA_ATEXIT) {
        taskEXIT_CRITICAL();
        return -1;
    }
    cxa_table[cxa_count].dtor = func;
    cxa_table[cxa_count].arg = arg;
    cxa_table[cxa_count].dso = d;
    cxa_count++;
    taskEXIT_CRITICAL();
    return 0;
}

void __cxa_finalize(void *d) {
    /* Call matching destructors in reverse registration order.
       If d == NULL call all destructors. */
    for (;;) {
        int idx = -1;
        taskENTER_CRITICAL();
        for (int i = cxa_count - 1; i >= 0; --i) {
            if (cxa_table[i].dtor != NULL && (d == NULL || cxa_table[i].dso == d)) {
                idx = i;
                /* steal entry */
                cxa_dtor_t fn = cxa_table[i].dtor;
                void *arg = cxa_table[i].arg;
                cxa_table[i].dtor = NULL;
                cxa_table[i].arg = NULL;
                cxa_table[i].dso = NULL;
                cxa_count = i; /* truncate list */
                taskEXIT_CRITICAL();
                if (fn) fn(arg);
                break;
            }
        }
        if (idx == -1) {
            taskEXIT_CRITICAL();
            break;
        }
    }
}
