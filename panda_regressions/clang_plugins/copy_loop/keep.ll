; Author: Fabrizio Ferrandi <fabrizio.ferrandi@polimi.it>
; CopyLoopForwardingPass: the copy loops it must leave as they are.

; CASE: keep_callee_may_write
; The callee may write the temporary (nocapture but not readonly): the copy stays, and the source is used after.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: store i16 %copy.v
; EXPECT: call void @use_nocapture(ptr %tmp)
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
  call void @use_nocapture(ptr %tmp)
  %x = load i16, ptr %src, align 2
  %y = load i16, ptr %tmp, align 2
  %z = add i16 %x, %y
  ret i16 %z
}

; CASE: keep_callee_parameter_alignment
; The source (offset 2 in an object aligned to 8) only guarantees 2, while the callee declares its parameter aligned
; to 8: lowering the alignment of the call would not change what the callee assumes. The copy stays.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: store i16 %copy.v
; EXPECT: call void @peek(ptr align 8 %tmp)
%struct.pack = type { [4 x i16] }

declare void @peek(ptr nocapture readonly align 8)

define i64 @f(i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %obj = alloca [5 x i16], align 8
  %src = getelementptr inbounds i8, ptr %obj, i64 2
  %src0 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 0
  store i16 %a, ptr %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 1
  store i16 %b, ptr %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 2
  store i16 %c, ptr %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 3
  store i16 %d, ptr %src3, align 2
  %tmp = alloca %struct.pack, align 8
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

; CASE: keep_channel_lookalike
; No stack move: the temporary is written by a function whose name contains _read_bambu_internal but that is not
; the read of ac_channel (another class). It may capture the temporary, so the temporary and the copy stay.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: %tmp = alloca
; EXPECT: call void @_ZN7wrapperI4packE20_read_bambu_internalIS0_EEKT_v(ptr sret(%struct.pack) %tmp, ptr %ch)
%struct.pack = type { [4 x i16] }

declare void @_ZN7wrapperI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)

define i16 @f(ptr %ch, i1 %c) {
entry:
  %x = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  br i1 %c, label %read, label %join

read:
  call void @_ZN7wrapperI4packE20_read_bambu_internalIS0_EEKT_v(ptr sret(%struct.pack) %tmp, ptr %ch)
  br label %copy

copy:
  %i = phi i32 [ 0, %read ], [ %i.next, %copy ]
  %sp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %i
  %v = load i16, ptr %sp, align 2
  %dp = getelementptr inbounds %struct.pack, ptr %x, i32 0, i32 0, i32 %i
  store i16 %v, ptr %dp, align 2
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 4
  br i1 %done, label %join, label %copy

join:
  %e = load i16, ptr %x, align 2
  ret i16 %e
}

; CASE: keep_conditional_read
; Inside a stream loop, on some iterations the channel read fills a temporary that is copied to a variable, which
; the other branch zeroes. No forwarding (the variable is also written elsewhere) and no stack move: merged with the
; temporary, the variable would be written by the read and by the other branch, and could not stay in registers.
; The copy stays (an implicit member would have it unrolled).
; PASSES: function(copyLoopForwarding),verify
; EXPECT: call void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr sret(%struct.pack) %tmp, ptr %ch)
; EXPECT: store i16 %v, ptr %dp
%struct.pack = type { [4 x i16] }

declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)

define i16 @f(ptr %ch) {
entry:
  %x = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  br label %outer

outer:
  %k = phi i32 [ 0, %entry ], [ %k.next, %join ]
  %acc = phi i16 [ 0, %entry ], [ %acc.next, %join ]
  %even = trunc i32 %k to i1
  br i1 %even, label %zero, label %read

read:
  call void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr sret(%struct.pack) %tmp, ptr %ch)
  br label %copy

copy:
  %i = phi i32 [ 0, %read ], [ %i.next, %copy ]
  %sp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %i
  %v = load i16, ptr %sp, align 2
  %dp = getelementptr inbounds %struct.pack, ptr %x, i32 0, i32 0, i32 %i
  store i16 %v, ptr %dp, align 2
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 4
  br i1 %done, label %join, label %copy

zero:
  store i16 0, ptr %x, align 2
  %x1 = getelementptr inbounds %struct.pack, ptr %x, i32 0, i32 0, i32 1
  store i16 0, ptr %x1, align 2
  %x2 = getelementptr inbounds %struct.pack, ptr %x, i32 0, i32 0, i32 2
  store i16 0, ptr %x2, align 2
  %x3 = getelementptr inbounds %struct.pack, ptr %x, i32 0, i32 0, i32 3
  store i16 0, ptr %x3, align 2
  br label %join

join:
  %e = load i16, ptr %x, align 2
  %acc.next = add i16 %acc, %e
  %k.next = add nuw nsw i32 %k, 1
  %stop = icmp eq i32 %k.next, 8
  br i1 %stop, label %exit, label %outer

