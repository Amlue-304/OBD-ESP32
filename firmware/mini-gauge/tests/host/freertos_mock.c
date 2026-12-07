#define _POSIX_C_SOURCE 200809L
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdint.h>
#include <stdatomic.h>
struct test_queue { pthread_mutex_t lock; pthread_cond_t cond; unsigned cap,size,head,count; unsigned char *bytes; };
struct test_mutex { pthread_mutex_t lock; };
QueueHandle_t xQueueCreate(unsigned cap,unsigned size) {
 struct test_queue *q=calloc(1,sizeof(*q)); if(!q)return NULL; q->bytes=calloc(cap,size); if(!q->bytes){free(q);return NULL;}
 q->cap=cap;q->size=size;pthread_mutex_init(&q->lock,NULL);pthread_cond_init(&q->cond,NULL);return q;
}
int xQueueSend(QueueHandle_t q,const void *item,TickType_t wait) {
 (void)wait;pthread_mutex_lock(&q->lock);if(q->count==q->cap){pthread_mutex_unlock(&q->lock);return 0;}
 unsigned at=(q->head+q->count)%q->cap;memcpy(q->bytes+at*q->size,item,q->size);q->count++;pthread_cond_signal(&q->cond);pthread_mutex_unlock(&q->lock);return 1;
}
int xQueueReceive(QueueHandle_t q,void *item,TickType_t wait) {
 struct timespec ts; clock_gettime(CLOCK_REALTIME,&ts);ts.tv_sec+=wait/1000;ts.tv_nsec+=(long)(wait%1000)*1000000;
 if(ts.tv_nsec>=1000000000){ts.tv_sec++;ts.tv_nsec-=1000000000;}
 pthread_mutex_lock(&q->lock);while(!q->count)if(pthread_cond_timedwait(&q->cond,&q->lock,&ts)) {pthread_mutex_unlock(&q->lock);return 0;}
 memcpy(item,q->bytes+q->head*q->size,q->size);q->head=(q->head+1)%q->cap;q->count--;pthread_mutex_unlock(&q->lock);return 1;
}
SemaphoreHandle_t xSemaphoreCreateMutex(void){struct test_mutex *s=calloc(1,sizeof(*s));if(s)pthread_mutex_init(&s->lock,NULL);return s;}
int xSemaphoreTake(SemaphoreHandle_t s,TickType_t t){(void)t;return pthread_mutex_lock(&s->lock)==0;}
int xSemaphoreGive(SemaphoreHandle_t s){return pthread_mutex_unlock(&s->lock)==0;}
struct task_start {void (*fn)(void *);void *arg;};
static void *task_entry(void *arg){struct task_start *s=arg;void (*fn)(void*)=s->fn;void *a=s->arg;free(s);fn(a);return NULL;}
int xTaskCreate(void (*fn)(void *),const char*n,unsigned stack,void*a,unsigned prio,void*h){(void)n;(void)stack;(void)prio;(void)h;pthread_t t;struct task_start*s=malloc(sizeof(*s));if(!s)return 0;s->fn=fn;s->arg=a;if(pthread_create(&t,NULL,task_entry,s)){free(s);return 0;}pthread_detach(t);return 1;}
static atomic_llong clock_offset;
void test_advance_clock(int64_t us){atomic_fetch_add(&clock_offset,us);}
int64_t esp_timer_get_time(void){struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);return (int64_t)ts.tv_sec*1000000+ts.tv_nsec/1000+atomic_load(&clock_offset);}
