; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; keep_atomic_lock.ll with the lock taken in functions of the module: their atomics only touch their argument, so
; they are memory(argmem: readwrite), as function-attrs infers, but they synchronize with the other threads. They are
; not nosync: the static stays in memory, inside the lock.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %v = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-NOT: cnt.promoted
@cnt = internal global i32 0, align 4

define internal void @lock(ptr %l) noinline nounwind memory(argmem: readwrite) {
entry:
  br label %spin

spin:
  %o = atomicrmw xchg ptr %l, i32 1 acquire
  %b = icmp ne i32 %o, 0
  br i1 %b, label %spin, label %done

done:
  ret void
}

define internal void @unlock(ptr %l) noinline nounwind memory(argmem: readwrite) {
  store atomic i32 0, ptr %l release, align 4
  ret void
}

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