exit:
  ret i16 %acc.next
}

; CASE: keep_conversion
; Not a copy: the elements are widened on the way (sign extension).
; PASSES: function(copyLoopForwarding),verify
; EXPECT: %tmp = alloca
; EXPECT: store i32 %copy.w
%struct.pack = type { [4 x i16] }

declare zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr, ptr)
declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)
declare void @escape(ptr)
declare void @use_nocapture(ptr nocapture)
declare void @peek(ptr nocapture readonly)
declare void @clobber()

define i32 @f(i16 %a, i16 %b, i16 %c, i16 %d) {
entry:
  %src = alloca %struct.pack, align 2
  %tmp = alloca [4 x i32], align 4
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
  %copy.w = sext i16 %copy.v to i32
  %copy.dp = getelementptr inbounds [4 x i32], ptr %tmp, i32 0, i32 %copy.i
  store i32 %copy.w, ptr %copy.dp, align 4
  %copy.n = add nuw nsw i32 %copy.i, 1
  %copy.e = icmp eq i32 %copy.n, 4
  br i1 %copy.e, label %exit, label %copy

exit:
  call void @peek(ptr %tmp)
  %x = load i32, ptr %tmp, align 4
  ret i32 %x
}

; CASE: keep_escaping_temp
; The temporary escapes and the source is still used afterwards: neither forwarding nor stack move, the copy stays.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: store i16 %copy.v
; EXPECT: call void @escape(ptr %tmp)
%struct.pack = type { [4 x i16] }

declare zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr, ptr)
declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)
declare void @escape(ptr)
declare void @use_nocapture(ptr nocapture)
declare void @peek(ptr nocapture readonly)
declare void @clobber()

define void @f(i16 %a, i16 %b, i16 %c, i16 %d) {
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
  call void @escape(ptr %tmp)
  call void @escape(ptr %src)
  ret void
}

; CASE: keep_header_exit_copy
; A loop that leaves from its header: the header runs 5 times, the copy 4. Counted from the trip count, the copy would
; cover the 5 elements of the source and the stack move would put them in the 4 of the destination. The copy stays.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: store i32 %x, ptr %s4
; EXPECT: store i32 %v, ptr %dp
define i32 @top(i32 %x) {
entry:
  %s = alloca [5 x i32], align 4
  %d = alloca [4 x i32], align 4
  %s4 = getelementptr inbounds [5 x i32], ptr %s, i64 0, i64 4
  store i32 %x, ptr %s4, align 4
  store i32 %x, ptr %s, align 4
  br label %header
header:
  %i = phi i64 [ 0, %entry ], [ %inc, %body ]
  %c = icmp ult i64 %i, 4
  br i1 %c, label %body, label %exit
body:
  %sp = getelementptr inbounds [5 x i32], ptr %s, i64 0, i64 %i
  %dp = getelementptr inbounds [4 x i32], ptr %d, i64 0, i64 %i
  %v = load i32, ptr %sp, align 4
  store i32 %v, ptr %dp, align 4
  %inc = add nuw nsw i64 %i, 1
  br label %header
exit:
  %r = load i32, ptr %d, align 4
  ret i32 %r
}

; CASE: keep_partitioned_source
; The source has an array partition request: the channel write keeps its temporary, which is filled element by
; element (CSROA rewrites those accesses), since a partitioned object cannot be passed whole to the write.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: store i16 %copy.v
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %tmp)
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
  call void @__bambu_csroa_partition__(ptr %src, i32 0, i32 0, i32 0)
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

declare void @__bambu_csroa_partition__(ptr, i32, i32, i32)

; CASE: keep_source_modified
; The source is modified while the copy is still read: the copy stays.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: store i16 %copy.v
; EXPECT: call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %tmp)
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
  store i16 0, ptr %src, align 2
  %r = call zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr %ch, ptr %tmp)
  %y = load i16, ptr %src, align 2
  call void @escape(ptr null)
  ret void
}

; CASE: keep_source_modified_in_read_loop
; The copy is read in a loop that modifies the source and runs the read again without running the copy: the second
; read must see the copied value (3), not the new one (9). The copy stays.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: store i16 %copy.v
; EXPECT: load i16, ptr %tmp
%struct.pack = type { [4 x i16] }

