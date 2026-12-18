; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; StaticFieldSplitPass: the globals it splits into one global per field.

; CASE: split_alignment
; The alignment of an access is only kept as far as the new layout guarantees it: s[i].a is 16-byte aligned in
; [4 x { i64, i64 }] (stride 16), s.a[i] only 8-byte aligned in [4 x i64] (stride 8).
; PASSES: staticFieldSplit,verify
; EXPECT: @s.f0 = internal global [4 x i64] zeroinitializer, align 16
; EXPECT: load i64, ptr %0, align 8
; EXPECT: store i64 %y, ptr %1, align 8
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.P = type { i64, i64 }

@s = internal global [4 x %struct.P] zeroinitializer, align 16

define i64 @f(i32 %i) {
entry:
  %pa = getelementptr inbounds [4 x %struct.P], ptr @s, i32 0, i32 %i, i32 0
  %pb = getelementptr inbounds [4 x %struct.P], ptr @s, i32 0, i32 %i, i32 1
  %x = load i64, ptr %pa, align 16
  %y = add i64 %x, 1
  store i64 %y, ptr %pb, align 8
  ret i64 %x
}

; CASE: split_array_of_buffers
; Two circular buffers in one array that no pragma partitioned (the rows of a line buffer, shifted one after the
; other once the loop over the rows is unrolled). The data of both buffers becomes one global [2 x [8 x i16]], while
; the head indices, accessed with constant indices only, become two scalars that the promotion carries in registers.
; PASSES: staticFieldSplit,function(staticStatePromotion),verify
; EXPECT: @lb.f0 = internal global [2 x [8 x i16]] zeroinitializer, align 4
; EXPECT: @lb.f1.0 = internal global i32 0, align 4
; EXPECT: @lb.f1.1 = internal global i32 0, align 4
; EXPECT: %lb.f1.0.promoted = load i32, ptr @lb.f1.0
; EXPECT: %lb.f1.1.promoted = load i32, ptr @lb.f1.1
; EXPECT: getelementptr inbounds [2 x [8 x i16]], ptr @lb.f0, i32 0, i32 1, i32 %lb.f1.1
; EXPECT-IMPLICIT-NOT: @lb = internal
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.shift = type { [8 x i16], i32 }

@lb = internal global [2 x %struct.shift] zeroinitializer, align 4

declare i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr) #0
declare void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr, i16) #0

define void @f(ptr %in, ptr %out) {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %v = call i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr %in)
  ; row 0
  %pp0 = getelementptr inbounds [2 x %struct.shift], ptr @lb, i32 0, i32 0, i32 1
  %p0 = load i32, ptr %pp0, align 4
  %d0 = getelementptr inbounds [2 x %struct.shift], ptr @lb, i32 0, i32 0, i32 0, i32 %p0
  %o0 = load i16, ptr %d0, align 2
  store i16 %v, ptr %d0, align 2
  %l0 = icmp eq i32 %p0, 7
  %q0 = add i32 %p0, 1
  %n0 = select i1 %l0, i32 0, i32 %q0
  store i32 %n0, ptr %pp0, align 4
  ; row 1, fed by row 0
  %pp1 = getelementptr inbounds [2 x %struct.shift], ptr @lb, i32 0, i32 1, i32 1
  %p1 = load i32, ptr %pp1, align 4
  %d1 = getelementptr inbounds [2 x %struct.shift], ptr @lb, i32 0, i32 1, i32 0, i32 %p1
  %o1 = load i16, ptr %d1, align 2
  store i16 %o0, ptr %d1, align 2
  %l1 = icmp eq i32 %p1, 7
  %q1 = add i32 %p1, 1
  %n1 = select i1 %l1, i32 0, i32 %q1
  store i32 %n1, ptr %pp1, align 4
  %s = add i16 %o0, %o1
  call void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr %out, i16 %s)
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }

; CASE: split_byte_offset_field
; static struct { char buf[8]; char head; int arr[4]; } s[4]; as clang 19 leaves it: s[0].head is reached through the
; byte offset 8 (an i8 GEP), whose source type also matches the first leaf, the char array. The offset is mapped
; through the layout: s[0].head goes to the head field (a scalar, being accessed with constant indices only), never
; to buf[8], which would be the storage of s[1].buf[0].
; PASSES: staticFieldSplit,verify
; EXPECT: @s.f0 = internal global [4 x [8 x i8]] zeroinitializer
; EXPECT: @s.f1.0 = internal global i8 0
; EXPECT: @s.f2 = internal global [4 x [4 x i32]] zeroinitializer
; EXPECT: store i8 3, ptr @s.f1.0
; EXPECT: load i8, ptr @s.f1.0
; EXPECT-IMPLICIT-NOT: i32 0, i32 0, i32 8
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { [8 x i8], i8, [4 x i32] }

