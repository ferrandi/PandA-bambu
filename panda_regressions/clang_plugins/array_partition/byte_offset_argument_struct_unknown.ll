; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; The struct S { int a; int b; } a[8] argument of byte_offset_argument_struct.ll, on the top function: no caller
; tells its element type, and the int its accesses load is not an element of the parameter (64 bytes for 8
; elements). Taking it for one would read a[1].b from bank 3: the GEP is reported instead.

; CASE: byte_offset_argument_struct_unknown
; PASSES: customSROA
; EXPECT-ERROR: GEP does not address an element of a partitioned argument
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

define i32 @top(ptr %a, i32 %k) {
entry:
  call void @__bambu_csroa_partition__(ptr %a, i32 0, i32 0, i32 1)
  %b12 = getelementptr inbounds i8, ptr %a, i32 12
  %v1 = load i32, ptr %b12, align 4
  %b4 = getelementptr inbounds i8, ptr %a, i32 4
  %v0 = load i32, ptr %b4, align 4
  %r = add i32 %v0, %v1
  ret i32 %r
}
