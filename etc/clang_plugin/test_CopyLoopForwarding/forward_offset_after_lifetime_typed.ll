; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; forward_offset_after_lifetime with typed pointers: the temporary takes src + 4 bytes, built where the lifetime
; marker of src stands, through casts. The temporary disappears and the read takes src[1].
; PASSES: function(copyLoopForwarding),verify
; EXPECT: getelementptr i8, i8* %
; EXPECT-NOT: %tmp = alloca
; EXPECT-NOT: llvm.lifetime.start.p0i8(i64 20
declare void @llvm.lifetime.start.p0i8(i64 immarg, i8* nocapture)

define i32 @test(i32 %x) {
entry:
  %src = alloca [5 x i32], align 4
  %tmp = alloca [4 x i32], align 4
  %src.i8 = bitcast [5 x i32]* %src to i8*
  call void @llvm.lifetime.start.p0i8(i64 20, i8* %src.i8)
  %first = getelementptr [5 x i32], [5 x i32]* %src, i64 0, i64 1
  store i32 %x, i32* %first, align 4
  br label %copy

copy:
  %i = phi i64 [ 0, %entry ], [ %next, %copy ]
  %next = add nuw nsw i64 %i, 1
  %sp = getelementptr inbounds [5 x i32], [5 x i32]* %src, i64 0, i64 %next
  %v = load i32, i32* %sp, align 4
  %dp = getelementptr inbounds [4 x i32], [4 x i32]* %tmp, i64 0, i64 %i
  store i32 %v, i32* %dp, align 4
  %done = icmp eq i64 %next, 4
  br i1 %done, label %exit, label %copy

exit:
  %tp = getelementptr inbounds [4 x i32], [4 x i32]* %tmp, i64 0, i64 0
  %r = load i32, i32* %tp, align 4
  ret i32 %r
}
