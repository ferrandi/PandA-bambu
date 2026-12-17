; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; A partitioned argument whose elements are structs, struct S { int a; int b; } a[8], reached only through constant
; byte offsets (a[1].b is getelementptr i8, ptr %a, i32 12 with LLVM 19). Its accesses load an int, which is not the
; element: the element type comes from the object the caller passes, and it must have the size of an element of the
; parameter (size_in_bytes / elem_count in architecture.xml).

; CASE: byte_offset_argument_struct
; f returns a[1].b - a[0].b + a[3].a: a_1, a_0 and a_3, each at the field the offset falls on.
; PASSES: customSROA
; EXPECT: getelementptr %struct.S, ptr %1, i32 0, i32 1
; EXPECT: getelementptr %struct.S, ptr %0, i32 0, i32 1
; EXPECT: getelementptr %struct.S, ptr %3, i32 0, i32 0
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { i32, i32 }

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define internal i32 @f(ptr %a, i32 %k) noinline {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %b12 = getelementptr inbounds i8, ptr %a, i32 12
  %v1 = load i32, ptr %b12, align 4
  %b4 = getelementptr inbounds i8, ptr %a, i32 4
  %v0 = load i32, ptr %b4, align 4
  %b24 = getelementptr inbounds i8, ptr %a, i32 24
  %v3 = load i32, ptr %b24, align 4
  %d = sub i32 %v1, %v0
  %m = mul i32 %v3, %k
  %r = add i32 %d, %m
  ret i32 %r
}

define i32 @top(i32 %x, i32 %k) {
entry:
  %s = alloca [8 x %struct.S], align 4
  br label %fill

fill:
  %i = phi i32 [ 0, %entry ], [ %i.next, %fill ]
  %ea = getelementptr inbounds [8 x %struct.S], ptr %s, i32 0, i32 %i, i32 0
  %va = add i32 %x, %i
  store i32 %va, ptr %ea, align 4
  %eb = getelementptr inbounds [8 x %struct.S], ptr %s, i32 0, i32 %i, i32 1
  %vb = mul i32 %x, %i
  store i32 %vb, ptr %eb, align 4
  %i.next = add i32 %i, 1
  %filled = icmp eq i32 %i.next, 8
  br i1 %filled, label %call, label %fill

call:
  %r = call i32 @f(ptr %s, i32 %k)
  ret i32 %r
}
