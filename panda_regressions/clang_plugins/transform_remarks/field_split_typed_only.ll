; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Remarks of StaticFieldSplitPass (-panda-transform-remarks) on what only typed pointers tell apart (LLVM 13 to 16,
; LLVM 16 with -opaque-pointers=0).
; The output IR is the one of the same case without remarks, in field_split/keep_typed_only.ll.

; CASE: remark_byte_walk_typed
; ((unsigned char *)&g)[i], folded into the GEP of g.a[i]: the index may walk into g.b.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-transform-remarks
; EXPECT: @g = internal global %struct.S
; EXPECT-NOT: @g.f
; EXPECT-STDERR: remark: static-field-split: in function 'readbyte': static 'g' is not split into one object per field: a variable index walks an array of bytes that is not the whole object
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { [4 x i8], [4 x i8] }

@g = internal global %struct.S { [4 x i8] c"\01\02\03\04", [4 x i8] c"\05\06\07\08" }, align 16

define i32 @readbyte(i32 %i, i32 %x) {
entry:
  %t = trunc i32 %x to i8
  store i8 %t, i8* getelementptr inbounds (%struct.S, %struct.S* @g, i32 0, i32 1, i32 0), align 4
  %p = getelementptr %struct.S, %struct.S* @g, i32 0, i32 0, i32 %i
  %v = load i8, i8* %p, align 1
  %r = zext i8 %v to i32
  ret i32 %r
}
