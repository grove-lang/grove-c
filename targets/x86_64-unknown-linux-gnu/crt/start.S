/* Grove Linux x86_64 process entry.
 *
 * The kernel initial stack is captured before alignment. `main` remains the
 * language entry (`i32 ()`); argv is exposed through ordinary C-ABI functions
 * consumed by core:internal:runtime, not by a compiler builtin.
 */
.section .bss
.align 8
grove_runtime_argc_slot:
    .zero 8
grove_runtime_argv_slot:
    .zero 8

.section .text
.globl _start
.type _start, @function
.extern main
_start:
    movq (%rsp), %rax
    movq %rax, grove_runtime_argc_slot(%rip)
    leaq 8(%rsp), %rax
    movq %rax, grove_runtime_argv_slot(%rip)
    xorq %rbp, %rbp
    andq $-16, %rsp
    call main
    movl %eax, %edi
    movl $60, %eax
    syscall
.size _start, . - _start

.globl grove_runtime_argc
.type grove_runtime_argc, @function
grove_runtime_argc:
    movq grove_runtime_argc_slot(%rip), %rax
    ret
.size grove_runtime_argc, . - grove_runtime_argc

.globl grove_runtime_argv
.type grove_runtime_argv, @function
grove_runtime_argv:
    movq grove_runtime_argv_slot(%rip), %rax
    ret
.size grove_runtime_argv, . - grove_runtime_argv

.section .note.GNU-stack,"",@progbits
