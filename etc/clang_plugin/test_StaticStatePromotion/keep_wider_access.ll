; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The static takes 2 bytes and is accessed as i32: the load moved before the loop would read past the object, so it
; stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %xv = load i32, ptr @x
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-NOT: x.promoted
@x = internal global i16 0, align 4

define void @f() nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %xv = load i32, ptr @x, align 4
  %x.next = add i32 %xv, 1
  store i32 %x.next, ptr @x, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}
