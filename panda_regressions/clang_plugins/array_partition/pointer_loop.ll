; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; CSROA array partitioning on a loop that walks a partitioned array with a pointer, as for(p = buf; p != buf + 8; p++).
; PointerIVToIndex makes the pointer an index from the start; the exit test compares the pointer with the end of the
; array, which no bank holds, so it becomes a comparison of their byte offsets. LLVM 19 steps the pointer in bytes.

; CASE: pointer_loop_end
; for(p = buf; p != buf + 8; p++) *p = v++; the pointer is buf + idx bytes, idx stepping by 4, and the loop ends
; when the offset reaches 32. The stores select their bank from idx / 4.
; PASSES: customSROA
; EXPECT: lshr i32 %p2.idx, 2
; EXPECT: icmp eq i32 %idx.next, 32
; EXPECT-IMPLICIT-NOT: icmp eq ptr
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %y, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  br label %header

header:
  %v = phi i32 [ %x, %entry ], [ %v.next, %body ]
  %p = phi ptr [ %buf, %entry ], [ %p.next, %body ]
  %end = getelementptr inbounds i8, ptr %buf, i32 32
  %done = icmp eq ptr %p, %end
  br i1 %done, label %exit, label %body

body:
  %v.next = add i32 %v, 1
  store i32 %v, ptr %p, align 4
  %p.next = getelementptr i8, ptr %p, i32 4
  br label %header

exit:
  %b3 = getelementptr inbounds i8, ptr %buf, i32 12
  store i32 %y, ptr %b3, align 4
  %m = and i32 %k, 7
  %q = getelementptr [8 x i32], ptr %buf, i32 0, i32 %m
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: pointer_loop_less
; for(p = buf; p < buf + 8; p++) *p = v++; an unsigned comparison of the pointers, a signed one of
; their offsets.
; PASSES: customSROA
; EXPECT: lshr i32 %p2.idx, 2
; EXPECT: icmp slt i32 %idx.next, 32
; EXPECT-IMPLICIT-NOT: icmp ult ptr
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %y, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  br label %header

header:
  %v = phi i32 [ %x, %entry ], [ %v.next, %body ]
  %p = phi ptr [ %buf, %entry ], [ %p.next, %body ]
  %end = getelementptr inbounds i8, ptr %buf, i32 32
  %more = icmp ult ptr %p, %end
  br i1 %more, label %body, label %exit

body:
  %v.next = add i32 %v, 1
  store i32 %v, ptr %p, align 4
  %p.next = getelementptr i8, ptr %p, i32 4
  br label %header

exit:
  %m = and i32 %k, 7
  %q = getelementptr [8 x i32], ptr %buf, i32 0, i32 %m
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: pointer_loop_rotated
; p = buf; do { p++; *p += v++; } while(p != buf + 7); rotated as LLVM leaves such a loop: the loop accesses and
; tests the stepped pointer, which is buf + idx + 4 bytes.
; PASSES: customSROA
; EXPECT: lshr i32 %idx.next, 2
; EXPECT: icmp eq i32 %idx.next, 28
; EXPECT-IMPLICIT-NOT: icmp eq ptr
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %y, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  br label %fill

fill:
  %a = phi i32 [ 0, %entry ], [ %a.next, %fill ]
  %f = getelementptr [8 x i32], ptr %buf, i32 0, i32 %a
  %av = mul i32 %a, %y
  store i32 %av, ptr %f, align 4
  %a.next = add i32 %a, 1
  %filled = icmp eq i32 %a.next, 8
  br i1 %filled, label %pre, label %fill

pre:
  br label %body

body:
  %v = phi i32 [ %x, %pre ], [ %v.next, %body ]
  %p.pn = phi ptr [ %buf, %pre ], [ %p, %body ]
  %p = getelementptr i8, ptr %p.pn, i32 4
  %v.next = add i32 %v, 1
  %old = load i32, ptr %p, align 4
  %new = add i32 %old, %v
  store i32 %new, ptr %p, align 4
  %end = getelementptr inbounds i8, ptr %buf, i32 28
  %done = icmp eq ptr %p, %end
  br i1 %done, label %exit, label %body

exit:
  %m = and i32 %k, 7
  %q = getelementptr [8 x i32], ptr %buf, i32 0, i32 %m
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: pointer_loop_inside
; for(p = buf + 1; p != buf + 7; p++) *p += c; the start is itself a byte offset, on which the pointer is chained:
; GEPChainFold folds the two offsets, then gives the sum its indices: the bank is (4 + idx) / 4, and the loop ends
; when 4 + idx reaches 28.
; PASSES: customSROA
; EXPECT: add i32 4, %p.idx
; EXPECT: add nsw i32 %idx.next, 4
; EXPECT-IMPLICIT-NOT: icmp eq ptr
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %y, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  store i32 %x, ptr %buf, align 4
  %b1 = getelementptr inbounds i8, ptr %buf, i32 4
  %b7 = getelementptr inbounds i8, ptr %buf, i32 28
  br label %body

body:
  %p = phi ptr [ %b1, %entry ], [ %p.next, %body ]
  %old = load i32, ptr %p, align 4
  %new = add i32 %old, %y
  store i32 %new, ptr %p, align 4
  %p.next = getelementptr i8, ptr %p, i32 4
  %done = icmp eq ptr %p.next, %b7
  br i1 %done, label %exit, label %body

