; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; A loop that leaves from its header: the header runs 5 times, the copy 4. Counted from the trip count, the copy would
; cover the 5 elements of the source and the stack move would put them in the 4 of the destination. The copy stays.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: store i32 %v, ptr %dp
; EXPECT: store i32 %x, ptr %s4
define i32 @top(i32 %x) {
entry:
  %s = alloca [5 x i32], align 4
  %d = alloca [4 x i32], align 4
  %s4 = getelementptr inbounds [5 x i32], ptr %s, i64 0, i64 4
  store i32 %x, ptr %s4, align 4
  store i32 %x, ptr %s, align 4
  br label %header
header:
  %i = phi i64 [ 0, %entry ], [ %inc, %body ]
  %c = icmp ult i64 %i, 4
  br i1 %c, label %body, label %exit
body:
  %sp = getelementptr inbounds [5 x i32], ptr %s, i64 0, i64 %i
  %dp = getelementptr inbounds [4 x i32], ptr %d, i64 0, i64 %i
  %v = load i32, ptr %sp, align 4
  store i32 %v, ptr %dp, align 4
  %inc = add nuw nsw i64 %i, 1
  br label %header
exit:
  %r = load i32, ptr %d, align 4
  ret i32 %r
}
