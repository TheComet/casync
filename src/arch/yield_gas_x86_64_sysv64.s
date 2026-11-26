.section .note.GNU-stack

# Linux (System V AMD64 ABI):
#   Integer args : RDI, RSI, RDX, RCX, R8, R9
#   Caller-Saved : RBX, RBP, R12-R15

.section .data
  .extern casync_current_group

.section .text
  .extern casync_exit
  .global casync_yield
  .global casync_restore
  .global casync_task_start_trampoline
  .global casync_task_return_trampoline
  .global casync_direct_thread

# Depending on how the executable is linked, you may need one or the other
.macro LOAD_TLS var_name, reg
  movq      %fs:\var_name@TPOFF, \reg
.endm

.macro LOAD_GLOBAL var_name, reg
  movq      \var_name@GOTPCREL(%rip)
  movq      (\reg), \reg
.endm

# The void* argument is initially stored on the stack. This helper pops it into
# the correct register so it can be accessed from C.
casync_task_start_trampoline:
  popq      %rdi
  ret

# Makes returning from a co-routine equivalent to calling casync_exit(ret)
casync_task_return_trampoline:
  movl      %eax, %edi
  jmp       casync_exit

casync_yield:
  LOAD_TLS  casync_current_group, %rax
  # Handle case when calling yield() directly.
  test      %rax, %rax
  je        .scheduler_not_active
  # Save x87 and SIMD state
  subq      $8, %rsp
  fnstcw    0(%rsp)
  stmxcsr   4(%rsp)
  # Save general purpose registers
  pushq     %rbx
  pushq     %rbp
  pushq     %r15
  pushq     %r14
  pushq     %r13
  pushq     %r12
  pushfq
  # Store CPU stack pointer into active->stack
  movq      (%rax), %rdx        # rdx = casync_current_group->active
  movq      %rsp, (%rdx)        # casync_current_group->active->stack = rsp
  # Select next co-routine
  movq      8(%rdx), %rcx       # rcx = casync_current_group->active->next
  movq      %rcx, (%rax)        # casync_current_group->active = rcx

casync_restore:
  LOAD_TLS  casync_current_group, %rax
  # Load CPU stack pointer from active->stack
  movq      (%rax), %rdx        # rdx = casync_current_group->active
  movq      (%rdx), %rsp        # rsp = casync_current_group->active->stack
  # Restore general purpose registers
  popfq
  popq      %r12
  popq      %r13
  popq      %r14
  popq      %r15
  popq      %rbp
  popq      %rbx
  # Restore x87 and SIMD state
  fldcw     0(%rsp)
  ldmxcsr   4(%rsp)
  addq      $8, %rsp
.scheduler_not_active:
  ret
