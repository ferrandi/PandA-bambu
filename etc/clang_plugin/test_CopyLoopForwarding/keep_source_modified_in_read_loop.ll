; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The copy is read in a loop that modifies the source and runs the read again without running the copy: the second
; read must see the copied value (3), not the new one (9). The copy stays.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: store i16 %copy.v
; EXPECT: load i16, ptr %tmp
%struct.pack = type { [4 x i16] }

define i16 @f() {
entry:
  %src = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  %src0 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 0
  store i16 3, ptr %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 1
  store i16 3, ptr %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 2
  store i16 3, ptr %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 3
  store i16 3, ptr %src3, align 2
  br label %copy

copy:
  %copy.i = phi i32 [ 0, %entry ], [ %copy.n, %copy ]
  %copy.sp = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 %copy.i
  %copy.v = load i16, ptr %copy.sp, align 2
  %copy.dp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %copy.i
  store i16 %copy.v, ptr %copy.dp, align 2
  %copy.n = add nuw nsw i32 %copy.i, 1
  %copy.e = icmp eq i32 %copy.n, 4
  br i1 %copy.e, label %use, label %copy

use:
  %use.i = phi i32 [ 0, %copy ], [ %use.n, %use ]
  %use.x = phi i16 [ 0, %copy ], [ %x, %use ]
  %x = load i16, ptr %tmp, align 2
  store i16 9, ptr %src0, align 2
  %use.n = add nuw nsw i32 %use.i, 1
  %use.e = icmp eq i32 %use.n, 2
  br i1 %use.e, label %exit, label %use

exit:
  ret i16 %x
}
