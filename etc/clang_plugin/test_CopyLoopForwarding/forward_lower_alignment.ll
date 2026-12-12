; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Forwarding from a source less aligned than the temporary: the reads of the temporary assume its alignment (8),
; the source only guarantees 2, so the forwarded reads are lowered to 2.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: load i64, ptr %src, align 2
; EXPECT: call void @peek(ptr align 2 %src)
; EXPECT-NOT: %tmp = alloca
; EXPECT-NOT: align 8
%struct.pack = type { [4 x i16] }

declare void @peek(ptr nocapture readonly)

define i64 @f(i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %src = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 8
  %src0 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 0
  store i16 %a, ptr %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 1
  store i16 %b, ptr %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 2
  store i16 %c, ptr %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 3
  store i16 %d, ptr %src3, align 2
  br label %copy

copy:
  %copy.i = phi i32 [ 0, %entry ], [ %copy.n, %copy ]
  %copy.sp = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 %copy.i
  %copy.v = load i16, ptr %copy.sp, align 2
  %copy.dp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %copy.i
  store i16 %copy.v, ptr %copy.dp, align 2
  %copy.n = add nuw nsw i32 %copy.i, 1
  %copy.e = icmp eq i32 %copy.n, 4
  br i1 %copy.e, label %exit, label %copy

exit:
  call void @peek(ptr align 8 %tmp)
  %x = load i64, ptr %tmp, align 8
  ret i64 %x
}
