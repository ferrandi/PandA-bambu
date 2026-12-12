; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; keep_lock_call.ll with the lock defined in another compilation unit: the declarations only touch their argument
; (memory(argmem: readwrite)) and do not unwind, but they are not nosync. The static stays in memory, inside the lock.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %v = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-NOT: cnt.promoted
@cnt = internal global i32 0, align 4

declare void @lock(ptr) nounwind memory(argmem: readwrite)
declare void @unlock(ptr) nounwind memory(argmem: readwrite)

define void @worker(i32 %tid, ptr %lk) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %latch ]
  %t0 = icmp eq i32 %tid, 0
  br i1 %t0, label %own, label %latch

own:
  call void @lock(ptr %lk)
  %v = load i32, ptr @cnt, align 4
  %n = add i32 %v, 1
  store i32 %n, ptr @cnt, align 4
  call void @unlock(ptr %lk)
  br label %latch

latch:
  %i.next = add i32 %i, 1
  %d = icmp eq i32 %i.next, 8
  br i1 %d, label %exit, label %loop

exit:
  ret void
}
