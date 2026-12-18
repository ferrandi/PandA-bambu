; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; CSROA array partitioning of int a[8], an argument that LLVM 19 hands over as a pointer with byte offsets from it
; (getelementptr i8, ptr %a, i32 4 for a[1]). CSROA reads a GEP on an argument as elements of the GEP's own type, so
; it took the offset 4 for a[4]: GEPChainFold gives it back as a GEP of the element type the accesses use.

; CASE: byte_offset_argument
; a[1] = y and a[2] = x select a_1 and a_2, not a_4 and none.
; PASSES: customSROA,instcombine
; EXPECT: "bambu.orig_name"="a_1" %1
; EXPECT: "bambu.orig_name"="a_2" %2
; EXPECT: store i32 %9, ptr %1
; EXPECT: store i32 %8, ptr %2
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %b4 = getelementptr inbounds i8, ptr %a, i32 4
  store i32 %y, ptr %b4, align 4
  %b8 = getelementptr inbounds i8, ptr %a, i32 8
  store i32 %x, ptr %b8, align 4
  ret void
}

; CASE: byte_offset_argument_chain
; int* p = &a[4]; p[k & 3] = x: the GEP of the elements chained on the byte offset is folded into a + 4 + (k & 3),
; which selects one of the banks 4 to 7.
; PASSES: customSROA
; EXPECT: = add i32 4, %
; EXPECT: i32 7, label
; EXPECT-IMPLICIT-NOT: i32 3, label
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %b16 = getelementptr inbounds i8, ptr %a, i32 16
  %m = and i32 %k, 3
  %p = getelementptr inbounds i32, ptr %b16, i32 %m
  store i32 %x, ptr %p, align 4
  ret void
}

; CASE: byte_offset_argument_inside_element
; A byte offset inside an element: no bank to select, reported instead of the bank of the element it would count as.
; PASSES: customSROA
; EXPECT-ERROR: GEP does not address an element of a partitioned argument
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %t = trunc i32 %y to i16
  %b6 = getelementptr inbounds i8, ptr %a, i32 6
  store i16 %t, ptr %b6, align 2
  %n = and i32 %k, 7
  %q = getelementptr i32, ptr %a, i32 %n
  %r = load i32, ptr %q, align 4
  ret i32 %r
}

; CASE: byte_offset_argument_unknown_element
; Only byte offsets, accessed with two different types: the element type is not known, and the offsets cannot be
; read as elements of bytes. Reported.
; PASSES: customSROA
; EXPECT-ERROR: GEP does not address an element of a partitioned argument
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %t = trunc i32 %y to i16
  %b6 = getelementptr inbounds i8, ptr %a, i32 6
  store i16 %t, ptr %b6, align 2
  %b8 = getelementptr inbounds i8, ptr %a, i32 8
  store i32 %x, ptr %b8, align 4
  ret void
}

; CASE: byte_offset_argument_pointer_loop
; for(o = 0; o < 2; o++) { *(a++) = x; *(a++) = y; *(a++) = x; *(a++) = y; } with the inner loop unrolled: the pointer
; becomes a + idx bytes, stepping by 16, and the stores go through a + idx + 4, + 8 and + 12, chained on it. Each
; store selects its bank from its own offset: a_0 or a_4 for the first, ..., a_3 or a_7 for the last.
; PASSES: customSROA
; EXPECT: i32 4, label
; EXPECT: i32 5, label
; EXPECT: i32 6, label
; EXPECT: i32 7, label
; EXPECT-IMPLICIT-NOT: getelementptr i8
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  br label %body

body:
  %o = phi i32 [ 0, %entry ], [ %o.next, %body ]
  %p = phi ptr [ %a, %entry ], [ %p.next, %body ]
  %p4 = getelementptr i8, ptr %p, i32 4
  store i32 %x, ptr %p, align 4
  %p8 = getelementptr i8, ptr %p, i32 8
  store i32 %y, ptr %p4, align 4
  %p12 = getelementptr i8, ptr %p, i32 12
  store i32 %x, ptr %p8, align 4
  %p.next = getelementptr i8, ptr %p, i32 16
  store i32 %y, ptr %p12, align 4
  %o.next = add i32 %o, 1
  %done = icmp eq i32 %o.next, 2
  br i1 %done, label %exit, label %body

exit:
  ret void
}

