; Windows x64 ABI:
;   Integer args : RCX, RDX, R8, R9
;   Caller-Saved : RDI, RSI, RBX, RBP, R12-R15, XMM6-XMM15

.code
  EXTERN casync_exit: PROC
  EXTERN casync_next: PROC
  PUBLIC casync_yield
  PUBLIC casync_restore
  PUBLIC casync_task_start_trampoline
  PUBLIC casync_task_return_trampoline
  PUBLIC casync_get_cw
  PUBLIC casync_get_csr

casync_get_cw PROC
  fnstcw    [rcx]
  ret
casync_get_cw ENDP
casync_get_csr PROC
  stmxcsr   [rcx]
  ret
casync_get_csr ENDP

# The void* argument is initially stored on the stack. This helper pops it into
# the correct register so it can be accessed from C.
casync_task_start_trampoline PROC
  pop       rcx
  ret
casync_task_start_trampoline ENDP

# Makes returning from a co-routine equivalent to calling casync_exit(ret)
casync_task_return_trampoline PROC
  mov       ecx, eax
  jmp       casync_exit
casync_task_return_trampoline ENDP

casync_yield PROC
  pushf
  push      rdi
  push      rsi
  push      rbx
  push      rbp
  push      r12
  push      r13
  push      r14
  push      r15
  push      xmm6
  push      xmm7
  push      xmm8
  push      xmm9
  push      xmm10
  push      xmm11
  push      xmm12
  push      xmm13
  push      xmm14
  push      xmm15

  sub       rsp, 8
  fnstcw    [rsp+0]
  stmxcsr   [rsp+4]

  mov       rcx, rsp
  call      casync_next
  mov       rcx, rax
casync_restore ENDP

casync_restore PROC
  mov       rsp, rcx

  fldcw     [rsp+0]
  ldmxcsr   [rsp+4]
  add       rsp, 8

  pop       xmm15
  pop       xmm14
  pop       xmm13
  pop       xmm12
  pop       xmm11
  pop       xmm10
  pop       xmm9
  pop       xmm8
  pop       xmm7
  pop       xmm6
  pop       r15
  pop       r14
  pop       r13
  pop       r12
  pop       rbp
  pop       rbx
  pop       rsi
  pop       rdi
  popf

  ret
casync_yield ENDP

END
