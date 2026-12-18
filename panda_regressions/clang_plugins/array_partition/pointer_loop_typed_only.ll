; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Typed pointers, as bambu runs LLVM 13 to 16: the exit test of for(p = buf; p != buf + 8; p++) compares the pointer
; with buf[8], which CSROA would map to a ninth bank. It becomes a comparison of their byte offsets.

; CASE: pointer_loop_end_typed
; idx counts elements here: the offset is idx * 4.
; PASSES: customSROA
; EXPECT: mul nsw i32 %idx.next, 4
; EXPECT-IMPLICIT-NOT: icmp eq i32*
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(i8*, i32, i32, i32)

define i32 @top(i32 %x, i32 %y, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  %c = bitcast [8 x i32]* %buf to i8*
  call void @__bambu_csroa_partition__(i8* %c, i32 0, i32 0, i32 1)
  %start = getelementptr inbounds [8 x i32], [8 x i32]* %buf, i32 0, i32 0
  br label %header

header:
  %v = phi i32 [ %x, %entry ], [ %v.next, %body ]
  %p = phi i32* [ %start, %entry ], [ %p.next, %body ]
  %end = getelementptr inbounds [8 x i32], [8 x i32]* %buf, i32 0, i32 8
  %done = icmp eq i32* %p, %end
  br i1 %done, label %exit, label %body

body:
  %v.next = add i32 %v, 1
  store i32 %v, i32* %p, align 4
  %p.next = getelementptr i32, i32* %p, i32 1
  br label %header

exit:
  %b3 = getelementptr inbounds [8 x i32], [8 x i32]* %buf, i32 0, i32 3
  store i32 %y, i32* %b3, align 4
  %m = and i32 %k, 7
  %q = getelementptr [8 x i32], [8 x i32]* %buf, i32 0, i32 %m
  %r = load i32, i32* %q, align 4
  ret i32 %r
}
