; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Typed pointers, as bambu runs LLVM 13 to 16: a byte offset goes through a cast of the object, GEPChainFold leaves
; it as it is, and CSROA partitions the alloca and the global as before.

; CASE: byte_offset_typed
; The chain on the alloca is folded into buf[4 + m], and the byte offset 8 on the global selects g_2.
; PASSES: customSROA
; EXPECT: add i32 4, %m
; EXPECT: store i32 %x, i32* getelementptr inbounds ([1 x i32], [1 x i32]* @g_2, i32 0, i32 0)
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

@g = internal global [8 x i32] zeroinitializer, align 4

declare void @__bambu_csroa_partition__(i8*, i32, i32, i32)

define i32 @top(i32 %x, i32 %k) {
entry:
  %buf = alloca [8 x i32], align 4
  %c = bitcast [8 x i32]* %buf to i8*
  call void @__bambu_csroa_partition__(i8* %c, i32 0, i32 0, i32 1)
  call void @__bambu_csroa_partition__(i8* bitcast ([8 x i32]* @g to i8*), i32 0, i32 0, i32 1)
  %b = getelementptr inbounds i8, i8* %c, i32 8
  %bi = bitcast i8* %b to i32*
  store i32 %x, i32* %bi, align 4
  %e = getelementptr inbounds [8 x i32], [8 x i32]* %buf, i32 0, i32 4
  %m = and i32 %k, 3
  %p = getelementptr inbounds i32, i32* %e, i32 %m
  store i32 %x, i32* %p, align 4
  store i32 %x, i32* bitcast (i8* getelementptr inbounds (i8, i8* bitcast ([8 x i32]* @g to i8*), i32 8) to i32*), align 4
  %n = and i32 %k, 7
  %q = getelementptr [8 x i32], [8 x i32]* %buf, i32 0, i32 %n
  %r = load i32, i32* %q, align 4
  %q2 = getelementptr [8 x i32], [8 x i32]* @g, i32 0, i32 %n
  %r2 = load i32, i32* %q2, align 4
  %t = add i32 %r, %r2
  ret i32 %t
}
