; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; CopyLoopForwardingPass: the element-wise copy loops it removes, forwarding the source to the reads of the copy.

; CASE: forward_chain
; Chain: src -> t1 -> t2 -> channel write. Both copies disappear and the write takes src.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src)
; EXPECT-NOT: %t1 = alloca
; EXPECT-NOT: %t2 = alloca
%struct.pack = type { [4 x i16] }

declare zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr, ptr)
declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)
declare void @escape(ptr)
declare void @use_nocapture(ptr nocapture)
declare void @peek(ptr nocapture readonly)
declare void @clobber()

define void @f(ptr %ch, i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %src = alloca %struct.pack, align 2
  %t1 = alloca %struct.pack, align 2
  %t2 = alloca %struct.pack, align 2
  %src0 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 0
  store i16 %a, ptr %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 1
  store i16 %b, ptr %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 2
  store i16 %c, ptr %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 3
  store i16 %d, ptr %src3, align 2
  br label %c1

c1:
  %c1.i = phi i32 [ 0, %entry ], [ %c1.n, %c1 ]
  %c1.sp = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 %c1.i
  %c1.v = load i16, ptr %c1.sp, align 2
  %c1.dp = getelementptr inbounds %struct.pack, ptr %t1, i32 0, i32 0, i32 %c1.i
  store i16 %c1.v, ptr %c1.dp, align 2
  %c1.n = add nuw nsw i32 %c1.i, 1
  %c1.e = icmp eq i32 %c1.n, 4
  br i1 %c1.e, label %mid, label %c1

mid:
  br label %c2

c2:
  %c2.i = phi i32 [ 0, %mid ], [ %c2.n, %c2 ]
  %c2.sp = getelementptr inbounds %struct.pack, ptr %t1, i32 0, i32 0, i32 %c2.i
  %c2.v = load i16, ptr %c2.sp, align 2
  %c2.dp = getelementptr inbounds %struct.pack, ptr %t2, i32 0, i32 0, i32 %c2.i
  store i16 %c2.v, ptr %c2.dp, align 2
  %c2.n = add nuw nsw i32 %c2.i, 1
  %c2.e = icmp eq i32 %c2.n, 4
  br i1 %c2.e, label %exit, label %c2

exit:
  %r = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %t2)
  ret void
}

; CASE: forward_channel_write
; Forwarding: the temporary passed by value to the channel write is filled from a local struct by a copy loop:
; the write takes the struct itself, and the copy and the temporary disappear.
; PASSES: function(copyLoopForwarding),verify
; ARGS: -panda-copy-loop-report
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %src)
; EXPECT-NOT: %tmp = alloca
; EXPECT-NOT: store i16 %copy.v
%struct.pack = type { [4 x i16] }

declare zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr, ptr)
declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)
declare void @escape(ptr)
declare void @use_nocapture(ptr nocapture)
declare void @peek(ptr nocapture readonly)
declare void @clobber()

define void @f(ptr %ch, i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %src = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  %src0 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 0
  store i16 %a, ptr %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 1
  store i16 %b, ptr %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 2
  store i16 %c, ptr %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 3
  store i16 %d, ptr %src3, align 2
  call void @llvm.lifetime.start.p0(i64 8, ptr %tmp)
  br label %copy

copy:
  %copy.i = phi i32 [ 0, %entry ], [ %copy.n, %copy ]
  %copy.sp = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 %copy.i
  %copy.v = load i16, ptr %copy.sp, align 2
  %copy.dp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %copy.i
  store i16 %copy.v, ptr %copy.dp, align 2
  %copy.n = add nuw nsw i32 %copy.i, 1
  %copy.e = icmp eq i32 %copy.n, 4
  br i1 %copy.e, label %exit, label %copy

exit:
  %r = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %tmp)
  call void @llvm.lifetime.end.p0(i64 8, ptr %tmp)
  ret void
}

declare void @llvm.lifetime.start.p0(i64, ptr nocapture)
declare void @llvm.lifetime.end.p0(i64, ptr nocapture)

