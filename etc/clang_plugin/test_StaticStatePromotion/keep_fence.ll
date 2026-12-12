; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; A fence orders the update of the static with the accesses of another thread: the static stays in memory.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %v = load i32, ptr @cnt
; EXPECT: store i32 %n, ptr @cnt
; EXPECT-NOT: cnt.promoted
@cnt = internal global i32 0, align 4

define void @f() nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %v = load i32, ptr @cnt, align 4
  %n = add i32 %v, 1
  store i32 %n, ptr @cnt, align 4
  fence seq_cst
  %i.next = add i32 %i, 1
  %d = icmp eq i32 %i.next, 8
  br i1 %d, label %exit, label %loop

exit:
  ret void
}