@s = internal global [4 x %struct.S] zeroinitializer, align 4

define i8 @f(i32 %i, i32 %j, i32 %k, i8 %v) {
entry:
  store i8 3, ptr getelementptr inbounds (i8, ptr @s, i32 8), align 4
  %b = getelementptr inbounds [4 x %struct.S], ptr @s, i32 0, i32 %i, i32 0, i32 %j
  store i8 %v, ptr %b, align 1
  %a = getelementptr inbounds [4 x %struct.S], ptr @s, i32 0, i32 %k, i32 2, i32 %j
  %x = load i32, ptr %a, align 4
  %x1 = add i32 %x, 1
  store i32 %x1, ptr %a, align 4
  %h = load i8, ptr getelementptr inbounds (i8, ptr @s, i32 8), align 4
  ret i8 %h
}

; CASE: split_byte_offsets
; The same circular buffer as LLVM 19 leaves it: the head index reached through a byte offset (i8 GEP), the data
; through a GEP whose source type is the array of the field. Both are mapped onto the type of the global.
; PASSES: staticFieldSplit,verify
; EXPECT: @lb0.f0 = internal global [8 x i16] zeroinitializer, align 4
; EXPECT: @lb0.f1 = internal global i32 0, align 4
; EXPECT: load i32, ptr @lb0.f1, align 4
; EXPECT: getelementptr inbounds [8 x i16], ptr @lb0.f0, i32 0, i32 %p
; EXPECT-IMPLICIT-NOT: @lb0 = internal
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.shift = type { [8 x i16], i32 }

@lb0 = internal global %struct.shift zeroinitializer, align 4

define i16 @shift(i16 %v) {
entry:
  %pp = getelementptr inbounds i8, ptr @lb0, i32 16
  %p = load i32, ptr %pp, align 4
  %d = getelementptr inbounds [8 x i16], ptr @lb0, i32 0, i32 %p
  %old = load i16, ptr %d, align 2
  store i16 %v, ptr %d, align 2
  %last = icmp eq i32 %p, 7
  %p1 = add i32 %p, 1
  %p.next = select i1 %last, i32 0, i32 %p1
  store i32 %p.next, ptr %pp, align 4
  ret i16 %old
}

; CASE: split_circular_buffer
; A bank of a line buffer after CSROA: a circular buffer { [8 x fx], i32 } (data and head index) wrapped in singleton
; arrays. The head index gets a global of its own, a scalar, and the data a global of its own; the promotion that
; follows carries the head index in a register across the loop, so only the data accesses stay in memory.
; PASSES: staticFieldSplit,function(staticStatePromotion),verify
; EXPECT: @lb0.f0_0_0 = internal global [1 x [1 x [8 x i16]]] zeroinitializer, align 4
; EXPECT: @lb0.f1.0.0 = internal global i32 0, align 4
; EXPECT: %lb0.f1.0.0.promoted = load i32, ptr @lb0.f1.0.0
; EXPECT: getelementptr inbounds [1 x [1 x [8 x i16]]], ptr @lb0.f0_0_0, i32 0, i32 0, i32 0, i32 %lb0.f1.0.0
; EXPECT-IMPLICIT-NOT: @lb0 = internal
; EXPECT-IMPLICIT-NOT: %p = load
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.fx = type { %struct.iv }
%struct.iv = type { i16 }
%struct.shift = type { [8 x %struct.fx], i32 }

@lb0 = internal global [1 x [1 x %struct.shift]] zeroinitializer, align 4

declare i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr) #0
declare void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr, i16) #0

define void @f(ptr %in, ptr %out) {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %v = call i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr %in)
  %p = load i32, ptr getelementptr inbounds ([1 x [1 x %struct.shift]], ptr @lb0, i32 0, i32 0, i32 0, i32 1), align 4
  %d = getelementptr inbounds [1 x [1 x %struct.shift]], ptr @lb0, i32 0, i32 0, i32 0, i32 0, i32 %p, i32 0, i32 0
  %old = load i16, ptr %d, align 2
  store i16 %v, ptr %d, align 2
  %last = icmp eq i32 %p, 7
  %p1 = add i32 %p, 1
  %p.next = select i1 %last, i32 0, i32 %p1
  store i32 %p.next, ptr getelementptr inbounds ([1 x [1 x %struct.shift]], ptr @lb0, i32 0, i32 0, i32 0, i32 1), align 4
  call void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr %out, i16 %old)
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }

