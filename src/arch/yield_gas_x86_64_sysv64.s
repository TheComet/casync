.section .note.GNU-stack

# Linux (System V AMD64 ABI):
#   Integer args : RDI, RSI, RDX, RCX, R8, R9
#   Caller-Saved : RBX, RBP, R12-R15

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
  fnstcw    (%rdi)
  ret
casync_get_csr:
  stmxcsr   (%rdi)
  ret

# The void* argument is initially stored on the stack. This helper pops it into
# the correct register so it can be accessed from C.
casync_task_start_trampoline:
  popq      %rdi
  ret

# Makes returning from a co-routine equivalent to calling casync_exit(ret)
casync_task_return_trampoline:
  movl      %eax, %edi
  subq      $8, %rsp        # Align call to 16
  jmp       casync_exit

casync_yield:
  pushfq
  pushq     %rbx
  pushq     %rbp
  pushq     %r15
  pushq     %r14
  pushq     %r13
  pushq     %r12

  subq      $8, %rsp
  fnstcw    0(%rsp)
  stmxcsr   4(%rsp)

  movq      %rsp, %rdi
  subq      $8, %rsp        # Align call to 16
  call      casync_next
  movq      %rax, %rdi

casync_restore:
  movq      %rdi, %rsp

  fldcw     0(%rsp)         
  ldmxcsr   4(%rsp)
  addq      $8, %rsp

  popq      %r12
  popq      %r13
  popq      %r14
  popq      %r15
  popq      %rbp
  popq      %rbx
  popfq

  ret
