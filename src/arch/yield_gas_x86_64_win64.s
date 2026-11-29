# Windows x64 ABI:
#   Integer args : RCX, RDX, R8, R9
#   Caller-Saved : RDI, RSI, RBX, RBP, R12-R15, XMM6-XMM15

.section .text
  .extern casync_exit
  .extern casync_next
  .global casync_yield
  .global casync_restore
  .global casync_task_start_trampoline
  .global casync_task_return_trampoline
  .global casync_get_cw
  .global casync_get_csr

casync_get_cw:
  fnstcw    %(rcx)
  ret
casync_get_csr:
  stmxcsr   %(rcx)
  ret

# The void* argument is initially stored on the stack. This helper pops it into
# the correct register so it can be accessed from C.
casync_task_start_trampoline:
  popq      %rcx
  ret

# Makes returning from a co-routine equivalent to calling casync_exit(ret)
casync_task_return_trampoline:
  movl      %eax, %ecx
  subq      $8, %rsp        # Align stack to 16
  jmp       casync_exit

casync_yield:
  pushfq
  pushq     %rdi
  pushq     %rsi
  pushq     %rbx
  pushq     %rbp
  pushq     %r12
  pushq     %r13
  pushq     %r14
  pushq     %r15
  pushq     %xmm6
  pushq     %xmm7
  pushq     %xmm8
  pushq     %xmm9
  pushq     %xmm10
  pushq     %xmm11
  pushq     %xmm12
  pushq     %xmm13
  pushq     %xmm14
  pushq     %xmm15

  subq      $8, %rsp
  fnstcw    0(%rsp)
  stmxcsr   4(%rsp)

  mov       %rsp, %rcx
  call      casync_next
  mov       %rax, %rcx

casync_restore:
  movq      %rsp, %rdi

  fldcw     0(%rsp)
  ldmxcsr   4(%rsp)
  addq      $8, %rsp

  popq      xmm15
  popq      xmm14
  popq      xmm13
  popq      xmm12
  popq      xmm11
  popq      xmm10
  popq      xmm9
  popq      xmm8
  popq      xmm7
  popq      xmm6
  popq      r15
  popq      r14
  popq      r13
  popq      r12
  popq      rbp
  popq      rbx
  popq      rsi
  popq      rdi
  popfq

  ret
