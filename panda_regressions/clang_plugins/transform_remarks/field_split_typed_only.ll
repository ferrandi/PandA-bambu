; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; Remarks of StaticFieldSplitPass (-panda-transform-remarks) on what only typed pointers tell apart (LLVM 13 to 16,
; LLVM 16 with -opaque-pointers=0).
; The output IR is the one of the same case without remarks, in field_split/keep_typed_only.ll.

; CASE: remark_byte_walk_typed
; ((unsigned char *)&g)[i], folded into the GEP of g.a[i]: the index may walk into g.b.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-transform-remarks
; EXPECT: @g = internal global %struct.S
; EXPECT-IMPLICIT-NOT: @g.f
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

; CASE: remark_whole_copy_typed
; t = s for struct { int a, b; } with typed pointers: the copy reads and writes the records through casts to i64*.
; PASSES: staticFieldSplit,verify
; ARGS: -panda-transform-remarks
; EXPECT: @s = internal global %struct.pair
; EXPECT-STDERR: static 's' is not split into one object per field: a record in it is read or written as a whole
; EXPECT-STDERR: static 't' is not split into one object per field: a record in it is read or written as a whole
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.pair = type { i32, i32 }

@s = internal global %struct.pair zeroinitializer, align 4
@t = internal global %struct.pair zeroinitializer, align 4

define i32 @f(i32 %x) {
entry:
  %a = load i32, i32* getelementptr inbounds (%struct.pair, %struct.pair* @s, i32 0, i32 0), align 4
  %a1 = add i32 %a, %x
  store i32 %a1, i32* getelementptr inbounds (%struct.pair, %struct.pair* @s, i32 0, i32 0), align 4
  %w = load i64, i64* bitcast (%struct.pair* @s to i64*), align 4
  store i64 %w, i64* bitcast (%struct.pair* @t to i64*), align 4
  %tb = load i32, i32* getelementptr inbounds (%struct.pair, %struct.pair* @t, i32 0, i32 1), align 4
  ret i32 %tb
}
