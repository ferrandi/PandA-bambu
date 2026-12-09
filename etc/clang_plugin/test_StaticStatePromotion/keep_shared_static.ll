; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The static is also accessed by another function, which may run at the same time (a dataflow process): it stays in
; memory. The static only accessed by @f is promoted.
; PASSES: function(staticStatePromotion),verify
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-NOT: x.promoted
; EXPECT: %own.promoted = load i32, ptr @own
@x = internal global i32 0, align 4
@own = internal global i32 0, align 4

define void @f() {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %xv = load i32, ptr @x, align 4
  %x.next = add i32 %xv, 1
  store i32 %x.next, ptr @x, align 4
  %ov = load i32, ptr @own, align 4
  %o.next = add i32 %ov, 3
  store i32 %o.next, ptr @own, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

define i32 @g() {
  %v = load i32, ptr @x, align 4
  ret i32 %v
}
