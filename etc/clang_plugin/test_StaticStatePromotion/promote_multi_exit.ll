; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The loop has two exits: an early one, taken before the static is updated, and the latch. Each exit stores the
; value the static has on its edge: the value at the start of the iteration on the early exit, the updated one on
; the latch exit. The stores of the loop go with its loads, so a store left in the output is one of the exits.
; PASSES: function(staticStatePromotion),verify
; EXPECT: %x.promoted = load i32, ptr @x
; EXPECT: store i32 %x, ptr @x
; EXPECT: store i32 %x.next, ptr @x
; EXPECT-NOT: %xv = load
@x = internal global i32 0, align 4

define i32 @f(i32 %stop) nounwind {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %body ]
  %xv = load i32, ptr @x, align 4
  %quit = icmp eq i32 %i, %stop
  br i1 %quit, label %early, label %body

body:
  %x.next = add i32 %xv, 3
  store i32 %x.next, ptr @x, align 4
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %normal, label %loop

early:
  ret i32 0

normal:
  ret i32 1
}