exit:
  %m = and i32 %k, 7
  %q = getelementptr [8 x i32], ptr %buf, i32 0, i32 %m
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: pointer_loop_global
; The same on a global: the end is a constant expression. Nothing is left on the whole global.
; PASSES: customSROA
; EXPECT: @g_7 = internal global [1 x i32]
; EXPECT: icmp eq i32 %idx.next, 32
; EXPECT-IMPLICIT-NOT: @g = 
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@g = internal global [8 x i32] zeroinitializer, align 4

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr @g, i32 0, i32 0, i32 1)
  br label %header

header:
  %v = phi i32 [ %x, %entry ], [ %v.next, %body ]
  %p = phi ptr [ @g, %entry ], [ %p.next, %body ]
  %done = icmp eq ptr %p, getelementptr inbounds (i8, ptr @g, i32 32)
  br i1 %done, label %exit, label %body

body:
  %v.next = add i32 %v, 1
  store i32 %v, ptr %p, align 4
  %p.next = getelementptr i8, ptr %p, i32 4
  br label %header

exit:
  store i32 %y, ptr getelementptr inbounds (i8, ptr @g, i32 12), align 4
  %m = and i32 %k, 7
  %q = getelementptr [8 x i32], ptr @g, i32 0, i32 %m
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: pointer_loop_descending
; for(p = buf + 7; p >= buf; p--) *p = v++; the loop ends on buf - 1, whose offset -4 the signed comparison orders
; before buf: an unsigned one would never end the loop (LLVM turns the sge into the slt of the exit).
; PASSES: customSROA
; EXPECT: add nsw i32 %idx.next, 28
; EXPECT: icmp slt i32
; EXPECT-IMPLICIT-NOT: icmp uge
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %y, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  %last = getelementptr inbounds i8, ptr %buf, i32 28
  br label %header

header:
  %v = phi i32 [ %x, %entry ], [ %v.next, %body ]
  %p = phi ptr [ %last, %entry ], [ %p.next, %body ]
  %more = icmp uge ptr %p, %buf
  br i1 %more, label %body, label %exit

body:
  %v.next = add i32 %v, 1
  store i32 %v, ptr %p, align 4
  %p.next = getelementptr i8, ptr %p, i32 -4
  br label %header

exit:
  %m = and i32 %k, 7
  %q = getelementptr [8 x i32], ptr %buf, i32 0, i32 %m
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: pointer_loop_run_time_end
; for(p = buf; p != buf + n; p++) *p = v++; the end is known only at run time, and the test that skips the loop
; (buf + n == buf), outside it, compares the end with the object as LLVM 16 leaves it.
; PASSES: customSROA
; EXPECT: mul nsw i32 %n, 4
; EXPECT-IMPLICIT-NOT: icmp eq ptr
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %k, i32 %c) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  %n = and i32 %c, 7
  %end = getelementptr i32, ptr %buf, i32 %n
  %empty = icmp eq ptr %buf, %end
  br i1 %empty, label %exit, label %pre

pre:
  br label %header

header:
  %v = phi i32 [ %x, %pre ], [ %v.next, %body ]
  %p = phi ptr [ %buf, %pre ], [ %p.next, %body ]
  %done = icmp eq ptr %p, %end
  br i1 %done, label %exit, label %body

body:
  %v.next = add i32 %v, 1
  store i32 %v, ptr %p, align 4
  %p.next = getelementptr i8, ptr %p, i32 4
  br label %header

exit:
  %m = and i32 %k, 7
  %q = getelementptr [8 x i32], ptr %buf, i32 0, i32 %m
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: pointer_loop_two_pointers
; for(p = buf, q = buf + 7; p < q; p++, q--) swap(*p, *q); the two pointers walk the array from its two ends, and
; their comparison becomes one of their two offsets.
; PASSES: customSROA
; EXPECT: add nsw i32 %idx.next, 28
; EXPECT: icmp slt i32 %idx.next5, %
; EXPECT-IMPLICIT-NOT: icmp ult ptr
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(i32 %x, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  call void @__bambu_csroa_partition__(ptr %buf, i32 0, i32 0, i32 1)
  br label %fill

fill:
  %a = phi i32 [ 0, %entry ], [ %a.next, %fill ]
  %f = getelementptr [8 x i32], ptr %buf, i32 0, i32 %a
  %av = add i32 %a, %x
  store i32 %av, ptr %f, align 4
  %a.next = add i32 %a, 1
  %filled = icmp eq i32 %a.next, 8
  br i1 %filled, label %pre, label %fill

pre:
  %last = getelementptr inbounds i8, ptr %buf, i32 28
  br label %header

header:
  %p = phi ptr [ %buf, %pre ], [ %p.next, %body ]
  %q = phi ptr [ %last, %pre ], [ %q.next, %body ]
  %more = icmp ult ptr %p, %q
  br i1 %more, label %body, label %exit

body:
  %vp = load i32, ptr %p, align 4
  %vq = load i32, ptr %q, align 4
  store i32 %vq, ptr %p, align 4
  store i32 %vp, ptr %q, align 4
  %p.next = getelementptr i8, ptr %p, i32 4
  %q.next = getelementptr i8, ptr %q, i32 -4
  br label %header

exit:
  %m = and i32 %k, 7
  %r0 = getelementptr [8 x i32], ptr %buf, i32 0, i32 %m
  %r = load i32, ptr %r0, align 4
  ret i32 %r
}
