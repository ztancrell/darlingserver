/* Harness for extracted production block/unblock functions. Force a wakeup
 * in the gap after the XNU thread lock is released, before host suspension. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sched.h>
#include <errno.h>
#include <setjmp.h>
#define TRUE 1
#define FALSE 0
#define TH_WAIT 1
#define TH_RUN 4
#define TH_UNINT 8
#define TH_WAIT_REPORT 64
#define THREAD_WAITING -1
#define THREAD_AWAKENED 0
typedef int boolean_t, wait_result_t;
typedef void (*thread_continue_t)(void*,wait_result_t);
typedef pthread_mutex_t libsimple_lock_t;
struct thread { unsigned state; wait_result_t wait_result; thread_continue_t continuation; void *parameter; bool wait_timer_is_set; int wait_timer_active,wait_timer; };
typedef struct thread *thread_t;
typedef struct { struct thread xnu_thread; void *context; libsimple_lock_t wait_suspend_lock; } dtape_thread_t;
static dtape_thread_t target;
static pthread_mutex_t xlock=PTHREAD_MUTEX_INITIALIZER, hostlock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t hostcond=PTHREAD_COND_INITIALIZER;
static atomic_int phase;
static _Thread_local bool waker;
static bool inject,suspended;
static int resumes,lost,suspends;
static void libsimple_lock_lock(libsimple_lock_t *p) {
 if(waker) { int r=pthread_mutex_trylock(p); assert(r==0 || r==EBUSY); atomic_store(&phase,2); if(!r)return; }
 assert(!pthread_mutex_lock(p));
}
static void libsimple_lock_unlock(libsimple_lock_t *p) { assert(!pthread_mutex_unlock(p)); }
static dtape_thread_t *dtape_thread_for_xnu_thread(thread_t t) { assert(t==&target.xnu_thread); return &target; }
static void thread_lock(thread_t t) { (void)t; assert(!pthread_mutex_lock(&xlock)); }
static void thread_unlock(thread_t t) {
 (void)t; assert(!pthread_mutex_unlock(&xlock));
 if(!waker && inject) { inject=false; atomic_store(&phase,1); while(atomic_load(&phase)!=2)sched_yield(); }
}
static bool timer_call_cancel(int *t) { (void)t; return true; }
static dtape_thread_t *current_thread(void) { return &target; }
static void resume(void *p) {
 (void)p; assert(!pthread_mutex_lock(&hostlock)); resumes++;
 if(suspended) { suspended=false; pthread_cond_signal(&hostcond); } else lost++;
 atomic_store(&phase,2); assert(!pthread_mutex_unlock(&hostlock));
}
static void thread_continuation_callback(void *p) { dtape_thread_t *t=p; t->xnu_thread.continuation(t->xnu_thread.parameter,t->xnu_thread.wait_result); assert(!"continuation returned"); }
static void suspend_hook(void *p,void (*cb)(void*),void *ctx,libsimple_lock_t *unlock) {
 (void)p; assert(!pthread_mutex_lock(&hostlock));
 suspended=true;suspends++;
 if(unlock)libsimple_lock_unlock(unlock);
 /* Old code has already lost the forced wakeup: fail instead of hanging. */
 assert(!lost);
 while(suspended)assert(!pthread_cond_wait(&hostcond,&hostlock));
 assert(!pthread_mutex_unlock(&hostlock));
 if(cb)cb(ctx);
}
static struct { dtape_thread_t *(*current_thread)(void); void (*thread_resume)(void*); void (*thread_suspend)(void*,void (*)(void*),void*,libsimple_lock_t*); } hooks={current_thread,resume,suspend_hook},*dtape_hooks=&hooks;
wait_result_t thread_block_parameter(thread_continue_t,void*);
boolean_t thread_unblock(thread_t,wait_result_t);
static void *wake(void *p) {
 (void)p;waker=true;while(atomic_load(&phase)!=1)sched_yield();
 thread_lock(&target.xnu_thread);
 thread_unblock(&target.xnu_thread,THREAD_AWAKENED);thread_unlock(&target.xnu_thread);return NULL;
}
static jmp_buf done;
static void continuation(void *p,wait_result_t r) { assert(p==&target && r==THREAD_AWAKENED);longjmp(done,1); }
int main(void) {
 assert(!pthread_mutex_init(&target.wait_suspend_lock,NULL));
 /* A wake can arrive after assert_wait but before thread_block_parameter.
  * The real unblock function, not this harness, must clear the wait state.
  * The host cannot resume a microthread that has not suspended yet. */
 target.xnu_thread.state=TH_RUN|TH_WAIT|TH_UNINT|TH_WAIT_REPORT;
 target.xnu_thread.wait_result=THREAD_WAITING;
 thread_lock(&target.xnu_thread);
 thread_unblock(&target.xnu_thread,THREAD_AWAKENED);
 thread_unlock(&target.xnu_thread);
 assert(!(target.xnu_thread.state & (TH_WAIT|TH_UNINT|TH_WAIT_REPORT)));
 assert(target.xnu_thread.state & TH_RUN);
 assert(thread_block_parameter(NULL,NULL)==THREAD_AWAKENED);
 assert(suspends==0 && resumes==1 && lost==1);
 resumes=lost=0;
 for(int i=0;i<1000;i++) {
  target.xnu_thread.state=TH_WAIT;target.xnu_thread.wait_result=THREAD_WAITING;
  atomic_store(&phase,0);inject=true;pthread_t t;assert(!pthread_create(&t,NULL,wake,NULL));
  assert(thread_block_parameter(NULL,NULL)==THREAD_AWAKENED);assert(!pthread_join(t,NULL));
 }
 assert(suspends==1000 && resumes==1000 && !lost);
 /* A wakeup already observed before the state check must not suspend. */
 assert(thread_block_parameter(NULL,NULL)==THREAD_AWAKENED);assert(suspends==1000);
 for(int waiting=0;waiting<2;waiting++) {
  pthread_t t;
  target.xnu_thread.state=waiting?TH_WAIT:0;
  if(waiting) { atomic_store(&phase,0);inject=true;assert(!pthread_create(&t,NULL,wake,NULL)); }
  if(!setjmp(done)) { thread_block_parameter(continuation,&target);assert(!"continuation did not run"); }
  if(waiting)assert(!pthread_join(t,NULL));
 }
 assert(suspends==1001 && resumes==1001 && !lost);
 assert(!pthread_mutex_destroy(&target.wait_suspend_lock));
 puts("PASS: actual wake-before-block, 1000 forced wake-before-suspend races, and continuation/already-awakened waits");
}