; CASE: split_field_by_offset
; The same struct as keep_one_past_end.ll, with s.b reached through its byte offset (16) and an index known to be
; non-negative (a zero-extended value): that can only be s.b[j], so the global is split.
; PASSES: staticFieldSplit,verify
; EXPECT: @s.f1 = internal global [4 x i32] [i32 5, i32 6, i32 7, i32 8]
; EXPECT: @s.f2 = internal global i32 0
; EXPECT: getelementptr inbounds [4 x i32], ptr @s.f1, i32 0, i32 %j
; EXPECT-IMPLICIT-NOT: @s = internal
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { [4 x i32], [4 x i32], i32 }

@s = internal global %struct.S { [4 x i32] [i32 1, i32 2, i32 3, i32 4], [4 x i32] [i32 5, i32 6, i32 7, i32 8], i32 0 }, align 4

define i32 @get(i8 %j8) {
entry:
  %j = zext i8 %j8 to i32
  %pb = getelementptr inbounds i32, ptr getelementptr inbounds (i8, ptr @s, i32 16), i32 %j
  %b = load i32, ptr %pb, align 4
  %n = load i32, ptr getelementptr inbounds (i8, ptr @s, i32 32), align 4
  %r = add i32 %b, %n
  store i32 %r, ptr getelementptr inbounds (i8, ptr @s, i32 32), align 4
  ret i32 %r
}

; CASE: split_records_soa
; Not a line buffer: a static array of records { float x; float v; int id; } whose fields are read and written with
; different indices (s[i].x += s[j].v). Each field gets an array of its own (struct of arrays), with its part of
; the initializer; the field never accessed (id) is dropped.
; PASSES: staticFieldSplit,verify
; EXPECT: @parts.f0 = internal global [2 x float] [float 1.000000e+00, float 2.000000e+00], align 4
; EXPECT: @parts.f1 = internal global [2 x float] [float 5.000000e-01, float 2.500000e-01], align 4
; EXPECT: getelementptr inbounds [2 x float], ptr @parts.f0, i32 0, i32 %i
; EXPECT: getelementptr inbounds [2 x float], ptr @parts.f1, i32 0, i32 %j
; EXPECT-IMPLICIT-NOT: @parts = internal
; EXPECT-IMPLICIT-NOT: parts.f2
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.particle = type { float, float, i32 }

@parts = internal global [2 x %struct.particle] [%struct.particle { float 1.0, float 0.5, i32 7 }, %struct.particle { float 2.0, float 0.25, i32 9 }], align 4

define float @step(i32 %i, i32 %j) {
entry:
  %px = getelementptr inbounds [2 x %struct.particle], ptr @parts, i32 0, i32 %i, i32 0
  %pv = getelementptr inbounds [2 x %struct.particle], ptr @parts, i32 0, i32 %j, i32 1
  %x = load float, ptr %px, align 4
  %v = load float, ptr %pv, align 4
  %x1 = fadd float %x, %v
  store float %x1, ptr %px, align 4
  ret float %x1
}

; CASE: split_records_soa_wrapv
; split_records_soa.ll with the GEPs of variable indices not inbounds, as clang emits them with -fwrapv, which bambu
; passes: the same struct of arrays.
; PASSES: staticFieldSplit,verify
; EXPECT: @parts.f0 = internal global [2 x float] [float 1.000000e+00, float 2.000000e+00], align 4
; EXPECT: @parts.f1 = internal global [2 x float] [float 5.000000e-01, float 2.500000e-01], align 4
; EXPECT: getelementptr [2 x float], ptr @parts.f0, i32 0, i32 %i
; EXPECT: getelementptr [2 x float], ptr @parts.f1, i32 0, i32 %j
; EXPECT-IMPLICIT-NOT: @parts = internal
; EXPECT-IMPLICIT-NOT: parts.f2
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.particle = type { float, float, i32 }

@parts = internal global [2 x %struct.particle] [%struct.particle { float 1.0, float 0.5, i32 7 }, %struct.particle { float 2.0, float 0.25, i32 9 }], align 4