define i16 @f() {
entry:
  %src = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  %src0 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 0
  store i16 3, ptr %src0, align 2
  %src1 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 1
  store i16 3, ptr %src1, align 2
  %src2 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 2
  store i16 3, ptr %src2, align 2
  %src3 = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 3
  store i16 3, ptr %src3, align 2
  br label %copy

copy:
  %copy.i = phi i32 [ 0, %entry ], [ %copy.n, %copy ]
  %copy.sp = getelementptr inbounds %struct.pack, ptr %src, i32 0, i32 0, i32 %copy.i
  %copy.v = load i16, ptr %copy.sp, align 2
  %copy.dp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %copy.i
  store i16 %copy.v, ptr %copy.dp, align 2
  %copy.n = add nuw nsw i32 %copy.i, 1
  %copy.e = icmp eq i32 %copy.n, 4
  br i1 %copy.e, label %use, label %copy

use:
  %use.i = phi i32 [ 0, %copy ], [ %use.n, %use ]
  %use.x = phi i16 [ 0, %copy ], [ %x, %use ]
  %x = load i16, ptr %tmp, align 2
  store i16 9, ptr %src0, align 2
  %use.n = add nuw nsw i32 %use.i, 1
  %use.e = icmp eq i32 %use.n, 2
  br i1 %use.e, label %exit, label %use

exit:
  ret i16 %x
}

; CASE: keep_stack_move_destination_read
; No stack move: the destination is read after the source is written and before the copy. Writing the source in
; place would change the value of that read.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: %tmp = alloca
; EXPECT: store i16 %a, ptr %tmp
%struct.pack = type { [4 x i16] }

define i16 @f(i16 %a) {
entry:
  %x = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  store i16 %a, ptr %tmp, align 2
  %old = load i16, ptr %x, align 2
  br label %copy

copy:
  %i = phi i32 [ 0, %entry ], [ %i.next, %copy ]
  %sp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %i
  %v = load i16, ptr %sp, align 2
  %dp = getelementptr inbounds %struct.pack, ptr %x, i32 0, i32 0, i32 %i
  store i16 %v, ptr %dp, align 2
  %i.next = add nuw nsw i32 %i, 1
  %done = icmp eq i32 %i.next, 4
  br i1 %done, label %exit, label %copy

exit:
  %e = load i16, ptr %x, align 2
  %s = add i16 %old, %e
  ret i16 %s
}

; CASE: keep_stack_move_into_parameter
; The temporary written by the channel read is copied to an output parameter and dead afterwards, but no stack
; move: the object behind the parameter may be partitioned by CSROA (a request on the caller side), and a
; partitioned object cannot be passed whole to the read.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: call void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr sret(%struct.pack) %tmp, ptr %ch)
; EXPECT: store i16 %copy.v
%struct.pack = type { [4 x i16] }

declare zeroext i1 @_ZN10ac_channelI4packE21_write_bambu_internalIS0_EEbT_(ptr, ptr)
declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)
declare void @escape(ptr)
declare void @use_nocapture(ptr nocapture)
declare void @peek(ptr nocapture readonly)
declare void @clobber()

define void @f(ptr %ch, ptr %out) {
entry:
  %tmp = alloca %struct.pack, align 2
  call void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr sret(%struct.pack) %tmp, ptr %ch)
  br label %copy

copy:
  %copy.i = phi i32 [ 0, %entry ], [ %copy.n, %copy ]
  %copy.sp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %copy.i
  %copy.v = load i16, ptr %copy.sp, align 2
  %copy.dp = getelementptr inbounds %struct.pack, ptr %out, i32 0, i32 0, i32 %copy.i
  store i16 %copy.v, ptr %copy.dp, align 2
  %copy.n = add nuw nsw i32 %copy.i, 1
  %copy.e = icmp eq i32 %copy.n, 4
  br i1 %copy.e, label %exit, label %copy

exit:
  ret void
}

; CASE: keep_stack_move_call_reaches_destination
; No stack move: the call that writes the source also reads the destination (here the channel argument). Merged, the
; call would read and write the same object.
; PASSES: function(copyLoopForwarding),verify
; EXPECT: %tmp = alloca
; EXPECT: call void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr sret(%struct.pack) %tmp, ptr nocapture readonly %x)
%struct.pack = type { [4 x i16] }

declare void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr, ptr)

define i16 @f() {
entry:
  %x = alloca %struct.pack, align 2
  %tmp = alloca %struct.pack, align 2
  call void @_ZN10ac_channelI4packE20_read_bambu_internalIS0_EEKT_v(ptr sret(%struct.pack) %tmp, ptr nocapture readonly %x)
  br label %copy

copy:
  %copy.i = phi i32 [ 0, %entry ], [ %copy.n, %copy ]
  %copy.sp = getelementptr inbounds %struct.pack, ptr %tmp, i32 0, i32 0, i32 %copy.i
  %copy.v = load i16, ptr %copy.sp, align 2
  %copy.dp = getelementptr inbounds %struct.pack, ptr %x, i32 0, i32 0, i32 %copy.i
  store i16 %copy.v, ptr %copy.dp, align 2
  %copy.n = add nuw nsw i32 %copy.i, 1
  %copy.e = icmp eq i32 %copy.n, 4
  br i1 %copy.e, label %exit, label %copy

exit:
  %e = load i16, ptr %x, align 2
  ret i16 %e
}
