; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; A load on a branch of the loop claims a larger alignment than the static has. The load before the loop and the
; store on its exit always run: they take the alignment of the static (4), not the one of that load (16).
; PASSES: function(staticStatePromotion),verify
; EXPECT: %g.promoted = load i32, ptr @g, align 4
; EXPECT: store i32 %n, ptr @g, align 4
; EXPECT-NOT: align 16
@g = internal global i32 0, align 4

define i32 @f(i1 %c) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %latch ]
  %s = phi i32 [ 0, %entry ], [ %s.next, %latch ]
  br i1 %c, label %rare, label %latch

rare:
  %r = load i32, ptr @g, align 16
  br label %latch

latch:
  %t = phi i32 [ %r, %rare ], [ 0, %loop ]
  %s.next = add i32 %s, %t
  %n = add i32 %i, 1
  store i32 %n, ptr @g, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret i32 %s.next
}