; CASE: byte_offset_argument_by_reference
; int (&a)[8]: the GEP on the argument has the type of the whole array, and its leading zero is dropped.
; PASSES: customSROA
; EXPECT: i32 7, label
; EXPECT-IMPLICIT-NOT: getelementptr inbounds [8 x i32]
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %m = and i32 %k, 7
  %q = getelementptr inbounds [8 x i32], ptr %a, i32 0, i32 %m
  store i32 %x, ptr %q, align 4
  ret void
}

; CASE: byte_offset_argument_wide_store
; The only access is an 8-byte store at byte offset 8, which covers a[2] and a[3]. Its type, i64, is not an element:
; the parameter has 32 bytes for 8 elements. Taking it for one would write both words into a_1: the access, wider
; than an element, is reported. byte_offset_argument checks that a[2] alone selects a_2.
; PASSES: customSROA
; EXPECT-ERROR: an access of 8 bytes at byte 8 of parameter 'a' reaches more than one of its banks
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %b8 = getelementptr inbounds i8, ptr %a, i32 8
  store i64 123456789012, ptr %b8, align 4
  ret void
}

; CASE: byte_offset_argument_phi
; p = k ? &a[1] : &a[4]; *p = 7: the byte offsets reach the store through a phi, which tells their element type as a
; store on them does. Each becomes a GEP of a_1 and a_4 in its own block, not a GEP of the banks 4 and 16 that are not
; there.
; PASSES: customSROA
; EXPECT-BLOCK: one getelementptr i32, ptr %1,
; EXPECT-BLOCK: two getelementptr i32, ptr %4,
; EXPECT: store i32 7, ptr
; EXPECT-IMPLICIT-NOT: getelementptr i8
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)
declare void @g(i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %t = icmp ne i32 %k, 0
  br i1 %t, label %one, label %two
one:
  %b4 = getelementptr inbounds i8, ptr %a, i32 4
  call void @g(i32 1)
  br label %join
two:
  %b16 = getelementptr inbounds i8, ptr %a, i32 16
  call void @g(i32 2)
  br label %join
join:
  %p = phi ptr [ %b4, %one ], [ %b16, %two ]
  store i32 7, ptr %p, align 4
  ret void
}

; CASE: byte_offset_argument_phi_unknown_element
; The same phi, stored to as an int and loaded from as a short: the element type is not known, and the offsets cannot
; be read as elements of bytes. Reported, as when the accesses are on the GEPs themselves.
; PASSES: customSROA
; EXPECT-ERROR: GEP does not address an element of a partitioned argument
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)
declare void @g(i32)

define i16 @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %t = icmp ne i32 %k, 0
  br i1 %t, label %one, label %two
one:
  %b4 = getelementptr inbounds i8, ptr %a, i32 4
  call void @g(i32 1)
  br label %join
two:
  %b16 = getelementptr inbounds i8, ptr %a, i32 16
  call void @g(i32 2)
  br label %join
join:
  %p = phi ptr [ %b4, %one ], [ %b16, %two ]
  %v = load i16, ptr %p, align 2
  store i32 7, ptr %p, align 4
  ret i16 %v
}

; CASE: byte_offset_argument_out_of_bounds
; a[9] on int a[8]: no bank holds it. Reported, not a crash in the lookup of bank 9: by CSROA, or by GEPChainFold when
; LLVM 19 has made it the byte offset 36.
; PASSES: customSROA
; EXPECT-ERROR: a constant index of an access to a partitioned object is out of its bounds
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define void @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %b1 = getelementptr inbounds i32, ptr %a, i32 1
  store i32 %y, ptr %b1, align 4
  %b9 = getelementptr inbounds i32, ptr %a, i32 9
  store i32 %x, ptr %b9, align 4
  ret void
}

; CASE: byte_offset_argument_byte_of_element
; ((char*)a)[4], the low byte of a[1], is the only access: the element type is not known from it, but architecture.xml
; gives 4-byte elements, so the byte offset 4 is not a[4]. Reported, instead of reading a_4.
; PASSES: customSROA
; EXPECT-ERROR: GEP does not address an element of a partitioned argument
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i8 @top(ptr %a, i32 %x, i32 %y, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %b4 = getelementptr inbounds i8, ptr %a, i32 4
  %v = load i8, ptr %b4, align 1
  ret i8 %v
}
