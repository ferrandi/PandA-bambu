; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The loop calls a function of the module that only accesses its argument and is known not to synchronize with
; another thread (nosync): the static is carried in registers across the loop.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %x.promoted = load i32, ptr @x
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-NOT: %xv = load
@x = internal global i32 0, align 4

define internal void @bump(ptr %p) noinline nounwind nosync memory(argmem: readwrite) {
  %v = load i32, ptr %p, align 4
  %w = add i32 %v, 1
  store i32 %w, ptr %p, align 4
  ret void
}

define void @f(ptr %c) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  call void @bump(ptr %c)
  %xv = load i32, ptr @x, align 4
  %x.next = add i32 %xv, 1
  store i32 %x.next, ptr @x, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}
