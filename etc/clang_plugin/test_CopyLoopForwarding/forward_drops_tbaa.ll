; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; A byte-wise copy of floats into ints (type punning): once the temporary is replaced by the source, the int load and
; the float store access one object, so their TBAA tags no longer hold and are dropped. With them, DSE and GVN would
; remove the store and fold the load to undef.
; PASSES: function(copyLoopForwarding,loop(loop-deletion),dse,gvn),verify
; EXPECT: store float %x, ptr %fj, align 4
; EXPECT: load i32
; EXPECT-NOT: %t = alloca
; EXPECT-NOT: , !tbaa
; EXPECT-NOT: undef
define i32 @top(float %x, i64 %j, i64 %k) {
entry:
  %f = alloca [4 x float], align 4
  %t = alloca [4 x i32], align 4
  %fj = getelementptr inbounds [4 x float], ptr %f, i64 0, i64 %j
  store float %x, ptr %fj, align 4, !tbaa !3
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %s = getelementptr inbounds i8, ptr %f, i64 %i
  %d = getelementptr inbounds i8, ptr %t, i64 %i
  %v = load i8, ptr %s, align 1, !tbaa !7
  store i8 %v, ptr %d, align 1, !tbaa !7
  %inc = add nuw nsw i64 %i, 1
  %c = icmp ult i64 %inc, 16
  br i1 %c, label %loop, label %exit
exit:
  %tk = getelementptr inbounds [4 x i32], ptr %t, i64 0, i64 %k
  %r = load i32, ptr %tk, align 4, !tbaa !5
  ret i32 %r
}
!0 = !{!"Simple C/C++ TBAA"}
!1 = !{!"omnipotent char", !0, i64 0}
!2 = !{!"float", !1, i64 0}
!3 = !{!2, !2, i64 0}
!4 = !{!"int", !1, i64 0}
!5 = !{!4, !4, i64 0}
!7 = !{!1, !1, i64 0}
