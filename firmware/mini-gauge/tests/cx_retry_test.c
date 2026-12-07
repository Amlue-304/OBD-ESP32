#include "cx_retry.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    cx_retry r={0};
    assert(!cx_retry_take(&r,100000));
    int64_t now=200;
    for(unsigned i=0;i<3;i++){
        assert(cx_retry_schedule(&r,now));
        int64_t due=r.due_ms;
        assert(due>now&&r.attempts==i+1);
        /* Duplicate failure notifications neither consume another attempt nor
         * postpone the due time. A timer must dispatch a retry only once. */
        assert(cx_retry_schedule(&r,now+1)&&r.due_ms==due&&r.attempts==i+1);
        assert(!cx_retry_take(&r,due-1));
        assert(cx_retry_take(&r,due)&&!cx_retry_take(&r,due));
        now=due+15000;
    }
    assert(!cx_retry_schedule(&r,now)&&!cx_retry_take(&r,now+100000));
    cx_retry_clear(&r);assert(cx_retry_schedule(&r,now));
    cx_retry_clear(&r);assert(!cx_retry_take(&r,now+100000));
    assert(r.attempts==0&&!r.pending);
    puts("CX retry: bounded attempts, duplicate events, deadlines and cancellation passed");
}
