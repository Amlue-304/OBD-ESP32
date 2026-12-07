#pragma once
#include <stdbool.h>
#include <stdint.h>
/* Serialize access in the radio host context (or under the radio mutex). */
typedef struct { unsigned attempts; int64_t due_ms; bool pending; } cx_retry;
static inline void cx_retry_clear(cx_retry *r) { *r=(cx_retry){0}; }
static inline bool cx_retry_schedule(cx_retry *r,int64_t now_ms)
{
    if(r->pending)return true;
    if(r->attempts>=3)return false;
    r->due_ms=now_ms+(1000LL<<r->attempts++);r->pending=true;return true;
}
static inline bool cx_retry_take(cx_retry *r,int64_t now_ms)
{
    if(!r->pending||now_ms<r->due_ms)return false;
    r->pending=false;return true;
}
