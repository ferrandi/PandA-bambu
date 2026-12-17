; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; CopyLoopForwardingPass: the copy loops it must leave as they are, with typed pointers.

; CASE: keep_callee_parameter_alignment_typed
; keep_callee_parameter_alignment with typed pointers: the source (offset 2 in an object aligned to 8) only guarantees
; 2, while the callee declares its parameter aligned to 8. The copy stays.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: store i16 %copy.v
; EXPECT: call void @peek(%struct.pack* align 8 %tmp)
%struct.pack = type { [4 x i16] }

declare void @peek(%struct.pack* nocapture readonly align 8)

define i64 @f(i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %obj = alloca [5 x i16], align 8
  %obj.i8 = bitcast [5 x i16]* %obj to i8*
  %src.i8 = getelementptr inbounds i8, i8* %obj.i8, i64 2
  %src = bitcast i8* %src.i8 to %struct.pack*
  %src0 = getelementptr inbounds %struct.pack, %struct.pack* %src, i32 0, i32 0, i32 0
  store i16 %a, i16* %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, %struct.pack* %src, i32 0, i32 0, i32 1
  store i16 %b, i16* %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, %struct.pack* %src, i32 0, i32 0, i32 2
  store i16 %c, i16* %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, %struct.pack* %src, i32 0, i32 0, i32 3
  store i16 %d, i16* %src3, align 2
  %tmp = alloca %struct.pack, align 8
  br label %copy

copy:
  %copy.i = phi i32 [ 0, %entry ], [ %copy.n, %copy ]
  %copy.sp = getelementptr inbounds %struct.pack, %struct.pack* %src, i32 0, i32 0, i32 %copy.i
  %copy.v = load i16, i16* %copy.sp, align 2
  %copy.dp = getelementptr inbounds %struct.pack, %struct.pack* %tmp, i32 0, i32 0, i32 %copy.i
  store i16 %copy.v, i16* %copy.dp, align 2
  %copy.n = add nuw nsw i32 %copy.i, 1
  %copy.e = icmp eq i32 %copy.n, 4
  br i1 %copy.e, label %exit, label %copy

exit:
  call void @peek(%struct.pack* align 8 %tmp)
  %tmp.i64 = bitcast %struct.pack* %tmp to i64*
  %x = load i64, i64* %tmp.i64, align 8
  ret i64 %x
}
