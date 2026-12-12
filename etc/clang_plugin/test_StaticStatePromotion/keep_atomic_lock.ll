; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Only the thread with tid 0 updates the static, under a lock taken with atomics. Promoting it would move the load
; before the loop and the store after it, outside the lock, and the other threads would store back a value they
; never wrote: the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %v = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-NOT: cnt.promoted
@cnt = internal global i32 0, align 4
@lock = global i32 0, align 4

define void @worker(i32 %tid) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %latch ]
  %t0 = icmp eq i32 %tid, 0
  br i1 %t0, label %own, label %latch

own:
  %o = atomicrmw xchg ptr @lock, i32 1 acquire
  %v = load i32, ptr @cnt, align 4
  %n = add i32 %v, 1
  store i32 %n, ptr @cnt, align 4
  store atomic i32 0, ptr @lock release, align 4
  br label %latch

latch:
  %i.next = add i32 %i, 1
  %d = icmp eq i32 %i.next, 8
  br i1 %d, label %exit, label %loop

exit:
  ret void
}