; CASE: forward_drops_tbaa
; A byte-wise copy of floats into ints (type punning): once the temporary is replaced by the source, the int load and
; the float store access one object, so their TBAA tags no longer hold and are dropped. With them, DSE and GVN would
; remove the store and fold the load to undef.
; PASSES: function(copyLoopForwarding,loop(loop-deletion),dse,gvn),verify
; EXPECT: store float %x, ptr %fj, align 4
; EXPECT: load i32
; EXPECT-NOT: %t = alloca
; EXPECT-NOT: , !tbaa
; EXPECT-NOT: undef
define i32 @top(float %x, i64 %j, i64 %k) {
entry:
  %f = alloca [4 x float], align 4
  %t = alloca [4 x i32], align 4
  %fj = getelementptr inbounds [4 x float], ptr %f, i64 0, i64 %j
  store float %x, ptr %fj, align 4, !tbaa !3
  br label %loop
loop:
  %i = phi i64 [ 0, %entry ], [ %inc, %loop ]
  %s = getelementptr inbounds i8, ptr %f, i64 %i
  %d = getelementptr inbounds i8, ptr %t, i64 %i
  %v = load i8, ptr %s, align 1, !tbaa !7
  store i8 %v, ptr %d, align 1, !tbaa !7
  %inc = add nuw nsw i64 %i, 1
  %c = icmp ult i64 %inc, 16
  br i1 %c, label %loop, label %exit
exit:
  %tk = getelementptr inbounds [4 x i32], ptr %t, i64 0, i64 %k
  %r = load i32, ptr %tk, align 4, !tbaa !5
  ret i32 %r
}
!0 = !{!"Simple C/C++ TBAA"}
!1 = !{!"omnipotent char", !0, i64 0}
!2 = !{!"float", !1, i64 0}
!3 = !{!2, !2, i64 0}
!4 = !{!"int", !1, i64 0}
!5 = !{!4, !4, i64 0}
!7 = !{!1, !1, i64 0}

; CASE: forward_lower_alignment
; Forwarding from a source less aligned than the temporary: the reads of the temporary assume its alignment (8),
; the source only guarantees 2, so the forwarded reads are lowered to 2.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: load i64, ptr %src, align 2
; EXPECT: call void @peek(ptr align 2 %src)
; EXPECT-NOT: %tmp = alloca
; EXPECT-NOT: align 8
%struct.pack = type { [4 x i16] }

declare void @peek(ptr nocapture readonly)

define i64 @f(i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %src = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 8
  %src0 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 0
  store i16 %a, ptr %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 1
  store i16 %b, ptr %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 2
  store i16 %c, ptr %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 3
  store i16 %d, ptr %src3, align 2
  br label %copy

copy:
  %copy.i = phi i32 [ 0, %entry ], [ %copy.n, %copy ]
  %copy.sp = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 %copy.i
  %copy.v = load i16, ptr %copy.sp, align 2
  %copy.dp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %copy.i
  store i16 %copy.v, ptr %copy.dp, align 2
  %copy.n = add nuw nsw i32 %copy.i, 1
  %copy.e = icmp eq i32 %copy.n, 4
  br i1 %copy.e, label %exit, label %copy

exit:
  call void @peek(ptr align 8 %tmp)
  %x = load i64, ptr %tmp, align 8
  ret i64 %x
}

; CASE: forward_read_loop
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

; CASE: forward_readonly_call
; Forwarding to a readonly nocapture parameter and to a load.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: call void @peek(ptr %src)
; EXPECT: load i16, ptr %src
; EXPECT-NOT: %tmp = alloca
%struct.pack = type { [4 x i16] }

declare zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr, ptr)
declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)
declare void @escape(ptr)
declare void @use_nocapture(ptr nocapture)
declare void @peek(ptr nocapture readonly)
declare void @clobber()

define i16 @f(i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %src = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  %src0 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 0
  store i16 %a, ptr %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 1
  store i16 %b, ptr %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 2
  store i16 %c, ptr %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 3
  store i16 %d, ptr %src3, align 2
  br label %copy

copy:
  %copy.i = phi i32 [ 0, %entry ], [ %copy.n, %copy ]
  %copy.sp = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 %copy.i
  %copy.v = load i16, ptr %copy.sp, align 2
  %copy.dp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %copy.i
  store i16 %copy.v, ptr %copy.dp, align 2
  %copy.n = add nuw nsw i32 %copy.i, 1
  %copy.e = icmp eq i32 %copy.n, 4
  br i1 %copy.e, label %exit, label %copy

exit:
  call void @peek(ptr %tmp)
  %x = load i16, ptr %tmp, align 2
  ret i16 %x
}
