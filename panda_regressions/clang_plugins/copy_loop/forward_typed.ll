; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; CopyLoopForwardingPass: the copies it removes (forwarding), with typed pointers.

; CASE: forward_chain_typed
; forward_chain with typed pointers: src -> t1 -> t2 -> channel write, the temporaries passed through casts as clang
; emits them. Both copies disappear and the write takes src.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(%class.ac_channel* %ch, %struct.pack* %src)
; EXPECT-IMPLICIT-NOT: %t1 = alloca
; EXPECT-IMPLICIT-NOT: %t2 = alloca
%struct.pack = type { [4 x i16] }
%class.ac_channel = type { i32 }

declare zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(%class.ac_channel*, %struct.pack*)
declare void @llvm.lifetime.start.p0i8(i64 immarg, i8* nocapture)
declare void @llvm.lifetime.end.p0i8(i64 immarg, i8* nocapture)

define void @f(%class.ac_channel* %ch, i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %src = alloca %struct.pack, align 2
  %t1 = alloca %struct.pack, align 2
  %t2 = alloca %struct.pack, align 2
  %t1.i8 = bitcast %struct.pack* %t1 to i8*
  call void @llvm.lifetime.start.p0i8(i64 8, i8* %t1.i8)
  %t2.i8 = bitcast %struct.pack* %t2 to i8*
  call void @llvm.lifetime.start.p0i8(i64 8, i8* %t2.i8)
  %src0 = getelementptr inbounds %struct.pack, %struct.pack* %src, i32 0, i32 0, i32 0
  store i16 %a, i16* %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, %struct.pack* %src, i32 0, i32 0, i32 1
  store i16 %b, i16* %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, %struct.pack* %src, i32 0, i32 0, i32 2
  store i16 %c, i16* %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, %struct.pack* %src, i32 0, i32 0, i32 3
  store i16 %d, i16* %src3, align 2
  br label %c1

c1:
  %c1.i = phi i32 [ 0, %entry ], [ %c1.n, %c1 ]
  %c1.sp = getelementptr inbounds %struct.pack, %struct.pack* %src, i32 0, i32 0, i32 %c1.i
  %c1.v = load i16, i16* %c1.sp, align 2
  %c1.dp = getelementptr inbounds %struct.pack, %struct.pack* %t1, i32 0, i32 0, i32 %c1.i
  store i16 %c1.v, i16* %c1.dp, align 2
  %c1.n = add nuw nsw i32 %c1.i, 1
  %c1.e = icmp eq i32 %c1.n, 4
  br i1 %c1.e, label %mid, label %c1

mid:
  br label %c2

c2:
  %c2.i = phi i32 [ 0, %mid ], [ %c2.n, %c2 ]
  %c2.sp = getelementptr inbounds %struct.pack, %struct.pack* %t1, i32 0, i32 0, i32 %c2.i
  %c2.v = load i16, i16* %c2.sp, align 2
  %c2.dp = getelementptr inbounds %struct.pack, %struct.pack* %t2, i32 0, i32 0, i32 %c2.i
  store i16 %c2.v, i16* %c2.dp, align 2
  %c2.n = add nuw nsw i32 %c2.i, 1
  %c2.e = icmp eq i32 %c2.n, 4
  br i1 %c2.e, label %exit, label %c2

exit:
  %r = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(%class.ac_channel* %ch, %struct.pack* %t2)
  call void @llvm.lifetime.end.p0i8(i64 8, i8* %t2.i8)
  call void @llvm.lifetime.end.p0i8(i64 8, i8* %t1.i8)
  ret void
}

; CASE: forward_offset_after_lifetime_typed
; forward_offset_after_lifetime with typed pointers: the temporary takes src + 4 bytes, built where the lifetime
; marker of src stands, through casts. The temporary disappears and the read takes src[1].
; PASSES: function(copyLoopForwarding),verify
; EXPECT: getelementptr i8, i8* %
; EXPECT-IMPLICIT-NOT: %tmp = alloca
; EXPECT-IMPLICIT-NOT: llvm.lifetime.start.p0i8(i64 20
declare void @llvm.lifetime.start.p0i8(i64 immarg, i8* nocapture)

define i32 @test(i32 %x) {
entry:
  %src = alloca [5 x i32], align 4
  %tmp = alloca [4 x i32], align 4
  %src.i8 = bitcast [5 x i32]* %src to i8*
  call void @llvm.lifetime.start.p0i8(i64 20, i8* %src.i8)
  %first = getelementptr [5 x i32], [5 x i32]* %src, i64 0, i64 1
  store i32 %x, i32* %first, align 4
  br label %copy

copy:
  %i = phi i64 [ 0, %entry ], [ %next, %copy ]
  %next = add nuw nsw i64 %i, 1
  %sp = getelementptr inbounds [5 x i32], [5 x i32]* %src, i64 0, i64 %next
  %v = load i32, i32* %sp, align 4
  %dp = getelementptr inbounds [4 x i32], [4 x i32]* %tmp, i64 0, i64 %i
  store i32 %v, i32* %dp, align 4
  %done = icmp eq i64 %next, 4
  br i1 %done, label %exit, label %copy

exit:
  %tp = getelementptr inbounds [4 x i32], [4 x i32]* %tmp, i64 0, i64 0
  %r = load i32, i32* %tp, align 4
  ret i32 %r
}
