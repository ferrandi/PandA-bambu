; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Remarks of CopyLoopForwardingPass (-panda-transform-remarks), from the run that only explains, which bambu adds
; after the inliner: why a copy loop with a local object on one side is still there.

; CASE: remark_kept_copy
; The callee may write the temporary, and the source is read after the copy: neither the forwarding nor the stack
; move applies. The remarks run changes nothing.
; PASSES: function(copyLoopForwardingRemarks),verify
; ARGS: -panda-transform-remarks
; EXPECT: store i16 %copy.v
; EXPECT: call void @use_nocapture(ptr %tmp)
; EXPECT-STDERR: remark: copy-loop-forwarding: in function 'f': the copy of 8 bytes from local 'src' to local 'tmp' stays a loop with a memory on each side
; EXPECT-STDERR: the reads cannot use the source (the destination is used in a way that is not a read: it is passed to 'use_nocapture', which may write it or keep its address)
; EXPECT-STDERR: the source cannot be built in place in the destination (the destination is a local object that may not stay whole - it is passed to a call
%struct.pack = type { [4 x i16] }

declare void @use_nocapture(ptr nocapture)

define i16 @f(i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %src = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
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
  call void @use_nocapture(ptr %tmp)
  %x = load i16, ptr %src, align 2
  %y = load i16, ptr %tmp, align 2
  %z = add i16 %x, %y
  ret i16 %z
}

; CASE: remark_removable_copy_silent
; A copy that the forwarding would remove: no remark (the remarks run itself leaves it).
; PASSES: function(copyLoopForwardingRemarks),verify
; ARGS: -panda-transform-remarks
; EXPECT: store i16 %copy.v
; EXPECT-STDERR-NOT: remark:
%struct.pack = type { [4 x i16] }

declare void @peek(ptr nocapture readonly)

define void @f(i16 %a, i16 %b) {
entry:
  %src = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  %src0 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 0
  store i16 %a, ptr %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 1
  store i16 %b, ptr %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 2
  store i16 %a, ptr %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 3
  store i16 %b, ptr %src3, align 2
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
  call void @peek(ptr %tmp)
  ret void
}

; CASE: remark_copy_between_parameters_silent
; Neither side is a local object: a copy the user wrote, nothing to remark.
; PASSES: function(copyLoopForwardingRemarks),verify
; ARGS: -panda-transform-remarks
; EXPECT-STDERR-NOT: remark:
define void @f(ptr noalias %dst, ptr noalias %src) {
entry:
  br label %copy

copy:
  %copy.i = phi i32 [ 0, %entry ], [ %copy.n, %copy ]
  %copy.sp = getelementptr inbounds i16, ptr %src, i32 %copy.i
  %copy.v = load i16, ptr %copy.sp, align 2
  %copy.dp = getelementptr inbounds i16, ptr %dst, i32 %copy.i
  store i16 %copy.v, ptr %copy.dp, align 2
  %copy.n = add nuw nsw i32 %copy.i, 1
  %copy.e = icmp eq i32 %copy.n, 4
  br i1 %copy.e, label %exit, label %copy

exit:
  ret void
}
