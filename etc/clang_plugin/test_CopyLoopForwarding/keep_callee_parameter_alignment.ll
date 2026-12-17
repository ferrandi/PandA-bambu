; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The source (offset 2 in an object aligned to 8) only guarantees 2, while the callee declares its parameter aligned
; to 8: lowering the alignment of the call would not change what the callee assumes. The copy stays.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: store i16 %copy.v
; EXPECT: call void @peek(ptr align 8 %tmp)
%struct.pack = type { [4 x i16] }

declare void @peek(ptr nocapture readonly align 8)

define i64 @f(i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %obj = alloca [5 x i16], align 8
  %src = getelementptr inbounds i8, ptr %obj, i64 2
  %src0 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 0
  store i16 %a, ptr %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 1
  store i16 %b, ptr %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 2
  store i16 %c, ptr %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 3
  store i16 %d, ptr %src3, align 2
  %tmp = alloca %struct.pack, align 8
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
