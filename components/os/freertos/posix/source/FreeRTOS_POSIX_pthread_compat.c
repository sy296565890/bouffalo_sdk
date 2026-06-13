/* Compatibility implementation for pthread key/once and TLS destructors */
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "FreeRTOS_POSIX.h"
#include "errno.h"
#include "FreeRTOS_POSIX/pthread.h"
#include "FreeRTOS_POSIX/sys/types.h"
#include "FreeRTOS.h"
#include "task.h"

#define MAX_PTHREAD_KEYS 32

typedef struct { int used; void (*dtor)(void*); } key_entry_t;
static key_entry_t key_table[MAX_PTHREAD_KEYS];

typedef struct task_tls_node {
    TaskHandle_t task;
    void **values;
    struct task_tls_node *next;
} task_tls_node_t;

static task_tls_node_t *task_tls_list = NULL;

/* forward declaration for destructor runner used by pthread.c */
void posix_pthread_run_tls_destructors(TaskHandle_t task);

/* pthread key (TLS) stubs */
int pthread_key_create(pthread_key_t *key, void (*dtor)(void*)) {
    if (key == NULL) return EINVAL;
    taskENTER_CRITICAL();
    for (int i = 0; i < MAX_PTHREAD_KEYS; ++i) {
        if (!key_table[i].used) {
            key_table[i].used = 1;
            key_table[i].dtor = dtor;
            *key = (pthread_key_t)i;
            taskEXIT_CRITICAL();
            return 0;
        }
    }
    taskEXIT_CRITICAL();
    return EAGAIN;
}

int pthread_key_delete(pthread_key_t key) {
    if ((int)key < 0 || (int)key >= MAX_PTHREAD_KEYS) return EINVAL;
    taskENTER_CRITICAL();
    void (*dtor)(void*) = key_table[key].dtor;
    key_table[key].used = 0;
    key_table[key].dtor = NULL;

    /* Call destructor for all tasks which have a value for this key */
    task_tls_node_t *n = task_tls_list;
    while (n) {
        if (n->values && n->values[key]) {
            void *val = n->values[key];
            n->values[key] = NULL;
            if (dtor) {
                taskEXIT_CRITICAL();
                dtor(val);
                taskENTER_CRITICAL();
            }
        }
        n = n->next;
    }
    taskEXIT_CRITICAL();
    return 0;
}

void* pthread_getspecific(pthread_key_t key) {
    if ((int)key < 0 || (int)key >= MAX_PTHREAD_KEYS) return NULL;
    TaskHandle_t cur = xTaskGetCurrentTaskHandle();
    taskENTER_CRITICAL();
    task_tls_node_t *n = task_tls_list;
    while (n) {
        if (n->task == cur) {
            void *ret = NULL;
            if (n->values) ret = n->values[key];
            taskEXIT_CRITICAL();
            return ret;
        }
        n = n->next;
    }
    taskEXIT_CRITICAL();
    return NULL;
}

int pthread_setspecific(pthread_key_t key, const void *value) {
    if ((int)key < 0 || (int)key >= MAX_PTHREAD_KEYS) return EINVAL;
    TaskHandle_t cur = xTaskGetCurrentTaskHandle();
    taskENTER_CRITICAL();
    task_tls_node_t *n = task_tls_list;
    while (n) {
        if (n->task == cur) break;
        n = n->next;
    }
    if (!n) {
        /* create node */
        n = (task_tls_node_t*)pvPortMalloc(sizeof(task_tls_node_t));
        if (!n) { taskEXIT_CRITICAL(); return ENOMEM; }
        n->task = cur;
        n->values = (void**)pvPortMalloc(sizeof(void*) * MAX_PTHREAD_KEYS);
        if (!n->values) { vPortFree(n); taskEXIT_CRITICAL(); return ENOMEM; }
        memset(n->values, 0, sizeof(void*) * MAX_PTHREAD_KEYS);
        n->next = task_tls_list;
        task_tls_list = n;
    }
    n->values[key] = (void*)value;
    taskEXIT_CRITICAL();
    return 0;
}

/* pthread_once stub - execute init once in a simple, non-threadsafe way
 * Suitable for single-core or simple usage where full atomic-once isn't required. */
int pthread_once(pthread_once_t *once, void (*init)(void)) {
    if (once == NULL || init == NULL) return EINVAL;
    taskENTER_CRITICAL();
    if (*once == 0) {
        *once = 1;
        taskEXIT_CRITICAL();
        init();
        return 0;
    }
    taskEXIT_CRITICAL();
    return 0;
}

/* Run TLS destructors for a task and free its storage. Called from pthread exit/join paths. */
void posix_pthread_run_tls_destructors(TaskHandle_t task) {
    taskENTER_CRITICAL();
    task_tls_node_t **pp = &task_tls_list;
    while (*pp) {
        task_tls_node_t *n = *pp;
        if (n->task == task) {
            /* remove from list */
            *pp = n->next;
            taskEXIT_CRITICAL();
            /* call destructors outside critical region */
            for (int i = 0; i < MAX_PTHREAD_KEYS; ++i) {
                if (n->values && n->values[i] && key_table[i].used && key_table[i].dtor) {
                    void *val = n->values[i];
                    key_table[i].dtor(val);
                }
            }
            if (n->values) vPortFree(n->values);
            vPortFree(n);
            return;
        }
        pp = &((*pp)->next);
    }
    taskEXIT_CRITICAL();
}