define float @step(i32 %i, i32 %j) {
entry:
  %px = getelementptr [2 x %struct.particle], ptr @parts, i32 0, i32 %i, i32 0
  %pv = getelementptr [2 x %struct.particle], ptr @parts, i32 0, i32 %j, i32 1
  %x = load float, ptr %px, align 4
  %v = load float, ptr %pv, align 4
  %x1 = fadd float %x, %v
  store float %x1, ptr %px, align 4
  ret float %x1
}

; CASE: split_array_of_buffers_wrapv
; split_array_of_buffers.ll with the GEPs of variable indices not inbounds (-fwrapv): the same data array and head
; scalars carried in registers.
; PASSES: staticFieldSplit,function(staticStatePromotion),verify
; EXPECT: @lb.f0 = internal global [2 x [8 x i16]] zeroinitializer, align 4
; EXPECT: @lb.f1.0 = internal global i32 0, align 4
; EXPECT: @lb.f1.1 = internal global i32 0, align 4
; EXPECT: %lb.f1.0.promoted = load i32, ptr @lb.f1.0
; EXPECT: getelementptr [2 x [8 x i16]], ptr @lb.f0, i32 0, i32 1, i32 %lb.f1.1
; EXPECT-IMPLICIT-NOT: @lb = internal
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.shift = type { [8 x i16], i32 }

@lb = internal global [2 x %struct.shift] zeroinitializer, align 4

declare i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr) #0
declare void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr, i16) #0

define void @f(ptr %in, ptr %out) {
entry:
  br label %loop

loop:
  %i = phi i32 [ 0, %entry ], [ %i.next, %loop ]
  %v = call i16 @_ZN10ac_channelIsE20_read_bambu_internalIsEEKT_v(ptr %in)
  ; row 0
  %pp0 = getelementptr [2 x %struct.shift], ptr @lb, i32 0, i32 0, i32 1
  %p0 = load i32, ptr %pp0, align 4
  %d0 = getelementptr [2 x %struct.shift], ptr @lb, i32 0, i32 0, i32 0, i32 %p0
  %o0 = load i16, ptr %d0, align 2
  store i16 %v, ptr %d0, align 2
  %l0 = icmp eq i32 %p0, 7
  %q0 = add i32 %p0, 1
  %n0 = select i1 %l0, i32 0, i32 %q0
  store i32 %n0, ptr %pp0, align 4
  ; row 1, fed by row 0
  %pp1 = getelementptr [2 x %struct.shift], ptr @lb, i32 0, i32 1, i32 1
  %p1 = load i32, ptr %pp1, align 4
  %d1 = getelementptr [2 x %struct.shift], ptr @lb, i32 0, i32 1, i32 0, i32 %p1
  %o1 = load i16, ptr %d1, align 2
  store i16 %o0, ptr %d1, align 2
  %l1 = icmp eq i32 %p1, 7
  %q1 = add i32 %p1, 1
  %n1 = select i1 %l1, i32 0, i32 %q1
  store i32 %n1, ptr %pp1, align 4
  %s = add i16 %o0, %o1
  call void @_ZN10ac_channelIsE21_write_bambu_internalIsEEbT_(ptr %out, i16 %s)
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 64
  br i1 %done, label %exit, label %loop

exit:
  ret void
}

attributes #0 = { nounwind memory(argmem: readwrite) }

; CASE: split_byte_array
; keep_byte_walk_typed with opaque pointers: clang leaves a byte walk over the whole object as a variable i8 offset of
; the global, which is never split, so g.a[i], a GEP of the array of bytes, is an index of g.a and is split.
; PASSES: staticFieldSplit,verify
; EXPECT: @g.f0 = internal global [4 x i8]
; EXPECT: getelementptr [4 x i8], ptr @g.f0, i32 0, i32 %i
; EXPECT-IMPLICIT-NOT: @g = internal
target datalayout = "e-m:e-p:32:32-p270:32:32-p271:32:32-p272:64:64-i128:128-f64:32:64-f80:32-n8:16:32-S128"
target triple = "i386-pc-linux-gnu"

%struct.S = type { [4 x i8], [4 x i8] }

@g = internal global %struct.S { [4 x i8] c"\01\02\03\04", [4 x i8] c"\05\06\07\08" }, align 16

define i32 @readbyte(i32 %i, i32 %x) {
entry:
  %t = trunc i32 %x to i8
  store i8 %t, ptr getelementptr inbounds (%struct.S, ptr @g, i32 0, i32 1, i32 0), align 4
  %p = getelementptr [4 x i8], ptr @g, i32 0, i32 %i
  %v = load i8, ptr %p, align 1
  %r = zext i8 %v to i32
  ret i32 %r
}
