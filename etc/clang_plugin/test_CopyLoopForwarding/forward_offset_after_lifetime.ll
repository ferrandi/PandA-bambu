; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The temporary takes src + 4 bytes, built right after the allocas, where the lifetime marker of src stands: the
; pointer is built before the marker is erased. The temporary disappears and the read takes src[1].
; PASSES: function(copyLoopForwarding),verify
; EXPECT: getelementptr i8, ptr %src, i64 4
; EXPECT-NOT: %tmp = alloca
; EXPECT-NOT: llvm.lifetime.start.p0(i64 20
declare void @llvm.lifetime.start.p0(i64 immarg, ptr nocapture)

define i32 @test(i32 %x) {
entry:
  %src = alloca [5 x i32], align 4
  %tmp = alloca [4 x i32], align 4
  call void @llvm.lifetime.start.p0(i64 20, ptr %src)
  %first = getelementptr i32, ptr %src, i64 1
  store i32 %x, ptr %first, align 4
  br label %copy

copy:
  %i = phi i64 [ 0, %entry ], [ %next, %copy ]
  %next = add nuw nsw i64 %i, 1
  %sp = getelementptr inbounds i32, ptr %src, i64 %next
  %v = load i32, ptr %sp, align 4
  %dp = getelementptr inbounds i32, ptr %tmp, i64 %i
  store i32 %v, ptr %dp, align 4
  %done = icmp eq i64 %next, 4
  br i1 %done, label %exit, label %copy

exit:
  %r = load i32, ptr %tmp, align 4
  ret i32 %r
}
