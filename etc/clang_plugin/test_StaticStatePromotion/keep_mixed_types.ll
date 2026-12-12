; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The static is read as i16 and written as i32: the accesses do not agree on its value, so it stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %h = load i16, ptr @s
; EXPECT: store i32 %w, ptr @s
; EXPECT-NOT: s.promoted
@s = internal global i32 0, align 4

define void @f() nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %h = load i16, ptr @s, align 4
  %e = zext i16 %h to i32
  %w = add i32 %e, 1
  store i32 %w, ptr @s, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}
