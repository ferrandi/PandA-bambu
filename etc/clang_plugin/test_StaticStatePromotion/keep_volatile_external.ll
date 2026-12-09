; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; A volatile static and an external global keep their memory accesses.
; PASSES: function(staticStatePromotion),verify
; EXPECT: store volatile i32 %x.next, ptr @x
; EXPECT: store i32 %e.next, ptr @e
; EXPECT-NOT: .promoted
@x = internal global i32 0, align 4
@e = global i32 0, align 4

define void @f() {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %xv = load volatile i32, ptr @x, align 4
  %x.next = add i32 %xv, 1
  store volatile i32 %x.next, ptr @x, align 4
  %ev = load i32, ptr @e, align 4
  %e.next = add i32 %ev, 1
  store i32 %e.next, ptr @e, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}
