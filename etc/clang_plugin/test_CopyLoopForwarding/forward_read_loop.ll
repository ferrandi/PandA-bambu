; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Each iteration of the outer loop writes the source, copies it and reads the copy in an inner loop that does not
; modify the source: the cycle that writes the source runs the copy again, so the reads use the source.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: load i16, ptr %src
; EXPECT-NOT: %tmp = alloca
%struct.pack = type { [4 x i16] }

define i16 @f(i16 %a) {
entry:
  %src = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  %src0 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 0
  br label %outer

outer:
  %outer.i = phi i32 [ 0, %entry ], [ %outer.n, %latch ]
  %acc = phi i16 [ 0, %entry ], [ %sum, %latch ]
  %v = trunc i32 %outer.i to i16
  store i16 %v, ptr %src0, align 2
  br label %copy

copy:
  %copy.i = phi i32 [ 0, %outer ], [ %copy.n, %copy ]
  %copy.sp = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 %copy.i
  %copy.v = load i16, ptr %copy.sp, align 2
  %copy.dp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %copy.i
  store i16 %copy.v, ptr %copy.dp, align 2
  %copy.n = add nuw nsw i32 %copy.i, 1
  %copy.e = icmp eq i32 %copy.n, 4
  br i1 %copy.e, label %use, label %copy

use:
  %use.i = phi i32 [ 0, %copy ], [ %use.n, %use ]
  %use.s = phi i16 [ %acc, %copy ], [ %s, %use ]
  %x = load i16, ptr %tmp, align 2
  %s = add i16 %use.s, %x
  %use.n = add nuw nsw i32 %use.i, 1
  %use.e = icmp eq i32 %use.n, 2
  br i1 %use.e, label %latch, label %use

latch:
  %sum = phi i16 [ %s, %use ]
  %outer.n = add nuw nsw i32 %outer.i, 1
  %outer.e = icmp eq i32 %outer.n, 8
  br i1 %outer.e, label %exit, label %outer

exit:
  ret i16 %sum
}
